# /dev/cointoss

A device that generates random numbers by performing an actual coin toss using a physics simulation in a headless instance of Bullet.

| デバイス | 動作 |
| --- | --- |
| `/dev/cointoss` | Return the results of 8 coin tosses, packed into a single byte. |
| `/dev/cointoss-with-video` |For each byte, save 8 videos—corresponding to the sequence of tosses—to `/var/log/cointoss/YYYY-MM-DD-HH-MM-SS-mmm.mp4` before returning the result (by default, accessible only by root).|

## Build

```bash
sudo dnf install gcc-c++ make pkgconf-pkg-config bullet-devel python3
sudo dnf install ffmpeg-free  
make KDIR=/path/to/prepared/kernel/build
sudo insmod ./cointoss.ko
sudo python3 worker.py
```
## Usage
```bash
head -c 16 /dev/cointoss | od -An -tx1
sudo head -c 1 /dev/cointoss-with-video | od -An -tx1
sudo ls -lt /var/log/cointoss/
```
