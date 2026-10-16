# FPGA 版(Sipeed Tang Nano 9K)

YSD9000_poc を **Sipeed Tang Nano 9K**(Gowin GW1NR-LV9QN88PC6/I5)の上に作る。CPU の RTL は `docs/ISA.md` と C シミュレータ(`src/sim/sim.c`)を正本として新規に書いた(`fpga/rtl/ysd9000_cpu.v`)。**実機で YMK と FUZIX が起動し、シェルまで動く。**

> 先行実装として MC6809 版(sbc09)の Tang Nano 9K 設計を参考にした(読むだけで改変していない)。PSRAM コントローラ(Feng Zhou、Apache-2.0)は `fpga/vendor/psram/` にそのまま入れてある。PLL の設定と実機での PSRAM の注意点(81 MHz では動かない)は先行実装の記録による。

```
 27MHz ─PLL─┬─ 67.5MHz ──▶ PSRAM コントローラ ──▶ 内蔵 PSRAM (RAM 512KB)
            ├─ 67.5MHz 90° ▶ PSRAM クロックピン
            └─ 33.75MHz ──▶ ysd_soc ─┬─ ysd9000_cpu  (16bit、MMU、特権/ユーザ、割込み)
                                     ├─ ブート ROM 32KB (F0000-F7FFF、ブロック RAM)  / ブート RAM 16KB (F8000-FBFFF)
                                     ├─ YSD8001 UART (16 段 FIFO)  ── USB シリアル(BL702、115200 8N1)
                                     ├─ YSD8002 タイマ(100 Hz)  YSD8004 割込みコントローラ
                                     ├─ YSD8003A ストレージ(SPI モードの microSD、読出しと 1 ブロック書込み。`WRITE_EN=0` で読出しのみの YSD8003)
                                     └─ YSD8F00 終了・デバッグポート(終了で CPU が止まる。デバッグ文字は UART へ)
```

## 使い方
```
make                 # ツール一式
make fpga-bit        # ビットストリーム: build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs (約 1 分。Gowin IDE は /usr/local/IDE)
make fpga-load       # FPGA の SRAM に書く(電源を切ると消える。ボードのフラッシュは書き換えない)
python3 fpga/scripts/uartboot.py build/disk.img          # YMK を UART 経由で起動(下記)
python3 fpga/scripts/uartboot.py build/fuzix/fuzix.img   # FUZIX
make fpga-sim        # Verilator のモデル(CPU 単体と SoC 全体)
```
- **コンソール**: ボードを USB につなぐと FT2232 の USB シリアルが 2 つ見える(インターフェース 0 = JTAG、1 = UART)。FPGA につながっているのはインターフェース 1 の方で、`uartboot.py` が USB の ID(0403:6010)から自動で探す(他に USB シリアル、例えば PL2303 があると `ttyUSB` の番号がずれる。`-p` で指定もできる)。115200 8N1、フロー制御なし。
- **リセット**: ボタン S1(配線は `sys_resetn`)。書き込み直後も同じ手順で始まる。
- **LED**(点灯 = 1): 0 動作中(点滅)、1 CPU が走っている、2 SD カードの初期化が終わった、3 SD が忙しい/初期化中、4 タイマ割込みを受けた、5 止まった(終了ポート、HALT、ダブルフォルト)。
- デバッグ出力は簡潔にしてある: ブートローダの 2〜3 行、`uartboot.py` の進捗(64 セクタごと)、LED。

### SD カードから起動する
SD カードのイメージ(`ysd-mkdisk` が作る `build/disk.img` や `build/fuzix/fuzix.img`)をカードの先頭から**生のブロックとして**書く。**デバイス名を必ず確かめてから**(間違えるとそのディスクを壊す):
```
sudo dd if=build/fuzix/fuzix.img of=/dev/sdX bs=512 conv=fsync
```
カードをボードのスロットに入れて S1 を押すと、ブートローダがカードの LBA 0 を読み、OS があれば読み込んで起動する(DOS モード)。カードは SDHC/SDXC のみ(SDSC は初期化に失敗して「カード無し」になる)。

### UART から起動する(SD カードに書かずに試す)
FPGA 用のブート ROM(`fpga/boot/fboot.s` = `os/hal/sdboot.s` に `UARTBOOT` を足したもの)は、カードに OS が無いと **5 秒間 UART で画像を待つ**。`uartboot.py` は同期バイト `A5` を送り、ローダが `.` で「次のセクタをどうぞ」と返すたびに 512 バイトずつ送る(必要なセクタだけ: ヘッダ、カーネル、プログラムアーカイブ/ルート。YMK のイメージ約 560 セクタ、FUZIX は約 530 セクタ。数秒で終わる)。終わるとそのままターミナルになる(Ctrl-] で終了)。オプション: `-t 秒` で対話せずに出力を見せる、`--wait パターン --send 文字列` でプロンプトが出たら文字列を打つ。使い方の例(書き込み直後にすぐ起動し直すため、先に `uartboot.py` を待たせる):
```
python3 fpga/scripts/uartboot.py build/fuzix/fuzix.img -t 60 --wait '# ' --send 'ls /bin\nforktest\n' &
openFPGALoader -b tangnano9k build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs
```

## メモリマップ(物理)
`docs/ISA.md` §8 のうち、プログラム ROM(80000-EFFFF)だけが無い(アクセスするとバスエラー。YMK の ROMFS モードは使えず、SD/UART から起動する DOS モードだけ)。

| 範囲 | 実体 |
|---|---|
| 00000-7FFFF | PSRAM(RAM 512KB。電源投入時の内容は不定) |
| F0000-F7FFF | ブロック RAM のブート ROM(`kernel_fpga.hex` から。書込みはバスエラー) |
| F8000-FBFFF | ブロック RAM(ブート RAM) |
| FFC80-FFC87 / FFC90-FFC9F / FFCA0-FFCB1 / FFCB2-FFCB5 | YSD8001 UART / YSD8002 タイマ / YSD8003 ストレージ / YSD8004 割込み |
| FFF00-FFF0F | YSD8F00(`FFF00` に書くと終了、`FFF02` はデバッグ文字 → UART) |
上のほかはバスエラー。I/O の 16 ビットアクセスは、SoC が下位バイト、上位バイトの順の 2 回の 8 ビットアクセスに分ける(シミュレータと同じ)。

## クロックと速度
- 27 MHz → PLL → **67.5 MHz**(PSRAM コントローラ。81 MHz では動かない)と、その 1/2 の **33.75 MHz**(CPU と SoC)。2 つのクロックは同じ PLL の整数比で、RAM の受け渡し(`psram_if.v`)は要求/応答のレベルのハンドシェイク(2 段の同期)。
- CPU は複数サイクルの FSM(1 命令あたり平均 数十クロック)。33.75 MHz 側の Fmax は約 34.3 MHz(YSD8003A の書込みを入れた配置配線の結果。入れる前は 35.8 MHz)、67.5 MHz 側は 76 MHz。論理は 4,884 / 8,640(57%)。
- ペリフェラルの時間は 33.75 MHz のクロック数で決まる: UART は 115200 baud(`UART_BAUD` のリセット値 292。1 ビット = BAUD+1 クロック)、タイマは 100 Hz(`PERIOD` のリセット値 337,500)、`CYCLE` / `CYCLO` はクロックごとに増える自走カウンタ。ボード上の時間は実時間で、`docs/ISA.md` §9 の 4 MHz のサイクル表とは対応しない。
- SD の SPI クロックは初期化中 約 400 kHz、初期化後 約 8.4 MHz。
- 資源(GW1NR-9): ロジック 55%(4,743 / 8,640)、レジスタ 24%、ブロック RAM 25 / 26(ROM 16 + RAM 8 + セクタバッファ 1)。

## RTL の構成(`fpga/rtl/`)
| ファイル | 内容 |
|---|---|
| `ysd9000_cpu.v` | CPU コア。バスは `bus_req/we/byte/addr/wdata` → `bus_ack/rdata/err`(要求は応答まで保持)。MMU(KMAP/UMAP 16 エントリ)、例外、割込み、MULDIV(DSP 1 個と 16 クロックの除算)、PUSHM/POPM を持つ。フォルトで命令は途中で止まるが、レジスタ/PC/フラグは最後の状態でだけ書くので再実行できる(POPM は読み出しを 2 回して、フォルトを書込み前に見つける)。レジスタファイルの書込みは 1 つのポート(2 エントリの待ち行列)に集めてあり、これで面積が半分以下(7,685 → 3,196 LUT)になった |
| `ysd_soc.v` | アドレスデコード、ブロック RAM、I/O ブリッジ、バスエラー、終了ポート |
| `ysd8001.v` `ysd8002.v` `ysd8003.v` `ysd8004.v` `ysd8003_spi.v` | YSD8001 / YSD8002 / YSD8004 / YSD8003A(パラメータ `WRITE_EN`)とその SPI。動作の正本は `sim.c`(`ref/` の RTL は YSD8800 用の別バスなので、そのままは使わず、レジスタの意味を合わせて書き直した) |
| `psram_if.v` `tn9k_pll.v` `tn9k_top.v` | PSRAM との橋渡し(クロック乗換え)、PLL、トップ(ピン、リセット、LED) |

## 検証
- **命令トレースの一致**: `fpga/sim/cmp_trace.sh` が C シミュレータ(`ysd-sim -t`)と RTL(Verilator)で同じプログラムを走らせ、命令ごとに PC、R0-R15、NZVC を比べる。`isa_test`(ISA 全体の自己検査。タイマ割込みまで 674 命令)、C のテスト 11 本(`t_ctrl` 39,553 命令、`t_str` 53,116 命令、`t_long` 15,176 命令ほか)が**完全一致**。一致しなくなるのは、UART の送信待ちループやタイマ割込みの到着点がサイクルモデルの違いで変わる場所だけ。
- **SoC 全体**: Verilator で、SD カードのモデル(SPI)と UART の線を使って YMK を SD から、FUZIX を UART から起動してシェルまで動かした(`fpga/sim/tb_soc.cpp`)。`make test` に入っている。
- **実機(Tang Nano 9K)**: ブート ROM → YMK(`help` ほか)→ FUZIX(`ls`、`cat`、`ps`、`forktest`、`sigtest`)。出力はシミュレータと同じ。2026-10-17 に、読出し専用の YSD8003(`tn9k_top.v` が `SD_WRITE_EN=1'b0`)のビットストリームで FUZIX を UART ブートし、`forktest` と、スロットの NitrOS-9 のカードに対する `/dev/hd1`(カードを読み、FUZIX のファイルシステムではないと判定して `init: no file system on the SD card`。書込みは無い)を確認した。YSD8003A の書込み(`SD_WRITE_EN=1`)は実機では未確認(予備のカードで行う)。

## 制限
- プログラム ROM が無いので ROMFS モードは使えない。
- ボードの SD スロットに入っているカードの内容は触っていない(OS が無いと判定して UART 起動に進む)。SD からの起動はシミュレータ(SD カードモデル)で確認した。実機の SD からの起動は、カードにイメージを書いて試す必要がある。
- ビットストリームはフラッシュに書いていない(`openFPGALoader -f` で書けるはずだが試していない。書くとボードの既存の設計が消える)。
- 速度は 33.75 MHz のマルチサイクル設計。FUZIX の起動は数秒。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-12 | 初版(CPU RTL、周辺、SoC、Tang Nano 9K、UART ブート、Verilator 検証) |
| 0.1.0 | 2026-10-17 | YSD8003A(カードへの書込み、`docs/YSD8003A.md`)を RTL に追加。Verilator のカードモデルに CMD24。Gowin のビルドでタイミングを満たすことを確認(実機へは未書込み) |
| 0.1.0 | 2026-10-17 | 実機で FUZIX を読出し専用の YSD8003 ビットストリームで確認。`uartboot.py` が UART を USB の ID で探す。`tn9k_top.v` は `SD_WRITE_EN=1'b0`(書込みを有効にするのは予備のカードを用意してから) |
