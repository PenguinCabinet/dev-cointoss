# /dev/cointoss

![cointoss.png](/img/cointoss.png)

A Linux device that generates random numbers by performing an actual coin toss using a physics simulation in a headless instance of Bullet.

| Device | Action |
| --- | --- |
| `/dev/cointoss` | Return the results of 8 coin tosses, packed into a single byte. |
| `/dev/cointoss-with-video` |For each byte, save 8 videos—corresponding to the sequence of tosses—to `/var/log/cointoss/YYYY-MM-DD-HH-MM-SS-mmm-uuu.mp4` before returning the result (by default, accessible only by root).|

## Build

```bash
sudo dnf install gcc make glibc-static
sudo dnf install ffmpeg-free  # Only needed for MP4 output
make KDIR=/path/to/prepared/kernel/build
sudo insmod ./cointoss.ko
```
## Usage
```bash
head -c 16 /dev/cointoss | od -An -tx1
sudo head -c 1 /dev/cointoss-with-video | od -An -tx1
sudo ls -lt /var/log/cointoss/
```

