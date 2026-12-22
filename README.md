# /dev/cointoss

![Coin toss simulation demo](img/cointoss.gif)

A Linux device that generates random numbers by simulating coin tosses with the Bullet physics engine without a GUI.

| Device | Action |
| --- | --- |
| `/dev/cointoss` | Return the results of 8 coin tosses, packed into a single byte. |
| `/dev/cointoss-with-video` |For each byte, save 8 videos—corresponding to the sequence of tosses—to `/var/log/cointoss/YYYY-MM-DD-HH-MM-SS-mmm-uuu.mp4` before returning the result (by default, accessible only by root).|

## Build

```bash
sudo dnf install gcc gcc-c++ make pkgconf-pkg-config glibc-static bullet-devel \
  "kernel-devel-$(uname -r)"
sudo dnf install ffmpeg-free  # Only needed for MP4 output

make
sudo insmod ./cointoss.ko
```

[Fedora on WSL build steps](docs/README.md#fedora-wsl-でビルド起動)

## Usage
```bash
head -c 16 /dev/cointoss | od -An -tx1
sudo head -c 1 /dev/cointoss-with-video | od -An -tx1
sudo ls -lt /var/log/cointoss/
```

