# cointoss-simulation

Linux のキャラクターデバイスから、コイントス8回につき1バイトを読み出せます。各回の表を `1`、裏を `0` として、1回目から順番に最上位ビットから最下位ビットまで詰めます。たとえば `表・裏・表・裏・裏・裏・表・表` は `10100011` (`0xA3`) です。改行や終端はありません。

| デバイス | 動作 |
| --- | --- |
| `/dev/cointoss` | 8回分のコイントスを1バイトにして返す |
| `/dev/cointoss-with-video` | 1バイトにつき8本の動画を、トスの順に `/var/log/cointoss/YYYY-MM-DD-HH-MM-SS-mmm.mp4` へ保存してから結果を返す（既定では root のみ） |

C の剛体シミュレーションで、打ち出し、回転、重力、地面との衝突と摩擦を計算します。乱数は打ち出し条件のばらつきにだけ使い、地面に接して静止したコインの法線から表裏を決めます。動画は同じ軌跡と `coin_model.h` に埋め込んだ Blender メッシュを使って CPU で描画し、FFmpeg で MP4 に変換します。Python、Bullet、Blender、GUI、GPU、Windows は実行時に不要です。`cointoss.blend` と `coin-mesh.json` はモデルの原本と書き出しデータであり、実行時には読み込みません。

## Fedora WSL でビルド・起動

```bash
sudo dnf install gcc make
sudo dnf install ffmpeg-free  # 動画デバイスを使う場合
make KDIR=/path/to/prepared/kernel/build
sudo insmod ./cointoss.ko
sudo ./cointoss-worker
```

`KDIR` には実行中のカーネルと一致するビルドツリーを指定します。既定値は `/lib/modules/$(uname -r)/build` です。WSL でこのパスがない場合は、Microsoft の [WSL2-Linux-Kernel](https://github.com/microsoft/WSL2-Linux-Kernel) の一致するタグ、`/proc/config.gz` の設定、`/proc/version` に記載されるバージョンのコンパイラを使います。`CONFIG_MODVERSIONS=y` の環境では、`modules_prepare` に加えてカーネルのビルドで生成される `Module.symvers` が必要です。

システム既定以外の FFmpeg は `./cointoss-worker --ffmpeg /path/to/ffmpeg` で指定できます。通常デバイスには FFmpeg も不要です。Python 版のワーカーが起動している場合は停止し、C 版に切り替えてください。

ワーカーを共有ライブラリなしで配布する場合は、Fedora で `sudo dnf install glibc-static` を実行し、`make -B cointoss-worker LDFLAGS=-static` で静的リンクできます。カーネルモジュールは配布先のカーネルに合わせる必要があります。

別のターミナルで読み取りを確認します。

```bash
head -c 16 /dev/cointoss | od -An -tx1
sudo head -c 1 /dev/cointoss-with-video | od -An -tx1
sudo ls -lt /var/log/cointoss/
```

動画付きの読み取りはレンダリングが終わるまで待機します。ワーカー未起動時や処理失敗時には読み取りエラーが返ります。終了するにはワーカーを `Ctrl+C` で停止してから `sudo rmmod cointoss` を実行します。
