"""Serve kernel requests using Bullet and an optional headless video encoder."""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from datetime import datetime
from pathlib import Path

from video import Renderer

ROOT = Path(__file__).resolve().parent
LOG_DIR = Path("/var/log/cointoss")
PACKET = struct.Struct("=II")
TOSSES_PER_BYTE = 8
FAILED = 256


def simulate(trajectory=None):
    command = [ROOT / "toss-physics"]
    if trajectory is not None:
        command.append(trajectory)
    output = subprocess.check_output(command, timeout=15).strip()
    if output not in (b"0", b"1"):
        raise ValueError(f"invalid physics result: {output!r}")
    return int(output)


def publish_video(clip):
    LOG_DIR.mkdir(mode=0o750, parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=LOG_DIR, prefix=".render-") as staged:
        with clip.open("rb") as source:
            shutil.copyfileobj(source, staged)
        staged.flush()
        while True:
            now = datetime.now()
            filename = now.strftime("%Y-%m-%d-%H-%M-%S-") + f"{now.microsecond // 1000:03}.mp4"
            try:
                os.link(staged.name, LOG_DIR / filename)
                return LOG_DIR / filename
            except FileExistsError:
                time.sleep(0.001)


def toss_byte(renderer=None, encoder=None, workdir=None):
    value = 0
    clips = []
    for index in range(TOSSES_PER_BYTE):
        trajectory = workdir / "trajectory.csv" if renderer else None
        value = (value << 1) | simulate(trajectory)
        if renderer:
            clip = workdir / f"toss-{index}.mp4"
            renderer.render(encoder, trajectory, clip)
            clips.append(clip)
    published = []
    try:
        for clip in clips:
            published.append(publish_video(clip))
    except OSError:
        for path in published:
            path.unlink(missing_ok=True)
        raise
    return value


def serve(encoder):
    fd = os.open("/dev/cointoss-worker", os.O_RDWR | os.O_CLOEXEC)
    renderer = None
    try:
        while True:
            request_id, video = PACKET.unpack(os.read(fd, PACKET.size))
            try:
                if video:
                    if renderer is None:
                        renderer = Renderer()
                    with tempfile.TemporaryDirectory(prefix="cointoss-") as temp:
                        value = toss_byte(renderer, encoder, Path(temp))
                else:
                    value = toss_byte()
            except (OSError, subprocess.SubprocessError, ValueError, RuntimeError) as error:
                print(f"cointoss request {request_id}: {error}", file=sys.stderr, flush=True)
                value = FAILED
            os.write(fd, PACKET.pack(request_id, value))
    finally:
        os.close(fd)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ffmpeg", default="ffmpeg", help="FFmpeg executable")
    args = parser.parse_args()
    try:
        serve(args.ffmpeg)
    except KeyboardInterrupt:
        pass
