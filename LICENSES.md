# ライセンスの一覧

<!-- LICENSES.md 0.1.0 (2026-12-30) -->

このリポジトリは**単一のライセンスではありません**。ファイルの出所によって次のように分かれます。
これは技術的な整理であり、法的な助言ではありません。再配布や商用利用の前に、各上流のライセンスを確認してください(調査日: 2026-12-30)。

## 1. このプロジェクトで書いたもの: MIT

下の 2〜4 章に挙げるもの以外は MIT です。全文は [LICENSE](LICENSE)(Copyright (c) 2026 Shin'ichi KAYANUMA)。
`mk09/` などには、著作権者を YUKARI Semiconductor Devices と記したファイルがあります。

## 2. FUZIX の移植: GPL v2 と LGPL 2.1

FUZIX([EtchedPixels/FUZIX](https://github.com/EtchedPixels/FUZIX))は、カーネルに GPL v2、ライブラリに LGPL 2.1 を適用しています。FUZIX のソースはこのリポジトリに入れていません(`make fuzix-src` が固定の版を取得します)。

| 場所 | ライセンス | 内容 |
|---|---|---|
| `fuzix/kernel/` | **GPL-2.0-only**([全文](LICENSES/GPL-2.0.txt)) | FUZIX のカーネルの移植。`cpu/cpu.h`、`cpu/types.h`、`platform/devices.c` などは FUZIX のファイルを元にしています |
| `fuzix/lib/include/stdint.h`、`setjmp.h` | **LGPL-2.1-only**([全文](LICENSES/LGPL-2.1.txt)) | FUZIX のライブラリのヘッダを元にしています |
| `fuzix/apps/`、`fuzix/tools/`、`fuzix/lib/` の残り、`fuzix/fuzix.mk`、`fuzix/rootfs/`、`fuzix/sdfs/` | MIT | このプロジェクトで書いたもの |

`make fuzix-image` で作る SD カードイメージには、FUZIX のカーネル(GPL v2)、ライブラリ(LGPL)、V7 のシェルとコマンド(Caldera の BSD 形式の条件)などが入ります。
**イメージを配布する場合は、それぞれの条件(ソースの提供、著作権表示)に従ってください**。V7 などのコマンドごとの表記は、FUZIX のソースの各ディレクトリで確認してください。イメージはこのリポジトリに入れていません。

## 3. 第三者の著作物と、他のプロジェクトから取り込んだもの

| 場所 | 出所 | ライセンス |
|---|---|---|
| `fpga/rtl/ysd8005_{decode,glyph,loader,phy,term,tmds,video,xfer}.v`、`ysd8005_kanji.vh`、`ysd_psram_arb.v`、`fpga/scripts/mkkanji.py` | sbc09 / sim09 の FPGA 版(名前を変えて取り込み) | MIT(Copyright (c) 2026 sim09 contributors、[全文](LICENSES/MIT-sim09.txt)) |
| `fpga/rtl/ysd8005_font.hex` | sim09 の `font8x16.hex` と同じもの(元は東雲フォント) | フォントは Public Domain |
| `fpga/data/kanji.bin`、`fpga/vendor/shinonome/` | [東雲フォント](https://github.com/code4fukui/shinonome-font) | Public Domain([表示](fpga/vendor/shinonome/LICENSE)、[作者](fpga/vendor/shinonome/AUTHORS)) |
| `fpga/vendor/psram/psram_controller.v` | Feng Zhou、[zf3/psram-tang-nano-9k](https://github.com/zf3/psram-tang-nano-9k)(変更なし) | Apache-2.0([全文](fpga/vendor/psram/LICENSE.txt)) |

FPGA のビットストリームには、上の RTL とフォントが含まれます。配布する場合は、それぞれの表示を添えてください。

## 4. 明示のライセンスがないもの

### 4.2 Dhrystone(`bench/dhrystone.c`、`mk09/apps/dhry.c`)

Dhrystone 2.1 は Reinhold P. Weicker 氏の著作物です。配布されている原本には、ライセンス文も、再配布の許可や禁止の記載もありません。広く再配布されていますが、
**このプロジェクトの MIT は適用しません**。MIT なのは、時間の計測など、このプロジェクトで足した部分だけです。

(番号の 4.2 は、`mk09/apps/dhry.c` の先頭の参照に合わせています。)

## 5. 参考や商標

- MK09 は sim09(MC6809 版)の MK09 と同じ作者のもので、MIT です。SKK の辞書(GPL v2 以降)は、このリポジトリに入れていません。
- `tools/chat/seiyuu.txt` は公開されている情報をもとにした問答の学習データです。
- Tang Nano、Gowin、FUZIX、SD などの名称は、それぞれの権利者のものです。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-12-30 | 初版 |
