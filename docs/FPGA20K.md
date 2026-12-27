# Tang Nano 20K への移植 v0.12

<!-- 状態: v0.5 実機(Tang Nano 20K)でマシン全体を確認済み: SDRAM、ブート ROM、SD、SORA、NPU(p8007 / p8007r)、HDMI 画面と漢字。未確認: NPU の DMA、SDRAM の高速化 -->

YSD9000_poc を Sipeed Tang Nano 20K(GW2AR-LV18QN88C8/I7)に載せる。目的は YSD8007 NPU(`docs/YSD8007.md`)を実機で動かすこと。Tang Nano 9K では BSRAM が 26/26 で NPU の 16 個が入らない。20K は BSRAM が 46 個ある。

## 現状の資源(2026-12-25)
`main` `0bc468c` のソースを Gowin V1.9.11.03 Education で合成、配置配線した。CPU 4 MHz、SDRAM 72 MHz。下の各節の値は、それぞれを書いた時点のもの。

| 資源 | HDMI ビルド(`tn20k`) | LCD ビルド(`tn20k_lcd`) |
|---|---|---|
| 論理(LUT+ALU) | 17,971 / 20,736(87%) | 18,009 / 20,736(87%) |
| LUT / ALU | 14,401 / 3,180 | 14,592 / 3,051 |
| SSRAM(RAM16) | 65 | 61 |
| レジスタ | 7,464 / 15,915(47%) | 7,294 / 15,915(46%) |
| CLS | 9,675 / 10,368(94%) | 9,648 / 10,368(94%) |
| BSRAM | 45 / 46(98%) | 39 / 46(85%) |
| DSP | 10 / 24(42%) | 10 / 24(42%) |
| I/O ポート | 26 / 66 | 23 / 66 |
| PLL | 2 / 2 | 1 / 2 |
| Fmax `clk_ram`(制約 72 MHz) | 75.27 MHz | 76.91 MHz |
| Fmax `clk_cpu`(制約 4 MHz) | 50.39 MHz | 53.49 MHz |
| Fmax `clk_pix`(制約 25.2 MHz) | 76.23 MHz | - |
| 違反(TNS) | 0 | 0 |

モジュール別(合成のレポート `ysd9000_*_syn_rsc.xml`。配置配線の後の数とは合わない):

| 部分 | HDMI: LUT+ALU | FF | BSRAM | LCD: LUT+ALU | FF | BSRAM |
|---|--:|--:|--:|--:|--:|--:|
| CPU YSD9000 | 3,692 | 643 | 0 | 3,764 | 643 | 0 |
| YSD8001 UART | 186 | 150 | 0 | 190 | 150 | 0 |
| YSD8002 タイマ | 177 | 181 | 0 | 178 | 181 | 0 |
| YSD8004 割込み | 10 | 11 | 0 | 12 | 11 | 0 |
| YSD8003A SD | 865 | 337 | 2 | 881 | 337 | 2 |
| YSD8005 HDMI 文字画面 | 1,922 | 723 | 13 | - | - | - |
| YSD8008 GPU | 6,804 | 3,579 | 2 | 6,675 | 3,359 | 0 |
| YSD8009 LCD 出力 | - | - | - | 536 | 211 | 1 |
| YSD8009 LCD 文字画面 | - | - | - | 1,503 | 566 | 8 |
| YSD8007 NPU | 2,194 | 867 | 16 | 2,159 | 867 | 16 |
| 漢字ローダ | 187 | 129 | 0 | 189 | 129 | 0 |
| SDRAM(接続、調停、コントローラ) | 494 | 561 | 0 | 493 | 561 | 0 |
| その他(SoC の接続、ブート ROM / RAM など) | 790 | 283 | 12 | 826 | 279 | 12 |
| **合成の合計(配置配線の前)** | 17,321 | 7,464 | 45 | 17,406 | 7,294 | 39 |

* 余裕が小さいのは CLS(94%)と、HDMI ビルドの BSRAM(空き 1)。回路を足すときは、この 2 つを先に確かめる。
* 論理の大きい順は、GPU、CPU、NPU。
* CPU 33.75 MHz の構成は、今回は合成していない。

## 1. 構成
| 部分 | 内容 |
|---|---|
| クロック | **既定(`CPU_MHZ=4`): 27 MHz → 72 MHz(SDRAM コントローラ)、4 MHz(CPU と SoC = 72 MHz / 18。仕様のクロックで、9K の通常版と同じ)**。`CPU_MHZ=33`: 67.5 MHz と 33.75 MHz(9K の高速版と同じ。ビットストリームの名前に `_f`)。PLL は `fpga/rtl/tn20k_pll.v`(`FAST`) |
| RAM 704 KB | パッケージ内の 32 ビット SDR SDRAM(64 Mbit)。`fpga/rtl/sdram_if.v`(CAS 2、バースト 1、アクセスごとに自動プリチャージ。1 アクセス 7 クロック) |
| ブート ROM・ブート RAM | ブロック RAM(9K と同じ。ROM は折りたたんだ 8 KB) |
| コンソール | BL616 の USB シリアル(9600 baud)。UART のピンは 69 / 70 |
| SD カード | SPI モード(YSD8003A)。ピンは 81〜84 |
| NPU | YSD8007(`ysd_soc.v` の `NPU = 1`、`HDMI = 0`)。ローカルメモリは 2 ポートのブロック RAM(DPB)16 個に推論された |
| LED | 9K と同じ割り当て(0 生存、1 SYSTEM READY(PLL ロックと SDRAM 初期化の後)、2 SD の状態、3 SD の動作、4 OS 起動、5 停止) |
| HDMI 画面(YSD8005) | 640 × 480 の文字画面、漢字つき(第 2 段)。画面の読出し(復号器、グリフ)と漢字ローダは SDRAM を CPU と共有する(§2)。HDMI を入れない構成(第 1 段)は `HDMI=0 make fpga20-bit`(`build/fpga/tn20k_nh`) |
| SPI 液晶(YSD8009、**HDMI と排他**) | `LCD=1 sh fpga/scripts/build20k.sh`(`build/fpga/tn20k_lcd`)で、HDMI 画面の代わりに ILI9341 の 320×240 液晶(秋月 AA317)に GPU の絵を出す(横置き、タッチなし)。HDMI の文字画面・TMDS はない(UART に追従する液晶用の文字画面 40×15 がある。GPU が止まっている間に出る。漢字は全角 20 字×15 行で、HDMI と同じ漢字の画像をフラッシュ 0x100000 から読む。漢字も実機で確認)。既定は HDMI。設計は `docs/YSD8009.md`、ピンは `fpga/constraints/tn20k_lcd.cst`(配置図で照合済み、2026-12-13 に実機で GPU の絵を確認。文字画面も実機で確認。向き 0x28・文字の色は問題なし)。 |

トップは `fpga/rtl/tn20k_top.v`(`TN20K_HDMI` が定義されていれば画面つき。`build20k.sh` の既定)、ピン制約は `fpga/constraints/tn20k.cst`、タイミング制約は `tn20k.sdc`、ビルドは `make fpga20-bit`(`fpga/scripts/build20k.sh`)で `build/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs` ができる。書込みは `make fpga20-load`(§4.1)。

## 2. SDRAM(sdram_if.v、sdram_ctl.v)
**画面つきの構成**(既定)は 9K の PSRAM の経路と同じ作り: CPU の `psram_if.v`(マスタ 0)、HDMI の復号器(マスタ 1)とグリフ(マスタ 2)、漢字ローダ(マスタ 3)を調停器 `ysd_psram_arb.v` が 1 つずつ通し、PSRAM のコントローラの代わりに **`sdram_ctl.v`**(PSRAM コントローラと同じインターフェース: rd / wr のパルス、22 ビットのバイトアドレス = 4 MB、busy、dout)が SDRAM に出す。漢字の画像は SPI フラッシュの 0x100000(9K と同じ。ビットストリームは約 0.9 MB なので重ならない)から SDRAM の 0x200000 へ、リセットの後に写す(`openFPGALoader -b tangnano20k --external-flash -f --verify -o 1048576 fpga/data/kanji.bin`。先にビットストリームを `-f` で書く)。フラッシュのピンは MCS_N 60、MCLK 59、MO 61、MI 62(9K と同じ番号。デバイスのデータで設定ピンと確認した)。画面なしの構成(`HDMI=0`)は、CPU の RAM ポートを `sdram_if.v` が直接受ける(1 アクセス 7 クロック。調停器の分だけ速い)。

### sdram_if.v(画面なしの構成)
- SoC の RAM ポート(`psram_if.v` と同じ:要求は応答まで保持するレベル、ワード読出し・ワード書込み・バイト書込み)を、CPU のクロックから 67.5 MHz のクロックへ渡す。
- アドレス(バイト、20 ビット = 704 KB: 00000-AFFFF): SDRAM の 1 ワード(32 ビット)に RAM の 2 ワードが入る。`a = addr[19:2]`: 列 `a[7:0]`、バンク `a[9:8]`、行 `a[17:10]`。半分は `addr[1]`、バイト書込みのバイトは `addr[0]`(書込みデータは `wdata[7:0]`)。マスクは DQM。
- (`sdram_ctl.v` も同じ作りで、アドレスが 22 ビットになり、バイト書込みのバイトを PSRAM コントローラの約束(奇数アドレスは `din[15:8]`)で選ぶ。busy は初期化の間も高い。)
- 初期化: 約 200 µs 待ち、PRECHARGE ALL、AUTO REFRESH 2 回、MODE REGISTER SET。完了まで SoC はリセットのまま(LED1)。
- リフレッシュ: 440 クロック(6.5 µs)ごと。
- 読出しデータは READ の 3 クロック後に取り込む(CAS 2 に入力経路の 1 クロック)。SDRAM のクロックピンの位相は PLL の PSDA(既定は 0 度。`SDRAM_PSDA=0100 make fpga20-bit` などで変えられる)。**実機で動かないときに最初に疑う箇所**。
- SDRAM のピンは、Gowin のツールが名前(`O_sdram_clk` `O_sdram_cke` `O_sdram_cs_n` `O_sdram_cas_n` `O_sdram_ras_n` `O_sdram_wen_n` `O_sdram_dqm` `O_sdram_addr` `O_sdram_ba` `IO_sdram_dq`)で内蔵 SDRAM に接続する(LOC は書かない)。この名前は Gowin のライブラリ(`libgowin.so`)の文字列で確かめた。**デバイスは `GW2AR-LV18QN88C8/I7`(P の付かない方)でないと、これらのポートが通常の I/O として数えられ、配置配線が I/O 数の超過で止まる**(`PC8` の方で確かめた)。

## 3. 確認したこと
- **Verilator**(`make -C fpga/sim soc_sd soc_sdf soc_sdh`): `sdram_if.v` を SDRAM のモデル(`fpga/sim/sdram_model.v`。初期化の順序、tRCD、tRC、tRFC、リフレッシュの間隔、アクティブなバンクへのコマンドを調べ、違反を `SDRAM ERROR` と表示する)につなぎ、SoC のクロックの 2 倍で動かした。
  - `p8007`(NPU の適合)、`p8007r`(乱数、ハッシュがシミュレータと同じ)が合格、プロトコル違反なし。
  - OS(SORA)が SD カードのイメージから起動してシェルまで動く(RAM 512 KB の検査、リフレッシュを含む。プロトコル違反なし)。
  - **画面つき**(`soc_sdh`: `soc_sdh.v` は漢字ローダに SPI フラッシュのモデル `spiflash_model.v` をつなぐ): 漢字画像がフラッシュのモデルからローダ、調停器、`sdram_ctl` を通って SDRAM のモデルに入り、`p8005k`(漢字の試験)の画面(文字コードと属性とカーソル)がシミュレータと同じ。プロトコル違反なし。`p8007r` のハッシュも、画面が SDRAM を読んでいる間も同じ。
- **合成・配置配線**(Gowin V1.9.11.03 Education、画面つき):
  | 資源 | 使用 |
  |---|---|
  | 論理(LUT+ALU) | 9321 / 20736(45%) |
  | レジスタ | 3283 / 15915(21%) |
  | BSRAM | 42 / 46(91%)。NPU のローカルメモリは DPB 16 個、画面の VRAM などは SDPB 12 個 |
  | DSP | 5 / 24(NPU の 8 個の乗算は MULTADDALU18X18 4 個) |
  | I/O | 25 / 66(SDRAM の 55 本は内蔵なので数えない)。PLL 2 / 2 |
  | Fmax | SDRAM 側 148.6 MHz(制約 67.5)、CPU 側 56.6 MHz(制約 33.75)、画素 93.4 MHz(制約 25.2)。違反なし |
  画面なし(第 1 段): 論理 6919(33%)、BSRAM 29 / 46、Fmax は SDRAM 側 131.5 MHz、CPU 側 62.3 MHz。
  9K の同じ構成の CPU 側 Fmax は 33.76 MHz(制約ぎりぎり)だった。20K のほうが速い。
  ビットストリームは約 907 KB で、フラッシュの 0x100000(1 MB)の漢字画像とは重ならない。

## 4. 実機での確認(手順書)
**実機では何も確かめていない。** 下の順に、前の段階が通ってから次に進む。各段階の結果(LED、UART の行、モニタ)を書き留める。

### 4.1 準備
- **書き込みツール**: この環境の openFPGALoader は v0.10.0 で、`-b tangnano20k` が無い(`GW2A(R)-18(C)` の ID は知っている)。次の順に試す(どれも**未確認**): ① `openFPGALoader -c ft2232 --detect`(BL616 は FT2232 に見えるはず)、② 新しい openFPGALoader(`-b tangnano20k`)、③ Gowin Programmer。SRAM への書き込み(電源を切ると消える。試験向き)は `openFPGALoader -c ft2232 FILE.fs`、外付けフラッシュへは `-f` を足す(GW2A には内蔵フラッシュがなく、ビットストリームは外付けの SPI フラッシュの先頭に入る)。`make fpga20-load` は `OFL20`(既定 `-c ft2232`。新しい版なら `make fpga20-load OFL20='-b tangnano20k'`)を使う。
- **シリアルポート**: ボードを USB につないで `ls /dev/ttyUSB* /dev/ttyACM*`(増えたものがボードの UART)。`fpga/hwtest/runimg.py` は `YSD_PORT=/dev/ttyXXX`、`uartboot.py` は `-p /dev/ttyXXX` で指定する。端末は 9600 8N1(`stty -F /dev/ttyXXX 9600 raw -echo`、`cat /dev/ttyXXX`)。
- **ピン番号の出典**(`fpga/constraints/tn20k*.cst`):

  | 信号 | ピン | 出典と確認 |
  |---|---|---|
  | 27 MHz クロック | 4 | Sipeed のサンプル(`led`、`uart`、`hdmi` の .cst)と nestang が一致。PLL 入力ピン(デバイスのデータ) ✔ |
  | UART TX(FPGA の出力)/ RX | 69 / 70 | Sipeed の `uart` サンプルと nestang が一致 ✔ |
  | HDMI のクロックとデータ 0〜2 | 33/34、35/36、37/38、39/40(P,N) | Sipeed の `hdmi` サンプルと nestang が一致。TRUE LVDS の対(デバイスのデータ) ✔ |
  | LED | 15〜20 | Sipeed の wiki と `blink_led` で LED0 = ピン 15。`hdmi` サンプルは 19〜15 を `O_led[0..4]`、20 を `running` と逆順に使う。**ボードの LED と番号の対応は回路図で確かめる**(§4.2 の LED 試験でも分かる) |
  | SD カード CLK / CMD / DAT0 / DAT3(CS) | 83 / 82 / 84 / 81 | nestang の .cst だけ(その中でコメントアウトされていた)。Sipeed のサンプルに SD は無い。**未確認**。回路図で確かめる |
  | SPI フラッシュ(漢字画像) MCS_N / MCLK / MO / MI | 60 / 59 / 61 / 62 | デバイスの設定ピン(デバイスのデータ)。ボードの配線は未確認(ビットストリームをフラッシュから読むので、つながっているはず) |
  | SDRAM | (パッケージ内) | LOC なし。ポート名は Gowin のツールの文字列で確認 ✔ |
  回路図は https://dl.sipeed.com/shareURL/TANG/Nano_20K/2_Schematic(Sipeed の wiki のリンク)。

### 4.2 段階 1: ボード試験(CPU なし)— LED、UART、SDRAM
`make fpga20-test`(約 4 分)で、SDRAM のクロックピンの位相が違う 4 つのビットストリームを作る(`build/fpga/tn20k_test_PPPP/impl/pnr/ysd9000_tn20k_test_PPPP.fs`。`PPPP` = 0000 / 0100 / 1000 / 1100 が 0 / 90 / 180 / 270 度)。まず `0000` から SRAM に書く。
1. **LED**: 6 つの LED が 0.3 秒ずつ順に 1 つだけ点く。**点いた順に、ボードの LED の位置を書き留める**(これが `led[0]`〜`led[5]` = ピン 15〜20 の順。`tn20k_top.v` の割り当て(0 生存、1 準備、2 SD、3 SD 動作、4 OS、5 停止)の見え方が変わるだけで、動作には影響しない)。
2. 次に、LED0 が 1 秒周期で点滅、LED1 が点灯(PLL ロック)、LED2 が点灯(**SDRAM の初期化が終わった**)、LED3 がチカチカ(試験中)。数秒後に LED4 が点灯すれば合格(1 周期の全アドレスを書いて読み戻して食い違いなし)。LED5 が点けば食い違いがある。
3. **UART**(9600 baud)に、1 秒ごとに次の行が出る:
   `SDRAM TEST cyc=0003 err=0000 first=000000 exp=0000 got=0000`
   `cyc` は完了した周期、`err` は読み出しの食い違いの数、`first` は最初の食い違いのバイトアドレス、`exp` と `got` はそのときの期待値と読んだ値(**`exp` と `got` の XOR が 1 になっているビットが、おかしいデータ線**)。UART の行が出れば、UART のピンと BL616 の経路は正しい。

| 結果 | 意味と次の手 |
|---|---|
| LED が全く点かない | ビットストリームが入っていない、LED のピン違い(回路図)、LED が点灯 = 低でない |
| LED1 が点かない | PLL がロックしない(27 MHz の入力ピン 4) |
| LED2 が点かない | SDRAM の初期化が終わらない: ありえないはず(コントローラの待ちだけ)。LED1 が点いていてこうなら報告 |
| LED5 が点く、`err` が増える | 位相が悪い、またはデータ線の問題。`exp`/`got` を書き留め、位相 `0100`、`1000`、`1100` を試す。**うまく動く位相の範囲の真ん中**を選ぶ |
| UART が出ない | UART のピン、ポート、速度。LED4 が点いていればボードの試験自体は動いている |
**実機での結果(2026-11-28、ボード試験、16 通りの位相)**:

| 位相(PSDA、角度) | 結果 |
|---|---|
| 0000〜0010(0°〜45°) | 失敗(読み出しが FFFF) |
| 0011、0100(67.5°、90°) | ぎりぎり(1 ビットだけ食い違い。例: `exp=A55B got=E55B`) |
| **0101〜1111(112.5°〜337.5°)** | **エラーなし(連続 11 通り)** |

動く範囲の中央 225°(`1010`)を既定にした。matenro システム(`/export/nas/archives/matenro/fpga/rtl/sdram_ctl.v`)も SDRAM クロックを 180° 反転にしていて、READ の 3 クロック後に取り込む(こちらは 4 クロック後。窓の中なので両方動く)。LED は 6 つが 0.3 秒ずつ順に点き、LED1 の 1 秒点滅、LED2・LED3 の点灯、LED4 の高速点滅を確認した。

全部の位相で LED5 が点くなら、`exp`/`got` と位相ごとの様子を知らせてほしい(DQM、アドレス、バンクの配線など、位相以外の原因を探す)。動いた位相を `SDRAM_PSDA=0100 make fpga20-bit` のようにして次の段階に使う。

### 4.3 段階 2〜4: マシン全体(画面なし)
`SDRAM_PSDA=<段階 1 で選んだ位相> HDMI=0 make fpga20-bit` → `build/fpga/tn20k_nh/impl/pnr/ysd9000_tn20k_nh.fs`(`make` のターゲットは位相の変数を渡さないので、`sh fpga/scripts/build20k.sh` を直接使ってもよい)。SRAM に書いて UART を見る。
1. **ブート ROM**: `YSD9000_poc boot ROM 1.2.0 (HDMI)`(液晶版は `(LCD)`、`HDMI=0` は `(no screen)`)、`MEMORY CHECK >>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>>> OK 704K`(RAM 704 KB の検査。CPU が SDRAM 全体を読み書きする)。LED1(SYSTEM READY)が点灯。`NG @xxxxx` は SDRAM のアドレスの食い違い。
2. **NPU の試験**(SD カードを抜く): `sh fpga/hwtest/npu.sh`(UART から試験の「カーネル」を起動する。`YSD_PORT`、`YSD_RESET` はこのスクリプトの先頭と `runimg.py` を見る。リセットの方法が分からなければ `YSD_RESET=` と空にして、スクリプトを先に起動してからボードの電源を入れ直す)。答えは `p8007: PASS` と `p8007r hash 23781 runs 468 errors 0`。SD カードに書いて起動することもできる(`npu.sh` の先頭の `dd`)。
3. **OS**: SD カード(SORA か MK09 のイメージ)を入れて電源を入れる。LED2 が点灯し、OS が起動してシェルが出る。

### 4.4 段階 5: HDMI 画面
`make fpga20-bit` → `build/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs`。漢字の画像は SPI フラッシュの 0x100000 に書く(9K と同じ。ビットストリームを先に `-f` で書いてから `openFPGALoader -c ft2232 --external-flash -f --verify -o 1048576 fpga/data/kanji.bin`。**未確認**: 20K でのフラッシュ書き込みの `-o` と `--external-flash`)。モニタを HDMI につなぐ。ブート ROM の表示、メモリ検査(`>` が緑)、OS の画面が出る。漢字が箱になるときは、画像のフラッシュへの書き込みを確かめる(STATUS の KANJI ビット)。
- **画面が出ない**: まず `TLVDS=1 make fpga20-bit`(`build/fpga/tn20k_tl`)を試す。Sipeed の 20K の HDMI サンプルは、TRUE LVDS の出力(`TLVDS_OBUF`、`IO_TYPE=LVDS25`)を使っていて、9K 用の擬似差動(`ELVDS_OBUF`)をそのまま持ってきたのが既定のこちら。それでも出なければ、モニタが 640 × 480 @ 60 Hz を受けるか、ケーブルを確かめる。

### 4.5 結果を知らせてほしいこと
LED の順、位相ごとの結果(`err`、`exp`、`got`)、UART の行、メモリ検査、NPU 試験の出力、画面の様子(どの方式で出たか)、書き込みツールのコマンド。**ピン番号の食い違いが見つかったら、`tn20k*.cst` を直す。**

## 5. 次の段階
- SDRAM の読み先読み(`psram_if` の `SEQ`。NPU の DMA の書込みが先読みの語を古くするので、DMA の書込みで捨てる配線が要る)、調停器の段数を減らす(9K と共有の `ysd_psram_arb.v`)。行を開いたままにするのは v0.6 で実装済み。
- NPU の DMA(SDRAM から重みを流す)。調停器に 5 番目のマスタを足す形になる。

## 変更履歴
| 版 | 日付 | 内容 |
|---|---|---|
| 0.1 | 2026-11-28 | 初版。SDRAM コントローラ、PLL、トップ、制約、ビルド、Verilator のモデルと試験、合成結果 |
| 0.2 | 2026-11-28 | 第 2 段: HDMI 画面(YSD8005、漢字つき)。`sdram_ctl.v`(調停器につなぐ SDRAM コントローラ)、SPI フラッシュのピン、HDMI のピン、`soc_sdh`(フラッシュのモデルと画面の試験)、合成結果(BSRAM 42/46、タイミング違反なし) |
| 0.3 | 2026-11-28 | 実機での確認の準備: 手順書(§4)、ボード試験(`tn20k_memtest.v`、`make fpga20-test`: LED、UART、SDRAM のメモリ試験、位相 4 通り)、NPU の実機試験(`fpga/hwtest/npu.sh`)、HDMI の TRUE LVDS 版(`TLVDS=1`)、ピンの出典(Sipeed のサンプルとの突き合わせ) |
| 0.4 | 2026-11-28 | **実機(Tang Nano 20K)での最初の確認**: ボード試験で LED のチェイス(6 つが順に点く)、PLL、UART、SDRAM の初期化と 4 MB の書込み・読出しを確認。SDRAM クロックの位相の範囲 112.5°〜337.5° がエラーなし。既定を 225°(`SDRAM_PSDA=1010`)に。matenro の SDRAM(180°、CL 2、READ の 3 クロック後に取り込み)と同じ結論 |
| 0.5 | 2026-11-28 | **実機でマシン全体を確認**: SDRAM(位相 225°、エラーなし)、ブート ROM + SD(SORA の起動)、NPU(`p8007: PASS`、`p8007r hash 23781 runs 468 errors 0`)、HDMI 画面と漢字(`jwp`、漢字の画像は SPI フラッシュ 0x100000)、SD なしの UART ブート待ち。注意: ① `openFPGALoader -r` は**フラッシュのビットストリームを読み込み直す**(古い別の構成が動く。SD を抜くと止まるように見えたのはこれだった)。リセットはビットストリームの再ロードで行う。② 1 回きりの UART の出力はロード中に失われる。ファイルへ読み、ロードの直後に読む(パイプの `head` は出力を失う)。③ SD への書込みには `sudo dd` が必要(`disk` グループ外) |
| 0.6 | 2026-11-28 | **SDRAM の行を開いたままにする**(`sdram_ctl.v` 0.2.0、`OPEN`。画面つきの構成): 同じ行へのアクセスは 7 → 5 クロック、別の行は PRECHARGE + ACTIVATE で 10 クロック、リフレッシュの前に全バンクを PRECHARGE。バンクは行ビットを折り畳んで決める(別のフレームのコードとデータが別のバンクに入る)。モデル(`sdram_model.v` 0.2.0)に tRAS / tWR / tRP の検査を追加。マイクロベンチマーク(RAM 上のコードの命令)は 5〜32% 速い。実機の `sieve`(SORA、5 回): 25,281,206 → 24,218,345 クロック(**−4.2%**。`SDRAM_OPEN=0` でビルドした版との比較)。`build20k.sh` に `SDRAM_OPEN=0` を追加 |
| 0.7 | 2026-11-28 | **リセットボタン**: S1(ピン 88、押すと H。matenro の実機確認と同じ)で CPU と SoC をリセット(SDRAM、コントローラ、漢字イメージは残る)。離したあと約 2 ms リセットを保つ。実機で、SORA が動いている間に S1 を押すと再起動した(`uptime` が 1987 → 1023 ティック)。S2(ピン 87)は未使用。`tn20k.cst` に `s1` を追加 |
| 0.8 | 2026-11-28 | **CPU クロックの既定を 4 MHz に変更**(仕様のクロック。これまで 33.75 MHz にしていたのはユーザーに相談しない誤りだった): SDRAM 72 MHz(27 × 8 / 3、VCO 576 MHz)、CPU = 72 MHz / 18(9K の通常版と同じ設定)。`build20k.sh` の `CPU_MHZ=4`(既定)/ `33`(33.75 MHz、`_f`)、`tn20k_4m.sdc`。トップのパラメータは `tn9k_top.v` と同じ(UART 416、周期 40000、SD 分周 4 / 0、`CPU_MERGE`)。実機: SORA が起動し、`sieve` は 5 回で 9,794,775 クロック(4 MHz で約 2.4 秒)。**72 MHz での SDRAM クロックの位相**(ボード試験): エラーなし 135°〜337.5°(`0110`〜`1111`)、112.5° は一部エラー、90° 以下は全滅。既定の 225°(`1010`)は範囲のほぼ中央で、そのまま。ボード試験(`build20k_test.sh`)も `CPU_MHZ` を持つ(既定 72 MHz) |
| 0.9 | 2026-11-29 | RAM を 512 KB から 704 KB に(`sdram_if.v`: アドレス 20 ビット、行 `a[17:10]`)。ブート ROM のメモリ検査は `OK 704K`(`>` が 33 個) |
| 0.10 | 2026-12-08 | SPI 液晶出力(YSD8009、`LCD=1`)を追加: `tn20k_top.v` 0.4.0(`TN20K_LCD`)、`build20k.sh` 0.4.0、`tn20k_lcd.cst`。HDMI とは排他(既定は HDMI)。詳細は `docs/YSD8009.md` |
| 0.11 | 2026-12-25 | 「現状の資源」の節を追加(HDMI ビルドと LCD ビルドを現在のソースで合成し直した) |
| 0.12 | 2026-12-27 | ブート ROM 1.2.0: タイトル行に表示の種類(`(HDMI)` `(LCD)` `(no screen)`)。`ysd_soc.v` 0.6.0 の FFF08 |
