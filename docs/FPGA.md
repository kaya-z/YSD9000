# FPGA 版(Sipeed Tang Nano 9K)

YSD9000_poc を **Sipeed Tang Nano 9K**(Gowin GW1NR-LV9QN88PC6/I5)の上に作る。CPU の RTL は `docs/ISA.md` と C シミュレータ(`src/sim/sim.c`)を正本として新規に書いた(`fpga/rtl/ysd9000_cpu.v`)。**実機で SORA と FUZIX が起動し、シェルまで動く。**

> 先行実装として MC6809 版(sbc09)の Tang Nano 9K 設計を参考にした(読むだけで改変していない)。PSRAM コントローラ(Feng Zhou、Apache-2.0)は `fpga/vendor/psram/` にそのまま入れてある。PLL の設定と実機での PSRAM の注意点(81 MHz では動かない)は先行実装の記録による。

```
 27MHz ─PLL─┬─ 72MHz ──▶ PSRAM コントローラ ──▶ 内蔵 PSRAM (RAM 704KB)         (33.75 MHz 版は 67.5 MHz と 33.75 MHz)
            ├─ 72MHz 90° ▶ PSRAM クロックピン
            └─ 4MHz (= 72MHz / 18) ──▶ ysd_soc ─┬─ ysd9000_cpu  (16bit、MMU、特権/ユーザ、割込み)
                                     ├─ ブート ROM 8KB(F0000-F7FFF の窓の、ページ 0 と 7 だけ。ローダだけが入る)  / ブート RAM 16KB (F8000-FBFFF)
                                     ├─ YSD8001 UART (16 段 FIFO)  ── USB シリアル(BL702、9600 8N1)
                                     ├─ YSD8002 タイマ(100 Hz)  YSD8004 割込みコントローラ
                                     ├─ YSD8003A ストレージ(SPI モードの microSD、読出しと 1 ブロック書込み。`WRITE_EN=0` で読出しのみの YSD8003)
                                     ├─ YSD8005 HDMI テキストディスプレイ(80x25、640x480@60 の DVI) ── HDMI コネクタ
                                     └─ YSD8F00 終了・デバッグポート(終了で CPU が止まる。デバッグ文字は UART へ)
 27MHz ─PLL(別)─ 126MHz ─ OSER10 ─ TMDS(25.2MHz の画素クロックで YSD8005 の端末と表示が動く)
```

## 使い方
```
make                 # ツール一式
make fpga-bit        # ビットストリーム: build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs (約 5 分。Gowin IDE は /usr/local/IDE)。通常の運用向け: YSD8003A(カードに書く)
make fpga-bit-ro     # 読出し専用の YSD8003(カードを書き換えない): build/fpga/tn9k_ro/impl/pnr/ysd9000_tn9k_ro.fs
make fpga-bit-fast   # CPU が 33.75 MHz の版(速いが仕様の 4 MHz ではない): build/fpga/tn9k_fast/impl/pnr/ysd9000_tn9k_fast.fs   (読出し専用は fpga-bit-ro-fast)
make fpga-load       # FPGA の SRAM に書く(電源を切ると消える。ボードのフラッシュは書き換えない)
python3 fpga/scripts/uartboot.py build/disk.img          # SORA を UART 経由で起動(下記)
python3 fpga/scripts/uartboot.py build/fuzix/fuzix.img   # FUZIX
make fpga-sim        # Verilator のモデル(CPU 単体と SoC 全体)
```
- **コンソール**: ボードを USB につなぐと FT2232 の USB シリアルが 2 つ見える(インターフェース 0 = JTAG、1 = UART)。FPGA につながっているのはインターフェース 1 の方で、`uartboot.py` が USB の ID(0403:6010)から自動で探す(他に USB シリアル、例えば PL2303 があると `ttyUSB` の番号がずれる。`-p` で指定もできる)。9600 8N1、フロー制御なし(仕様の速度。`UART_BAUD` のリセット値は 4 MHz 版が 416、33.75 MHz 版が 3515)。
- **リセット**: ボタン S1(配線は `sys_resetn`)。書き込み直後も同じ手順で始まる。
- **LED**(点灯 = 1): 0 動作中(点滅)、1 SYSTEM READY(PLL がロックし、リセットが解除され、PSRAM の初期化が終わった。CPU が止まっても点いたまま)、2 SD カードの準備ができた(点灯。初期化に失敗している間は点滅)、3 SD が忙しい/初期化中、4 OS が起動した(ブートローダが OS に制御を渡すと点灯。終了ポート = `shutdown` / `reboot` とリセットで消える)、5 止まった(終了ポート、HALT、ダブルフォルト)。LED2 と LED4 は sbc09 のボードと同じ挙動。
- デバッグ出力は簡潔にしてある: ブートローダの 2〜3 行、`uartboot.py` の進捗(64 セクタごと)、LED。

### SD カードから起動する
SD カードのイメージ(`ysd-mkdisk` が作る `build/disk.img` や `build/fuzix/fuzix.img`)をカードの先頭から**生のブロックとして**書く。**デバイス名を必ず確かめてから**(間違えるとそのディスクを壊す):
```
sudo dd if=build/fuzix/fuzix.img of=/dev/sdX bs=512 conv=fsync
```
カードをボードのスロットに入れて S1 を押すと、ブートローダがカードの LBA 0 を読み、OS があれば読み込んで起動する(DOS モード)。カードは SDHC/SDXC のみ(SDSC は初期化に失敗して「カード無し」になる)。

### UART から起動する(SD カードに書かずに試す)
FPGA 用のブート ROM(`fpga/boot/fboot.s` = `os/hal/sdboot.s` に `UARTBOOT` を足したもの)は、カードに OS が無いと **5 秒間 UART で画像を待つ**。`uartboot.py` は同期バイト `A5` を送り、ローダが `.` で「次のセクタをどうぞ」と返すたびに 512 バイトずつ送る(必要なセクタだけ: ヘッダ、カーネル、プログラムアーカイブ/ルート。SORA のイメージ約 560 セクタ、FUZIX は約 530 セクタ。数秒で終わる)。終わるとそのままターミナルになる(Ctrl-] で終了)。オプション: `-t 秒` で対話せずに出力を見せる、`--wait パターン --send 文字列` でプロンプトが出たら文字列を打つ。使い方の例(書き込み直後にすぐ起動し直すため、先に `uartboot.py` を待たせる):
```
python3 fpga/scripts/uartboot.py build/fuzix/fuzix.img -t 60 --wait '# ' --send 'ls /bin\nforktest\n' &
openFPGALoader -b tangnano9k build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs
```

## メモリマップ(物理)
`docs/ISA.md` §8 のうち、プログラム ROM(B0000-EFFFF)だけが無い(アクセスするとバスエラー。SORA の ROMFS モードは使えず、SD/UART から起動する DOS モードだけ)。

| 範囲 | 実体 |
|---|---|
| 00000-AFFFF | PSRAM(RAM 704KB。電源投入時の内容は不定) |
| F0000-F7FFF | ブート ROM(`kernel_fpga.hex` のページ 0 = リセットベクタと、ページ 7 = ローダ。8 KB だけ実体がある。ほかのページは 0。書込みはバスエラー。`ROM_FOLD=0` で 32 KB の全部(Verilator の適合試験用)) |
| F8000-FBFFF | ブロック RAM(ブート RAM) |
| FFC80-FFC87 / FFC90-FFC9F / FFCA0-FFCB1 / FFCB2-FFCB5 / FFCC0-FFCC7 | YSD8001 UART / YSD8002 タイマ / YSD8003 ストレージ / YSD8004 割込み / YSD8005 HDMI テキストディスプレイ |
| FFF00-FFF0F | YSD8F00(`FFF00` に書くと終了、`FFF02` はデバッグ文字 → UART) |
上のほかはバスエラー。I/O の 16 ビットアクセスは、SoC が下位バイト、上位バイトの順の 2 回の 8 ビットアクセスに分ける(シミュレータと同じ)。

## クロックと速度
- 27 MHz → PLL → **72 MHz**(PSRAM コントローラ。81 MHz では動かない)と、その 1/18 の **4 MHz**(CPU と SoC。仕様の `docs/ISA.md` のクロック)。2 つのクロックは同じ PLL の整数比で、RAM の受け渡し(`psram_if.v`)は要求/応答のレベルのハンドシェイク(2 段の同期)なので比に依らない。
- **33.75 MHz 版**(`make fpga-bit-fast`、`CPU_FAST=1`): PSRAM 67.5 MHz とその 1/2 の 33.75 MHz。約 8 倍速いが、仕様のクロックではない(ペリフェラルのリセット値が下の表のとおり変わる)。実時間の速度が要るときの選択肢で、通常の運用は 4 MHz 版。
- CPU は複数サイクルの FSM(1 命令あたり平均 数十クロック)。4 MHz 版の Fmax は CPU 側 28.5 MHz、PSRAM 側 74.1 MHz(制約 72 MHz で余裕は小さい)。33.75 MHz 版の CPU 側は 33.8 MHz(余裕がほとんど無い)。
- ペリフェラルの時間はクロック数で決まる。`CYCLE` / `CYCLO` はクロックごとに増える自走カウンタ。4 MHz 版は `docs/ISA.md` §9 のサイクル表と実時間で一致する。

| | 4 MHz 版(通常) | 33.75 MHz 版 |
|---|---|---|
| UART(9600 baud) | `UART_BAUD` のリセット値 416(仕様と同じ。1 文字 4,170 クロック) | 3515(1 ビット = 3516 クロック) |
| タイマ 100 Hz | `PERIOD` のリセット値 40,000(仕様と同じ) | 337,500 |
| SD の SPI クロック | 初期化中 400 kHz(DIV 4)、初期化後 2 MHz(DIV 0。仕様と同じ) | 400 kHz、8.4 MHz |
| UART 画像の待ち | 約 5 s | 約 5 s(ループの回数を変えてある) |

- UART は 9600 baud。4 MHz の CPU は 1 命令に数十クロックかかり、受信ループが 1 文字を取り出すのに 500〜1,200 クロックかかる。115200 baud(1 文字 350 クロック)では FIFO(16 文字)が追いつかず、約 35 文字を超える連続入力(貼り付け)が欠けた(Verilator の RTL で確認。FIFO の深さではなく、取り出しの速さが足りない)。9600 baud(1 文字 4,170 クロック)なら貼り付けも欠けない(実機の FUZIX で、回線速度いっぱいに 120 文字の 1 行、60 文字の 2 行、25 文字の 3 行を貼り付けて、すべて実行された。100 文字の 3 行は、FUZIX の tty 入力キュー(`TTYSIZ` = 132)であふれて欠ける。これは FUZIX の仕様で、先行入力が約 130 文字を超えると起きる)。UART で画像を送る `uartboot.py` は遅い(SORA のイメージ 約 6 分。通常の運用は SD カードからの起動)。
- 資源は下の「資源(LUT 数など)」を参照(今の構成は論理 94%、ブロック RAM 26/26)。

## RTL の構成(`fpga/rtl/`)
| ファイル | 内容 |
|---|---|
| `ysd9000_cpu.v` | CPU コア。バスは `bus_req/we/byte/addr/wdata` → `bus_ack/rdata/err`(要求は応答まで保持)。MMU(KMAP/UMAP 16 エントリ)、例外、割込み、MULDIV(DSP 1 個と 16 クロックの除算)、PUSHM/POPM を持つ。フォルトで命令は途中で止まるが、レジスタ/PC/フラグは最後の状態でだけ書くので再実行できる(POPM は読み出しを 2 回して、フォルトを書込み前に見つける)。レジスタファイルの書込みは 1 つのポート(2 エントリの待ち行列)に集めてあり、これで面積が半分以下(7,685 → 3,196 LUT)になった |
| `ysd_soc.v` | アドレスデコード、ブロック RAM、I/O ブリッジ、バスエラー、終了ポート |
| `ysd8001.v` `ysd8002.v` `ysd8003.v` `ysd8004.v` `ysd8003_spi.v` | YSD8001 / YSD8002 / YSD8004 / YSD8003A(パラメータ `WRITE_EN`)とその SPI。動作の正本は `sim.c`(`ref/` の RTL は YSD8800 用の別バスなので、そのままは使わず、レジスタの意味を合わせて書き直した) |
| `psram_if.v` `tn9k_pll.v` `tn9k_top.v` | PSRAM との橋渡し(クロック乗換え)、PLL、トップ(ピン、リセット、LED) |

## 検証
- **命令トレースの一致**: `fpga/sim/cmp_trace.sh` が C シミュレータ(`ysd-sim -t`)と RTL(Verilator)で同じプログラムを走らせ、命令ごとに PC、R0-R15、NZVC を比べる。`isa_test`(ISA 全体の自己検査。タイマ割込みまで 674 命令)、C のテスト 11 本(`t_ctrl` 39,553 命令、`t_str` 53,116 命令、`t_long` 15,176 命令ほか)が**完全一致**。一致しなくなるのは、UART の送信待ちループやタイマ割込みの到着点がサイクルモデルの違いで変わる場所だけ。
- **SoC 全体**: Verilator で、SD カードのモデル(SPI)と UART の線を使って SORA を SD から、FUZIX を UART から起動してシェルまで動かした(`fpga/sim/tb_soc.cpp`)。`make test` に入っている。
- **画面なしのモデル**: `ysd_soc.v` のパラメータ `HDMI`(既定 1)を 0 にすると、HDMI の画面(`ysd8005`)を作らない(`hold` なし、レジスタは 0、PSRAM の読みなし)。Verilator のビルド `soc_nh` と `soc_baud_nh`(`fpga/sim/Makefile`)がそれで、画面を調べない試験(OS の起動、UART ブート、MK09 の貼り付けと書込み、メモリ検査の NG など)に使う。20M クロックが 16.1 秒 → 7.5 秒(約 2.2 倍)。画面の試験(`p8005`、メモリ検査の画面)は今までのビルド。FPGA の合成は `HDMI=1` のままで変わらない。
- **実機(Tang Nano 9K)**: ブート ROM → SORA(`help` ほか)→ FUZIX(`ls`、`cat`、`ps`、`forktest`、`sigtest`)。出力はシミュレータと同じ。2026-10-17 に、読出し専用の YSD8003(`tn9k_top.v` が `SD_WRITE_EN=1'b0`)のビットストリームで FUZIX を UART ブートし、`forktest` と、スロットの NitrOS-9 のカードに対する `/dev/hd1`(カードを読み、FUZIX のファイルシステムではないと判定して `init: no file system on the SD card`。書込みは無い)を確認した。YSD8003A の書込み(`SD_WRITE_EN=1`)は下の「SD カードへの書込みの実機試験」で確認した。

## 制限
- プログラム ROM が無いので ROMFS モードは使えない。
- 読出し専用のビットストリーム(`make fpga-bit`)は、スロットのカードを書き換えない(ほかの OS のカードが入っていても安全)。SD からの起動は実機でも確認した(下記)。以前の記述: 実機の SD からの起動は、カードにイメージを書いて試す必要がある。
- ビットストリームのフラッシュへの書込み: `openFPGALoader -b tangnano9k -f build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs`(書くとフラッシュにあった設計は消える)。通常の運用はこれ: **フラッシュに書いて、電源投入で SD カードから OS を起動し、OS がカードに書く**(下記「通常の運用」)。電源を入れるか `openFPGALoader -b tangnano9k -r` で、フラッシュから読み込んで起動する(カードに OS が無いと UART 起動を 5 秒待つ)。
- 速度は 4 MHz のマルチサイクル設計(33.75 MHz 版の約 1/8)。33.75 MHz 版では FUZIX の起動は数秒。

## HDMI(YSD8005。`docs/YSD8005.md`)
ボードの HDMI コネクタに、UART の送信と同じ文字が 80 × 25 の文字画面として出る(640 × 480 @ 60 Hz の DVI。音声なし)。ソフトの変更は要らない: SORA、FUZIX、MK09 の出力、ブートローダのメッセージがそのまま映る。入力は USB シリアルのまま。
- モニタは 640 × 480 @ 60 を受け付けるもの。HDMI の端子に直接つなぐ(KVM スイッチ越しだと映らないモニタがある)。
- ブロック RAM を節約するため、ブート ROM は 8 KB(リセットベクタとローダだけ)にした(SORA の ROM 版カーネルは入らない。FPGA では SD か UART から読み込んだカーネルだけが動く)。
- 画素クロックのための 2 つ目の PLL(126 MHz)を使う。ピンは `fpga/constraints/ysd8005.cst`。
- 検証: Verilator で TMDS の出力を DVI のモニタと同じように復号し、画面の内容とフォントから作った 640 × 480 の画像と一致することを確認した(`tests/periph/hdmi_check.py`)。ボード上の目視は、モニタをつないだ状態で確認すること。

## 資源(LUT 数など)
`main` `0bc468c` のソースを Gowin V1.9.11.03 Education で合成、配置配線した結果(2026-12-25、Tang Nano 9K、通常のビットストリーム、CPU 4 MHz、`SD_WRITE_EN=1`)。モジュールごとの数は合成(配置配線の前)のレポート `ysd9000_tn9k_syn_rsc.xml` から `fpga/scripts/lutreport.py` が作る(ALU は加算器などを表す Gowin の部品で、LUT と別に数える。LUT + ALU がロジックの使用量)。
| 部分 | LUT | ALU | LUT+ALU | FF | BSRAM | SSRAM | DSP |
|---|--:|--:|--:|--:|--:|--:|--:|
| CPU YSD9000 (`ysd9000_cpu.v`) | 3723 | 166 | 3889 | 642 | 0 | 24 | 1 |
| YSD8001 UART (`ysd8001.v`) | 173 | 20 | 193 | 150 | 0 | 4 | - |
| YSD8002 timer (`ysd8002.v`) | 76 | 96 | 172 | 181 | 0 | 0 | - |
| YSD8003A SD controller (`ysd8003.v`, `ysd8003_spi.v`) | 812 | 32 | 844 | 336 | 1 | 0 | - |
| YSD8004 interrupt controller (`ysd8004.v`) | 8 | 0 | 8 | 11 | 0 | 0 | - |
| YSD8005 HDMI text display (`ysd8005*.v`) | 1538 | 273 | 1811 | 711 | 13 | 4 | - |
|   terminal (`ysd8005_term.v`) | 899 | 155 | 1054 | 271 | 2 | 0 | - |
|   display timing (`ysd8005_video.v`) | 116 | 42 | 158 | 128 | 0 | 4 | - |
|   TMDS encoders x3 (`ysd8005_tmds.v`) | 105 | 39 | 144 | 33 | 0 | 0 | - |
|   character decoder (`ysd8005_decode.v`) | 342 | 30 | 372 | 128 | 0 | 0 | - |
|   glyph engine (`ysd8005_glyph.v`) | 50 | 7 | 57 | 71 | 0 | 0 | - |
|   look-up transfer (`ysd8005_xfer.v`) | 3 | 0 | 3 | 42 | 0 | 0 | - |
|   of YSD8005 itself: CDC, registers, VRAM (3 copies), line buffer, font ROM | 23 | 0 | 23 | 38 | 11 | 0 | - |
| SoC glue (`ysd_soc.v`: bus, address decode, boot ROM / boot RAM) | 305 | 31 | 336 | 183 | 12 | 0 | - |
| PSRAM interface (`psram_if.v`) | 96 | 19 | 115 | 119 | 0 | 0 | - |
| PSRAM arbiter (`ysd_psram_arb.v`) | 84 | 0 | 84 | 98 | 0 | 0 | - |
| kanji loader (`ysd8005_loader.v`: SPI flash -> PSRAM) | 185 | 0 | 185 | 129 | 0 | 0 | - |
| PSRAM controller (`psram_controller.v`) | 77 | 14 | 91 | 112 | 0 | 0 | - |
| top (`tn9k_top.v`: reset, LEDs, clock domains) | 20 | 36 | 56 | 84 | 0 | 0 | - |
| **合成の合計(配置配線の前)** | 7097 | 687 | 7784 | 2756 | 26 | 32 | 1 |

配置配線の後(`ysd9000_tn9k.rpt.txt`、Resource Usage Summary):
* Logic: 8063/8640(94%)
* LUT / ALU / ROM16: 7871(7084 LUT, 787 ALU, 0 ROM16)
* SSRAM(RAM16): 32
* レジスタ(FF): 2756/6771(41%)
* CLS(スライス): 4169/4320(97%)
* BSRAM: 26/26(100%)
* DSP: 0.5/10
* Fmax: CPU 側 24.2 MHz(制約 4 MHz)、PSRAM 側 72.66 MHz(制約 72 MHz。余裕は 0.9%)、画素クロック 39.9 MHz(制約 25.2 MHz)。違反(TNS)なし。
* 2026-10-19 の値(論理 90%、CLS 96%)から、論理が 288 増えた。主に CPU、SD(YSD8003A)、PSRAM 接続(DMA の連続転送)。
* CPU 33.75 MHz の構成は、今回は合成していない。以前の値(論理 87%、CPU 側の余裕 0.04%)は古い。
* 配置は `place_option 1`(`fpga/scripts/build.sh`)。
* BSRAM が 26/26: ブート ROM 4、ブート RAM 8、SD のセクタバッファ 1、YSD8005 のフォント ROM 2・VRAM 2 面 6・端末の入力キュー 2。うち漢字(v0.2)で 3 つ増えた(漢字用の VRAM 3 面目 2、ラインバッファ 1。YSD8005 は計 13)。ブート ROM を 32 KB のままにする(16 個)と YSD8005 が入らない(HDMI を入れる前は ROM 16 + 8 + 1 で 25/26 だった)。

### メモリ検査(ブート ROM 1.1.0)
FPGA 版のブート ROM(`fpga/boot/fboot.s`、`os/hal/sdboot.s` の `MEMTEST`)は、タイトルのあとに RAM(物理 00000〜AFFFF、704 KB)を検査する。sim09 の FPGA 版の `Memory >>>> OK 2048K` に合わせたもので、sim09 は CPU が動く前に RTL が行うが、こちらはブート ROM(ソフト)が行う。
```
YSD9000_poc boot ROM 1.2.0 (HDMI)
MEMORY CHECK >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>> OK 704K

  SD card : OS found, loading (DOS mode)
```
- 3 回(`5555`、`AAAA`、フレームごとに始まりの違う連番)、全フレームを書いてから全フレームを読み戻して比べる(連番は、アドレス線が 1 本つながっていないなどで 2 つのアドレスが同じ番地になっているのを見つける)。フレームは 4 KB ずつ、ウィンドウのページ D(D000〜DFFF)に写して調べる(MMU を使うので、検査の前にローダのメモリマップ `setup_map` を作る)。
- 64 KB 読み戻すごとに `>` を 1 つ(704 KB を 3 回で 33 個)。**HDMI の画面では `>` が緑**(UART には色の指定を送らない)。終わると ` OK 704K` と、空行を 1 行。検査の間だけ YSD8005 の MIRROR を切って(CTRL = 2)、検査の文字は UART と HDMI の DATA に別々に出す。UART が送り終わるのを待ってから MIRROR を戻す。食い違いがあれば ` NG @xxxxx`(最初の食い違いの物理アドレス 16 進 5 桁)を出して、そのまま起動を続ける。食い違いのあるフレームは、その回の残りを調べない(最初の 1 つだけ報告する)。
- 検査は RAM の内容を壊す。ソフトリセット(`reboot`)でも、ブート ROM が走り直すので検査が走る(OS はカードから読み直されるので問題ない)。
- 時間: 実機で測る(下に記す)。シミュレータ(`ysd-sim`)と ROMFS モードの `sdboot.s`、Verilator の試験用モデル(`fpga/boot/fboot_sim.s`、`build/fpga/bootrom_sim.mem`)は検査しない(遅くなる)。Verilator で検査を試すには `+rom=build/fpga/bootrom.mem`、故障を作るには `-X 番地`(その番地のビット 0 が 1 に固定された RAM)を付ける(`tests/run_tests.sh` の `FPGA_LONG`)。

### 漢字(YSD8005 v0.2)
HDMI の画面は漢字を出せる(JIS X 0208 の記号・英数・かな・ギリシャ・キリルと第 1 水準漢字。UTF-8 / EUC-JP / Shift_JIS。仕様は `docs/YSD8005.md` §8)。字形は**漢字画像**(`fpga/data/kanji.bin`、185,856 バイト)にあり、ボードの **SPI フラッシュの 0x100000 番地**に書いておく。電源を入れるたび(リセットのたび)に FPGA が PSRAM の 0x200000 番地へ写す(約 0.1 秒。写し終えると YSD8005 の STATUS bit2 が立つ)。写せなければ(フラッシュに画像が無ければ)漢字は箱で出る。英数字は影響を受けない。
```sh
# 先にビットストリームを書く(-f はフラッシュ全体を消す)。そのあとで漢字画像を 0x100000 番地に書く(約 1〜2 分)
openFPGALoader -b tangnano9k -f build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs
openFPGALoader -b tangnano9k --external-flash -f --verify -o 1048576 fpga/data/kanji.bin
openFPGALoader -b tangnano9k -r         # 再起動(フラッシュから読み込む)
```
- 画像を書き直すだけなら 2 つ目だけでよい(ビットストリームは 0 番地から 1 MB の手前に収まる)。ビットストリームを書き直したら、画像ももう一度書く。
- 画像が書けたかは、シェルから YSD8005 の STATUS(物理 FFCC2)を読んで bit2 を見る。または HDMI に「漢字」を出す(UTF-8 の端末なら `echo 日本語` など)。
- フラッシュのピン: CS 60、CLK 59、MOSI 61、MISO 62(ボードの SPI フラッシュ。構成が終わったあとは GPIO として使う。`build.sh` の `use_mspi_as_gpio`)。
- PSRAM は CPU の RAM(0〜AFFFF)と漢字画像(200000〜)で分ける。要求元は 4 つ(CPU、復号器、グリフ読み出し器、ローダ)で、`ysd_psram_arb.v` が順に PSRAM のコントローラにつなぐ。
- 資源: 上の表(論理 89%、BSRAM 26/26、PSRAM 側の Fmax 74.1 MHz)。

## SD カードへの書込みの実機試験
実機(Tang Nano 9K、書込み有効のビットストリーム、スクラッチ用の SD カード)で、FUZIX と MK09 の両方が**カードから起動し、ファイル、ディレクトリ、コピー、大きいファイルをカードに書き、FPGA を書き直して(リセットして)起動し直しても読み戻せる**ことを確認した(2026-10-17、`fpga/scripts/sdtest.py`)。
手順: (1) **スクラッチ用のカード**に OS のイメージを `dd` で書く(FUZIX は `build/fuzix/fuzix.img`、MK09 は `mk09/build/mk09.img`。大事なカードには使わない)、(2) `make fpga-bit` で書込み有効のビットストリームを作る(読出し専用にしたいときは `make fpga-bit-ro`)、(3) カードをボードに挿して `python3 fpga/scripts/sdtest.py fuzix`(または `mk09`)。スクリプトは SRAM への書込み → カードから起動 → ファイルなどを作る → もう一度 SRAM に書く(= リセット)→ 読み戻して比べる、を行う。
* FUZIX: 23,086 バイトのファイル、ディレクトリ、コピー、追記。リセットは `sync` だけで行うので、起動時に `init` が `fsck` で整えてから読み書きでマウントする(ここで見つかった欠陥の修正は `docs/FUZIX.md`)。
* MK09: `shutdown` で同期してからリセット。`wc` の行数、語数、バイト数が元のファイルと同じ。
* MK09 の試験は 1 文字 30 ms で打ち込む(シリアルは 9600 baud)。
* SORA: `build/disk.img` をスクラッチ用のカードに `dd` で書き、通常のビットストリームで電源投入相当の再読み込みをすると、ローダが SD から SORA を起動して `sora>` が出る。`help`、`ps`、`free`、`ls`、`cat /etc/motd`、`run hello`、`run sieve`、`run sdhello`(カード上のアプリ)を確認した。入力は 1 文字 30 ms でも、1 行をまとめて送っても欠けない(試験のとき、同じポートを `minicom` が開いていると受信を取り合って文字が欠ける。ポートは 1 つのプログラムだけが開く)。

## 通常の運用(フラッシュ + SD カード)
1. `make fpga-bit` のビットストリームをフラッシュに書く(1 回)。以後は電源を入れるだけで、ローダが SD カードの LBA 0 を読み、OS(SORA、FUZIX、MK09)があれば RAM に読み込んで起動する。無いと UART からの画像を 5 秒待ち(開発用: `uartboot.py`)、来なければ停止メッセージを出して止まる。
2. OS はカードに書く(FUZIX は `/mnt`、MK09 は FAT16 の全体)。**カードにはこのためのイメージを書いておく**(`dd`。FUZIX は `build/fuzix/fuzix.img`、MK09 は `mk09/build/mk09.img`)。ほかの用途のカードを挿しても、OS が無ければ読むだけで止まる(書き込まない)。FUZIX は、FUZIX のファイルシステムでないカードには `fsck` もマウントもしない(`init` が先頭を調べる)。
3. **電源を切る前に**書き出しを済ませる: FUZIX は `shutdown`(または `umount /dev/hd1`)、MK09 は `shutdown`。`reboot`(FUZIX、MK09、SORA)は書き出してから**システムリセット**をかけ、カードからもう一度起動する(リセットボタンを押さなくてよい)。そうしないと最後の変更が失われることがある。電源を突然切っても、FUZIX は次の起動で `fsck` が整える。MK09 の FAT16 には整合性を直す仕組みが無いので、ファイルを書いている最中の電源断では FAT が壊れうる(そのときは PC の `fsck.fat` で直せる)。
4. 読出し専用にしたいとき(カードを守りたいとき)は `make fpga-bit-ro` のビットストリームを書く。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-12 | 初版(CPU RTL、周辺、SoC、Tang Nano 9K、UART ブート、Verilator 検証) |
| 0.1.0 | 2026-10-17 | YSD8003A(カードへの書込み、`docs/YSD8003A.md`)を RTL に追加。Verilator のカードモデルに CMD24。Gowin のビルドでタイミングを満たすことを確認(実機へは未書込み) |
| 0.1.0 | 2026-10-17 | 実機で FUZIX を読出し専用の YSD8003 ビットストリームで確認。`uartboot.py` が UART を USB の ID で探す。`tn9k_top.v` は `SD_WRITE_EN=1'b0`(書込みを有効にするのは予備のカードを用意してから) |
| 0.1.0 | 2026-10-17 | YSD8005(HDMI テキストディスプレイ)を追加。ブート ROM を 8 KB に(ローダだけ)。資源の表(LUT 数)を追加 |
| 0.1.0 | 2026-10-17 | 実機で SD カードからの起動と、FUZIX と MK09 のカードへの書込み(リセット後の読み戻しまで)を確認(`make fpga-bit-sdw`、`sdtest.py`) |
| 0.1.0 | 2026-10-17 | 読出し専用のビットストリームをボードのフラッシュに書いて、電源投入相当の再読み込みで起動することを確認 |
| 0.1.0 | 2026-10-17 | 通常のビットストリームを書込み有効(YSD8003A)に。読出し専用は `make fpga-bit-ro`。通常の運用(フラッシュ + SD カード)の節を追加 |
| 0.1.0 | 2026-10-17 | 実機で SORA を SD カードから起動して確認。`uptime` を符号なしで表示(327 秒を超えると負の値になっていた)。`tests/run_tests.sh` の `${@:2}` を `sh` で動く書き方に(`make test` で RTL の周辺試験 4 件が失敗していた) |
| 0.1.0 | 2026-10-17 | SORA とブート ROM の改行を CR LF に(LF だけだと minicom と HDMI の端末が行頭に戻らず、改行されないように見えた)。`console.fs` の `tx`、`kemit`、`sdboot.s` の `puts`。試験は `ps`/`free` の行末の CR を除いて比較 |
| 0.1.0 | 2026-10-17 | CPU のクロックを仕様の 4 MHz に(PLL 72 MHz / 18。`tn9k_pll.v` の FAST、`tn9k_top.v` のリセット値、`make fpga-bit`)。33.75 MHz 版は `make fpga-bit-fast`。UART 画像の待ちは表示どおり約 5 秒に(以前は 33.75 MHz で約 40 秒だった) |
| 0.1.0 | 2026-10-18 | LED1 を SYSTEM READY に(リセット解除と PSRAM の初期化完了で点灯。以前は CPU が走っている間) |
| 0.2.0 | 2026-10-18 | ソフトリセット: `ysd_soc.v` に YSD8F00 RESET(FFF06)。UART の送信が空になってから `rst_n` と同じリセットが CPU と周辺にかかる(RAM、PSRAM、クロックは対象外)。`reboot` が使う。ビットストリームの再ビルドが必要 |
| 0.2.0 | 2026-10-19 | YSD8005 の漢字: 漢字画像(SPI フラッシュ 0x100000 → PSRAM 0x200000)、PSRAM の調停器、ローダ、書込み手順。資源は論理 84%、BSRAM 26/26 |
| 0.2.1 | 2026-10-19 | 資源の表を漢字を入れた版に更新(復号器、グリフ読み出し器、調停器、ローダの行を追加) |
| 0.2.2 | 2026-10-19 | ブート ROM 1.1.0: RAM の検査(`MEMORY CHECK >>>> OK 512K`、HDMI では `>` が緑、OK のあとに空行)。Verilator の試験用 ROM(`bootrom_sim.mem`)は検査しない |
| 0.2.3 | 2026-10-22 | CPU の状態の併合(`ysd9000_cpu.v` 0.2.0)後の資源と Fmax(論理 87%、CLS 94%、CPU 側 26.5 / 34.3 MHz)。33.75 MHz 版は命令の取り出しの併合を外す(`CPU_MERGE`)。ループが速くなったので UART 画像の待ちのループ回数を変更(4 MHz 版 5 → 7、33.75 MHz 版 41 → 59。約 5.5 秒) |
| 0.2.4 | 2026-10-22 | CPU に 1 ワードの先読み(`docs/PIPELINE.md` の A)。論理 89%、CLS 95%、配置を `place_option 1` に。UART 画像の待ちのループ回数を 8(4 MHz 版)、50(33.75 MHz 版)に |
| 0.2.5 | 2026-10-23 | `psram_if.v` 0.2.0: RAM の応答を 1 段のフリップフロップで返し、読んだ次の 1 ワードも先に読む(`docs/PIPELINE.md` の「実施: PSRAM の読み先」)。漢字ローダの待ちカウンタに零フラグ(`ysd8005_loader.v` 0.1.1)。論理 89%、CLS 95% |
| 0.2.6 | 2026-10-23 | RAM の書込みの先渡し(`ysd_soc.v` 0.3.0、`RAM_POST`)。Fmax を更新 |
| 0.2.7 | 2026-10-24 | `TSTZ`(ISA 0.3.0)の後の資源と Fmax(論理 90%、CLS 96%。33.75 MHz 版の CPU 側の余裕は 0.04%) |
| 0.2.8 | 2026-10-24 | `ysd_soc.v` のパラメータ `HDMI`(0: 画面を作らない)。Verilator のモデル `soc_nh` `soc_baud_nh`(約 2.2 倍速い)。FPGA の合成は変わらない |
| 0.2.9 | 2026-10-25 | **ブート RAM の修正**(`ysd_soc.v` 0.3.3): 書込み用と読み出し用に別々のアドレスを使っていたため、ツールが 2 ポートの RAM に合成し、実機で 1 ビットだけ違う値が格納された(SORA が起動直後に panic した。SORA だけがブート RAM をスタックと変数に使う。シミュレータでは起きない)。読み書きに同じアドレス(`a_m`)を使う 1 ポートの形にして直した。`fpga/hwtest/`: 実機のブート RAM 試験(`bramtest.s`)、UART で画像を送って結果を読む `runimg.py` `runymk.py`、`run.sh`(SD カードを抜いて使う)。`build.sh` の `NOFEAT=1`(先読みと書込みの先渡しを外したビットストリーム)。Verilator: `soc_psf`(折りたたみ ROM)、`tb_ps` の SD カード、`psram_model` の `+jit=N`(応答のゆらぎ) |
| 0.3.0 | 2026-11-29 | RAM を 704 KB(00000-AFFFF)に拡張(`psram_if.v` と `ysd_soc.v` の RAM アドレスを 20 ビットに。プログラム ROM の窓は B0000-EFFFF)。ブート ROM のメモリ検査は `OK 704K` |
| 0.4.0 | 2026-12-25 | 資源と Fmax を現在のソースの値に(論理 94%、CLS 97%、BSRAM 26/26、PSRAM 側 72.66 MHz)。`lutreport.py` が `gh.hdmi` を見つけられなかったのを直した |
| 0.4.1 | 2026-12-27 | ブート ROM 1.2.0: タイトル行に表示の種類(`(HDMI)` など) |
| 0.4.2 | 2026-12-27 | メモリ検査の表示を 704 KB の値に、「クロックと速度」の古い資源の数値を削除 |
