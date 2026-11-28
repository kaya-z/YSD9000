# Tang Nano 20K への移植 v0.2

<!-- 状態: v0.2 第 2 段(HDMI 画面つき)まで。Gowin の合成・配置配線は通りタイミングも満たす(ビットストリームができる)。SDRAM の経路と画面は Verilator のモデルで確認。実機(ボード)では未確認 -->

YSD9000_poc を Sipeed Tang Nano 20K(GW2AR-LV18QN88C8/I7)に載せる。目的は YSD8007 NPU(`docs/YSD8007.md`)を実機で動かすこと。Tang Nano 9K では BSRAM が 26/26 で NPU の 16 個が入らない。20K は BSRAM が 46 個ある。

## 1. 構成
| 部分 | 内容 |
|---|---|
| クロック | 27 MHz → 67.5 MHz(SDRAM コントローラ)、33.75 MHz(CPU と SoC)。PLL の設定は 9K の高速版と同じ(`fpga/rtl/tn20k_pll.v`) |
| RAM 512 KB | パッケージ内の 32 ビット SDR SDRAM(64 Mbit)。`fpga/rtl/sdram_if.v`(CAS 2、バースト 1、アクセスごとに自動プリチャージ。1 アクセス 7 クロック) |
| ブート ROM・ブート RAM | ブロック RAM(9K と同じ。ROM は折りたたんだ 8 KB) |
| コンソール | BL616 の USB シリアル(9600 baud)。UART のピンは 69 / 70 |
| SD カード | SPI モード(YSD8003A)。ピンは 81〜84 |
| NPU | YSD8007(`ysd_soc.v` の `NPU = 1`、`HDMI = 0`)。ローカルメモリは 2 ポートのブロック RAM(DPB)16 個に推論された |
| LED | 9K と同じ割り当て(0 生存、1 SYSTEM READY(PLL ロックと SDRAM 初期化の後)、2 SD の状態、3 SD の動作、4 OS 起動、5 停止) |
| HDMI 画面(YSD8005) | 640 × 480 の文字画面、漢字つき(第 2 段)。画面の読出し(復号器、グリフ)と漢字ローダは SDRAM を CPU と共有する(§2)。HDMI を入れない構成(第 1 段)は `HDMI=0 make fpga20-bit`(`build/fpga/tn20k_nh`) |

トップは `fpga/rtl/tn20k_top.v`(`TN20K_HDMI` が定義されていれば画面つき。`build20k.sh` の既定)、ピン制約は `fpga/constraints/tn20k.cst`、タイミング制約は `tn20k.sdc`、ビルドは `make fpga20-bit`(`fpga/scripts/build20k.sh`)で `build/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs` ができる。書込みは `make fpga20-load`(`openFPGALoader -b tangnano20k`)。

## 2. SDRAM(sdram_if.v、sdram_ctl.v)
**画面つきの構成**(既定)は 9K の PSRAM の経路と同じ作り: CPU の `psram_if.v`(マスタ 0)、HDMI の復号器(マスタ 1)とグリフ(マスタ 2)、漢字ローダ(マスタ 3)を調停器 `ysd_psram_arb.v` が 1 つずつ通し、PSRAM のコントローラの代わりに **`sdram_ctl.v`**(PSRAM コントローラと同じインターフェース: rd / wr のパルス、22 ビットのバイトアドレス = 4 MB、busy、dout)が SDRAM に出す。漢字の画像は SPI フラッシュの 0x100000(9K と同じ。ビットストリームは約 0.9 MB なので重ならない)から SDRAM の 0x200000 へ、リセットの後に写す(`openFPGALoader -b tangnano20k --external-flash -f --verify -o 1048576 fpga/data/kanji.bin`。先にビットストリームを `-f` で書く)。フラッシュのピンは MCS_N 60、MCLK 59、MO 61、MI 62(9K と同じ番号。デバイスのデータで設定ピンと確認した)。画面なしの構成(`HDMI=0`)は、CPU の RAM ポートを `sdram_if.v` が直接受ける(1 アクセス 7 クロック。調停器の分だけ速い)。

### sdram_if.v(画面なしの構成)
- SoC の RAM ポート(`psram_if.v` と同じ:要求は応答まで保持するレベル、ワード読出し・ワード書込み・バイト書込み)を、CPU のクロックから 67.5 MHz のクロックへ渡す。
- アドレス(バイト、19 ビット = 512 KB): SDRAM の 1 ワード(32 ビット)に RAM の 2 ワードが入る。`a = addr[18:2]`: 列 `a[7:0]`、バンク `a[9:8]`、行 `a[16:10]`。半分は `addr[1]`、バイト書込みのバイトは `addr[0]`(書込みデータは `wdata[7:0]`)。マスクは DQM。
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

## 4. 実機で確かめること(未確認)
1. **ピン番号**: `tn20k.cst` の番号は nestang プロジェクトの同じ基板のファイル(`src/boards/nano20k.cst`)から採った。そのファイルでは SD のピンはコメントアウトされていた。基板の回路図とは**突き合わせていない**。27 MHz クロックのピン 4 は PLL の入力ピン(`LPLL1_T_in`)であることをデバイスのデータで確かめた。LED(15〜20)、UART(69 / 70)、SD(81〜84)は、回路図で確かめてから電源を入れる。
2. **SDRAM の位相と入出力のタイミング**: SDC に SDRAM の入出力遅延の制約はない(PLL の位相 0 度でコマンドは次の縁で取り込まれ、読出しは 67.5 MHz の 1 周期の余裕がある、という見積り)。動かなければ `SDRAM_PSDA` を変える。
3. **リセットボタン**: 無い(キー S1 / S2 の極性を確かめていない)。ソフトリセット(`reboot`)と電源の入れ直しだけ。
4. **HDMI のピン**(33/34 がクロック、35/36 が d0、37/38 が d1、39/40 が d2)も同じ board file から。デバイスのデータでは、どれも TRUE LVDS の対(P、N)であることだけ確かめた。**画素クロック・TMDS の信号は実機の画面で確かめる**(9K では ELVDS の出力と 126 MHz の PLL が同じ構成で動いた)。漢字の画像を書き込んでから画面を見る。
5. SD カードのスロットのピンが SPI モードの DAT0〜3 と CMD に正しく当たっているか。
6. NPU の実機での動作(`p8007` を実機で実行)。

## 5. 次の段階
- SDRAM の行を開いたままにする、読み先読み(性能)。今は 1 アクセス 7 クロック(調停器を通すと CPU から見て約 12 クロック)。9K の PSRAM の約 19 クロックよりは短い。
- NPU の DMA(SDRAM から重みを流す)。調停器に 5 番目のマスタを足す形になる。
- リセットボタン(キーの極性の確認)。

## 変更履歴
| 版 | 日付 | 内容 |
|---|---|---|
| 0.1 | 2026-11-28 | 初版。SDRAM コントローラ、PLL、トップ、制約、ビルド、Verilator のモデルと試験、合成結果 |
| 0.2 | 2026-11-28 | 第 2 段: HDMI 画面(YSD8005、漢字つき)。`sdram_ctl.v`(調停器につなぐ SDRAM コントローラ)、SPI フラッシュのピン、HDMI のピン、`soc_sdh`(フラッシュのモデルと画面の試験)、合成結果(BSRAM 42/46、タイミング違反なし) |
