"""Headless orthographic renderer for the Blender-exported coin mesh."""

import csv
import json
import math
import subprocess
import tempfile
from pathlib import Path

WIDTH, HEIGHT, FPS = 640, 480, 30
ASSET = Path(__file__).with_name("coin-mesh.json")
SHADOW_RING = [(math.cos(i * math.tau / 48), math.sin(i * math.tau / 48))
               for i in range(48)]


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def rgb(color, light=1):
    return bytes(round(255 * (channel * light) ** 0.75) for channel in color)


def rotation(w, x, y, z):
    return (
        (1 - 2 * (y*y + z*z), 2 * (x*y - w*z), 2 * (x*z + w*y)),
        (2 * (x*y + w*z), 1 - 2 * (x*x + z*z), 2 * (y*z - w*x)),
        (2 * (x*z - w*y), 2 * (y*z + w*x), 1 - 2 * (x*x + y*y)),
    )


def fill(frame, vertices, color):
    edges = []
    for (x0, y0), (x1, y1) in zip(vertices, vertices[1:] + vertices[:1]):
        if y1 < y0:
            x0, x1, y0, y1 = x1, x0, y1, y0
        if y0 != y1:
            edges.append((x0, y0, y1, (x1 - x0) / (y1 - y0)))
    top = max(0, math.ceil(min(y for _, y in vertices) - 0.5))
    bottom = min(HEIGHT, math.ceil(max(y for _, y in vertices) - 0.5))
    for row in range(top, bottom):
        center = row + 0.5
        cuts = sorted(x + (center - low) * slope
                      for x, low, high, slope in edges if low <= center < high)
        for left, right in zip(cuts[::2], cuts[1::2]):
            start = max(0, math.ceil(left - 0.5))
            end = min(WIDTH, math.ceil(right - 0.5))
            if end > start:
                offset = row * WIDTH
                frame[3 * (offset + start):3 * (offset + end)] = color * (end - start)


class Renderer:
    def __init__(self):
        model = json.loads(ASSET.read_text(encoding="utf-8"))
        self.right, self.up, self.view = model["camera"]
        self.scale = WIDTH / model["scale"]
        self.target_height = model["target_height"]
        self.background = rgb(model["ground"]) * (WIDTH * HEIGHT)
        self.shadow = rgb(model["ground"], 0.67)
        self.meshes = model["meshes"]

    def project(self, x, y, z):
        relative = (x, y, z - self.target_height)
        return (WIDTH / 2 + self.scale * dot(self.right, relative),
                HEIGHT / 2 - self.scale * dot(self.up, relative))

    def frame(self, pose):
        x, y, z, *quaternion = pose
        matrix = rotation(*quaternion)
        face_view = dot(self.view, tuple(row[2] for row in matrix))
        pixels = bytearray(self.background)
        fill(pixels, [self.project(x + 0.18 * z + cx * 0.34,
                                   y + 0.12 * z + cy * 0.34, 0)
                      for cx, cy in SHADOW_RING], self.shadow)

        # Draw the convex body first, then the outward-facing enamel and lettering.
        for mesh in self.meshes:
            if mesh["side"] and mesh["side"] * face_view <= 0:
                continue
            projected = [self.project(x + dot(matrix[0], v),
                                      y + dot(matrix[1], v),
                                      z + dot(matrix[2], v)) for v in mesh["vertices"]]
            for indices, normal in mesh["faces"]:
                world_normal = tuple(dot(row, normal) for row in matrix)
                if dot(self.view, world_normal) <= 0:
                    continue
                light = 0.48 + 0.52 * max(0, dot(world_normal, (0, -0.6, 0.8)))
                fill(pixels, [projected[i] for i in indices], rgb(mesh["color"], light))
        return pixels

    def render(self, encoder, trajectory, destination):
        command = [
            encoder, "-hide_banner", "-loglevel", "error", "-nostdin",
            "-f", "rawvideo", "-pixel_format", "rgb24",
            "-video_size", f"{WIDTH}x{HEIGHT}", "-framerate", str(FPS),
            "-i", "pipe:0", "-an", "-map_metadata", "-1", "-map_chapters", "-1",
            "-fflags", "+bitexact", "-flags:v", "+bitexact", "-metadata:s:v", "encoder=",
            "-c:v", "mpeg4", "-q:v", "4",
            "-pix_fmt", "yuv420p", "-movflags", "+faststart", "-f", "mp4", destination,
        ]
        # FFmpeg's MPEG-4 encoder is available even on builds without libx264.
        with trajectory.open(newline="") as source, tempfile.TemporaryFile() as errors:
            with subprocess.Popen(command, stdin=subprocess.PIPE, stderr=errors) as process:
                try:
                    try:
                        with process.stdin as frames:
                            for row in csv.reader(source):
                                frames.write(self.frame(tuple(map(float, row))))
                    except BrokenPipeError:
                        pass
                    process.wait(timeout=30)
                except BaseException:
                    process.kill()
                    raise
                if process.returncode or not destination.is_file() or not destination.stat().st_size:
                    errors.seek(0)
                    raise RuntimeError(f"FFmpeg failed: {errors.read().decode(errors='replace').strip()}")
