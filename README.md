# YSD9000_poc

16bit データ / 20bit アドレス / 16bit 外部バス / 4 MHz の CPU **YSD9000_poc**、周辺 YSD8001(UART)・YSD8002(タイマ)・YSD8003/8003A(SD カード)・YSD8004(割込みコントローラ)・YSD8005(HDMI テキストディスプレイ)・YSD8007(NPU)・YSD8008(GPU)・YSD8009(SPI 液晶)、
ツールチェーン一式、OS 3 種(マイクロカーネル SORA — Stack-Oriented Resource Arbiter、FUZIX の移植、MK09 の移植)、FPGA 版(Tang Nano 9K / 20K)の一括実装です。シミュレータと実機(FPGA ボード)で同じソフトが動きます。
シミュレータまでは全てこのリポジトリ内で完結します(外部依存は C コンパイラと make のみ)。FUZIX のソースは `make fuzix-src` で取得し、FPGA の合成には Gowin IDE が要ります。

| ディレクトリ | 内容 |
|---|---|
| `docs/` | 文書。版と一覧は [文書管理台帳](文書管理台帳.md)。命令セット仕様の正本は [ISA.md](docs/ISA.md) |
| `ref/` | 元の周辺仕様(YSD8001/8002 RTL, YSD8004 設計書) |
| `src/as` `src/ld` `src/sim` `src/cc` `src/forth` `src/tools` | アセンブラ、リンカ、シミュレータ、C コンパイラ、Forth コンパイラ、ar/objdump/mkromfs/mkdisk(全て C) |
| `lib/` | libc 一式(string/stdio/stdlib/ctype/long 演算ランタイム)、crt0(ベアメタル/OS) |
| `forth/` | Forth ランタイム(DTC 内部インタプリタ、コアワード、常駐外部インタプリタ) |
| `os/` | SORA: HAL(asm)・カーネル(Forth)・サーバ/シェル(Forth と C)・ユーザプログラム(C、Pascal)、SD ブートローダ(`os/hal/sdboot.s`) |
| `fuzix/` | FUZIX の移植(カーネルの CPU/プラットフォーム部、libc、アプリ、ルートファイルシステム。`docs/FUZIX.md`) |
| `mk09/` | MK09 マイクロカーネルの移植(カーネル、TTY/DISK/FS/PM サーバ、シェルとコマンド、ツール、テスト。`docs/MK09.md`) |
| `fpga/` | FPGA 版(Tang Nano 9K / 20K): CPU と SoC の RTL(`rtl/`)、ピンとタイミングの制約、ビルドと書き込みのスクリプト、Verilator のモデル(`sim/`)、シミュレータ用の時間定義(`timing/`)、実機の試験(`hwtest/`) |
| `bench/dhrystone.c` | Dhrystone 2.1 |
| `tests/` | 回帰テスト(`make test`)。周辺の適合確認(`tests/periph/`)、シミュレータと RTL の比較、3 つの OS |

## クイックスタート

```sh
make            # 全ツール + ライブラリ
make test       # 回帰テスト一式(並列版は bash tests/run_par.sh、約 7 分。406 件。FPGA_LONG=1 で Verilator の長い試験も)
make run-dos    # SD カードイメージから SORA を読み込んで起動(DOS モード。UART=標準入出力)
make run-os     # SORA を ROMFS モードで起動 (シェルで: ps / progs / run hello / run sieve / run dhry)
make fuzix-src && make run-fuzix   # FUZIX(ソースを取得して、イメージを作って起動)
make run-mk09   # MK09
bin/ysd-cc -O2 -I lib/include foo.c -o foo.s     # -O0 / -O1 / -O2 (docs/TOOLCHAIN.md). The system (libraries, SORA, FUZIX, MK09) is built with -O2; OPT=-O1 make ... for -O1
```

## 性能(Dhrystone 2.1、4 MHz、`-O2`)

ベアメタル版は `bin/ysd-sim -D 2000 build/dhrystone.hex`。`-mem fpga/timing/tn20k.tim`(または `tn9k.tim`)を付けると実装のメモリサイクルで動きます([MEMTIMING.md](docs/MEMTIMING.md))。

| 実行のしかた | Dhrystones/s | 出どころ |
|---|--:|---|
| ベアメタル、`-mem` なし(ISA の見積り。実装より速い) | 1,611 | シミュレータ |
| ベアメタル、Tang Nano 20K | 1,023 | シミュレータ(`tn20k.tim`) |
| ベアメタル、Tang Nano 9K | 876 | シミュレータ(`tn9k.tim`) |
| SORA の上、Tang Nano 20K | 681〜682 | 実機(シミュレータは 686) |
| MK09 の上、Tang Nano 20K | 684 | 実機(シミュレータは 689) |

## 実機(Tang Nano 20K)

SDRAM(RAM 704 KB)に、HDMI テキスト画面、SD カード、GPU(YSD8008)、NPU(YSD8007)を載せた版です([FPGA20K.md](docs/FPGA20K.md))。HDMI の代わりに SPI 液晶(ILI9341)を使う版もあります([YSD8009.md](docs/YSD8009.md))。CPU は 4 MHz、UART は 9600 baud です。

```sh
make fpga20-bit          # HDMI 版のビットストリーム(Gowin IDE)。build/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs
openFPGALoader -c ft2232 build/fpga/tn20k/impl/pnr/ysd9000_tn20k.fs      # SRAM に書く(-f でフラッシュ)
LCD=1 sh fpga/scripts/build20k.sh      # 液晶版(HDMI と排他)
```

SD カードは `build/disk.img`(SORA)か `mk09/build/mk09.img`(MK09)を `dd` で書きます。2026-12-27 に HDMI 版で SORA の起動と画面表示を確認しました。

## 実機(Tang Nano 9K)

CPU を FPGA(GW1NR-9)に載せ、PSRAM(RAM 704 KB)、USB シリアル、SD カード、HDMI をつないだ版です(`docs/FPGA.md`)。
**CPU は仕様の 4 MHz**(PLL で 72 MHz を作り 1/18)、**UART は 9600 baud**(仕様の値)です。33.75 MHz で動く版(約 8 倍速)も選べます。

```sh
make fpga-bit            # ビットストリーム(Gowin IDE が要る。約 5 分)。通常の運用向け: SD カードに書ける YSD8003A
make fpga-bit-ro         # 読出し専用の YSD8003(カードを書き換えない。ほかの OS のカードが入っていても安全)
make fpga-bit-fast       # CPU 33.75 MHz の版
openFPGALoader -b tangnano9k -f build/fpga/tn9k/impl/pnr/ysd9000_tn9k.fs   # ボードのフラッシュに書く(一度書けば、以後は電源投入だけ)
make fpga-sim            # Verilator のモデル(CPU 単体と SoC 全体)
```

電源を入れると、ブート ROM が SD カードの先頭ブロックから OS を読み込んで起動します(OS が無いカードなら、5 秒間 UART で画像を待つ: `fpga/scripts/uartboot.py`)。
カードのイメージは、スクラッチ用のカードに `dd` で書きます。

| OS | イメージ | 実機で確認したこと |
|---|---|---|
| SORA | `build/disk.img` | 起動、シェルと Forth、プログラムの実行、SD 上のアプリ、貼り付け |
| FUZIX | `build/fuzix/fuzix.img`(`/dev/hd1` = SD カード、`/mnt`) | 起動、V7 シェル、ファイルの書込み、`shutdown`(次の起動で `fsck` が要らない)、貼り付け |
| MK09 | `mk09/build/mk09.img`(FAT16) | 起動、ファイルの作成とコピー、リセット後の読み戻し、`shutdown`、貼り付け(16 行) |

ボードの LED は、0 動作中(点滅)、1 SYSTEM READY(PSRAM の初期化まで済んだ)、2 SD カードの準備完了、3 SD が忙しい、4 OS が起動した、5 止まった、です。
HDMI には、UART に出る文字が 80 × 25 の文字画面として出ます。漢字(JIS X 0208 の第 1 水準まで。UTF-8、EUC-JP、Shift_JIS)も出ます(漢字画像 `fpga/data/kanji.bin` をフラッシュに書く: `docs/FPGA.md`)。

## 仕様の解釈(注意)

- 「Forceコンパイラ」は **Forth コンパイラ**(`ysd-forth`)と解釈して実装しました。
- 当初 Python でプロトタイプ→最終 C の指示でしたが、設計が固まっていたため最初から C で実装しています。
- C コンパイラの未対応: float/double、long long、構造体の値渡し/返却、ビットフィールド。

SORA の SD カードの `/bin` には、アセンブラ `as`([ASM.md](docs/ASM.md))、Pascal コンパイラ `pc`([PASC.md](docs/PASC.md))、日本語ワープロ `jwp`、BASIC、GPU のデモ `cube`、NPU を使う `digits` `lm` `ask` などが入っています。

プロセス管理(起動・待機・終了・一覧)は pm サーバ(`docs/PM.md`)、メモリ管理(遅延ヒープ・割当上限・統計)は mm サーバ(`docs/MM.md`)。SD カードのアプリは、シェルで `ls /bin` → `run sdhello`。自分のアプリをカードに入れる手順は `docs/FS.md`(「手順: 自分のアプリを SD カードに入れて実行する」)。

詳細: [FPGA 9K](docs/FPGA.md) / [FPGA 20K](docs/FPGA20K.md) / [TOOLCHAIN](docs/TOOLCHAIN.md)([使い方マニュアル](docs/TOOLCHAIN_MANUAL_v1.1.md)) / [ABI](docs/ABI.md) / [ISA](docs/ISA.md) / [OS](docs/OS.md) / [FUZIX](docs/FUZIX.md) / [MK09](docs/MK09.md) / [Pascal](docs/PASCAL.md) / [PERIPHERALS](docs/PERIPHERALS.md) / [YSD8003A](docs/YSD8003A.md) / [YSD8005](docs/YSD8005.md) / [YSD8007 NPU](docs/YSD8007.md) / [YSD8008 GPU](docs/YSD8008.md) / [YSD8009 液晶](docs/YSD8009.md) / [共通ベンチマーク](docs/OSBENCH.md) / [時間のモデル](docs/MEMTIMING.md)

## ライセンス

このリポジトリは**単一のライセンスではありません**。自作の部分は MIT([LICENSE](LICENSE))ですが、次の部分は違います。詳しくは [LICENSES.md](LICENSES.md) を見てください。

- `fuzix/kernel/`(FUZIX の移植)は GPL v2、`fuzix/lib/include/` の一部は LGPL 2.1
- PSRAM コントローラは Apache 2.0、東雲フォントはパブリックドメイン、HDMI 表示の RTL は sim09(MIT)
- Dhrystone は原作者の著作物で、**MIT の対象外**

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
| 0.1.0 | 2026-10-03 | sim_impl_policy 監査対応(FPGA_MAPPING.md): DMIPS が見積り値である旨を追記 |
| 0.1.0 | 2026-10-03 | SD カード対応(YSD8003): SD ブート(make run-dos)を追加 |
| 0.1.0 | 2026-10-03 | SD カード上のアプリ起動(YFS): SD カード上のアプリの起動 |
| 0.1.0 | 2026-10-04 | プロセスサーバ |
| 0.1.0 | 2026-10-04 | メモリサーバ |
| 0.1.0 | 2026-10-09 | FUZIX の移植(`make fuzix-src` / `fuzix-image` / `run-fuzix`、`docs/FUZIX.md`) |
| 0.1.0 | 2026-10-12 | FPGA 版(Tang Nano 9K): CPU の RTL、周辺、SoC、UART ブート。実機で SORA と FUZIX が起動(`docs/FPGA.md`) |
| 0.1.0 | 2026-10-16 | MK09(MC6809 のマイクロカーネル)の移植(`make mk09` / `run-mk09`、`docs/MK09.md`)。シミュレータは WAIT で標準出力を flush |
| 0.1.0 | 2026-10-17 | YSD8003A(YSD8003 に 1 ブロック書込みを追加)を設計し、シミュレータに実装(`ysd-sim -sd 8003a`、`docs/YSD8003A.md`) |
| 0.1.0 | 2026-10-17 | 周辺(YSD8001〜YSD8004)の仕様適合確認(シミュレータと RTL の両方、`tests/periph/`)、YSD8005(HDMI テキストディスプレイ)をシミュレータと RTL に追加、FPGA の資源(LUT 数)の表(`docs/FPGA.md`) |
| 0.1.0 | 2026-10-17 | 実機で FUZIX と MK09 が SD カードから起動し、カードへの書込みが残ることを確認(`make fpga-bit-sdw`、`fpga/scripts/sdtest.py`) |
| 0.1.0 | 2026-10-17 | 通常のビットストリームを書込み有効(YSD8003A)に。フラッシュに書いて、電源投入で SD カードから起動する運用(`docs/FPGA.md`) |
| 0.1.0 | 2026-10-18 | FPGA の CPU クロックを仕様の 4 MHz に(33.75 MHz 版は `make fpga-bit-fast`)、UART を 9600 baud に。LED1 を SYSTEM READY に。SORA の改行を CR LF に |
| 0.1.0 | 2026-10-18 | FUZIX: 起動時の u_data クリア(実機の RAM のゴミで落ちていた)、`ps` の修正、`shutdown` / `halt`。MK09: 受信をカーネルの割り込みで取る形に(貼り付けが欠けない)。SORA、FUZIX、MK09 の 3 つとも 4 MHz・9600 baud の実機で確認 |
| 0.1.0 | 2026-10-18 | ysd-cc に `-O2`(定数乗算、CSE、`[Rb+sym]`、ループ不変式の移動、メモリオペランド、`[Rb]+`、インライン展開)。Dhrystone +32%。全 OS(SORA、FUZIX、MK09)を `-O2` でビルドして全テストが通る(`docs/TOOLCHAIN.md`) |
| 0.2.0 | 2026-10-18 | ソフトリセット: 周辺 YSD8F00 に RESET(FFF06、`docs/ISA.md` 0.2.0)。`reboot` が SORA、FUZIX、MK09 でシステムをリセットして再起動する(シミュレータと RTL)。`docs/` の改版番号を更新 |
| 0.3.0 | 2026-10-18 | SORA のファイルシステムが書込み可に(YFS 版数 2、ビットマップ)。シェルに `cd` `pwd` `mkdir` `rmdir` `rm` `mv` `cp` `write` `append` `df`。ブート ROM が起動時に版数(1.0.0)を表示(`docs/FS.md`、`docs/OS.md`) |
| 0.4.0 | 2026-10-19 | HDMI(YSD8005)が漢字を出す(UTF-8 / EUC-JP / Shift_JIS、JIS X 0208 の第 1 水準まで)。sim09 の FPGA 実装を取り込み、PSRAM の調停器、フラッシュからの漢字画像の読み込みを追加(`docs/YSD8005.md` §8、`docs/FPGA.md`) |
| 0.4.1 | 2026-10-19 | ブート ROM 1.1.0: FPGA 版が起動時に RAM(512 KB)を検査して `MEMORY CHECK >>>> OK 512K` を出す(sim09 の FPGA 版に合わせた。`docs/FPGA.md`) |
| 0.4.2 | 2026-10-20 | `strcpy` / `strcmp` を手書きアセンブラのライブラリに(`lib/strasm.s`、2 バイト境界ならワード単位)、コンパイラが文字列リテラルを偶数番地に置く。Dhrystone 1277 → 1496 D/s(+17%)。性能の検討を `docs/PERFORMANCE.md` に |
| 0.4.3 | 2026-10-20 | `ysd-sim -mem`: メモリサイクルのパラメータのファイルを渡すと、実装のメモリサイクルのレベルでシミュレートする(Tang Nano 9K のパラメータ `fpga/timing/tn9k.tim` は RTL で測定)。実装の CPU は ISA の見積りの約 2.4 倍遅い(Dhrystone 約 625 D/s)ことが分かった(`docs/MEMTIMING.md`)
| 0.4.4 | 2026-10-20 | `memcpy` `memset` `strlen` `strcat` を手書きアセンブラに(`lib/strasm.s`。256 バイトのコピーが約 3.7 倍、`memset` が約 5.3 倍。`docs/PERFORMANCE.md`) |
| 0.4.5 | 2026-10-21 | キャッシュの検討(`docs/CACHE.md`): 残りの資源で作れるが効果は +10% ほどで、先に先読み・パイプライン化を検討する方がよい |
| 0.4.6 | 2026-10-21 | パイプライン化(先読み)の検討(`docs/PIPELINE.md`): 資源は足りる。状態の併合 + バスの握手 + 先読みで約 1.7 倍の見込み |
| 0.4.7 | 2026-10-21 | CPU のバスの握手を速くした(`ysd_soc.v` 0.2.0): Dhrystone 483 → 625 D/s(×1.30、RTL の測定)。ISA の変更なし(`docs/PIPELINE.md` の C) |
| 0.4.8 | 2026-10-21 | CPU の FSM の状態を併合した(`ysd9000_cpu.v` 0.2.0): Dhrystone 625 → 821 D/s(×1.31、RTL の測定)。ISA の変更なし(`docs/PIPELINE.md` の B) |
| 0.4.9 | 2026-10-22 | CPU に 1 ワードの先読みを入れた(`ysd9000_cpu.v` 0.3.0): Dhrystone 821 → 955 D/s(×1.16、RTL の測定)。ISA の変更なし(`docs/PIPELINE.md` の A) |
| 0.4.10 | 2026-10-23 | PSRAM の読み先(`psram_if.v` 0.2.0: RAM の応答を 1 段早く、次の 1 ワードを先に読む)。RAM から動くプログラム(MK09 など)が速くなる。ISA の変更なし |
| 0.4.11 | 2026-10-23 | MK09 のライブラリの文字列関数を手書きアセンブラに。`shutdown` で `MK09: system halted` を表示。RAM の書込みの先渡し(`ysd_soc.v` 0.3.0) |
| 0.4.12 | 2026-10-23 | MK09 1.1(sim09 から): `prog &` / `kill` / `mem`、PM の中のメモリ管理サーバ(`servers/mm.c`)。日本語ワープロ `jwp`(SKK 変換つき、`docs/JWP.md`)を MK09 に移した |
| 0.4.13 | 2026-10-23 | MK09 に BASIC(ソフト浮動小数点 `sfp` つき)を移した。`basic /bas/mandel.bas` でアスキーのマンデルブロ集合を描く |
| 0.4.14 | 2026-10-23 | BASIC を約 2 倍速くした(浮動小数点の足し算・掛け算を YSD9000 のアセンブラに、数値リテラルのキャッシュ、変数の近道)。マンデルブロ 1 回はボードの見積りで約 6 分 |
| 0.4.15 | 2026-10-24 | ISA に `TSTZ rd`(上位・下位どちらかのバイトが 0 なら Z=1、`docs/ISA.md` 0.3.0)を追加し、`strcpy` `strcmp` `strlen` を軽くした: Dhrystone 955 → 1,004 D/s(RTL)。ハードウェアの文字列命令の検討は `docs/PERFORMANCE.md` §9 |
| 0.4.16 | 2026-10-24 | RTL シミュレーションを速くした: `ysd_soc.v` のパラメータ `HDMI`(0: 画面を作らない)と Verilator のモデル `soc_nh` `soc_baud_nh`(約 2.2 倍速い)。画面を調べない試験で使う |
| 0.4.17 | 2026-10-24 | BASIC をさらに約 13% 速くした(式の段の分割で `PUSHM`/`POPM` を避ける、変数の近道ほか)。マンデルブロ 1 回は実機で約 3 分 50 秒(見積りは 5.4 分) |
| 0.4.18 | 2026-10-24 | MK09: メモリ管理を PM から完全に分離し、独立したサーバのタスク `MM`(`servers/mm.c`)にした(`docs/MK09.md` 0.13.0) |
| 0.4.19 | 2026-10-24 | MK09 1.3: `stk` を直した(カーネルがスタックの未使用量を数える)、起動メッセージに MM を表示 |
| 0.4.20 | 2026-10-24 | MK09 の BASIC を内部形式(トークンと式のコンパイル)に書き直した。マンデルブロ 1 回: ISA の見積り 388M → 246M クロック(docs/MK09.md 0.15.0) |
| 0.4.21 | 2026-10-25 | SORA の IPC とスケジューラをアセンブラ化(docs/OS.md 0.5.0)。`CALL` 往復 約 20800 → 約 4500 クロック、`YIELD` 約 6500 → 約 1900 クロック。測定用 `ipcbench`。実機で SORA が起動直後に panic した原因はブート RAM(ブロック RAM)が 2 ポートに合成されて 1 ビット化けていたこと: `ysd_soc.v` 0.3.3 で修正(docs/FPGA.md 0.2.9)。実機で SORA の IPC ストレス試験が通ることを確認 |
| 0.4.22 | 2026-10-25 | SORA に日本語ワープロ `jwp` を移植(SD カードの `/bin/jwp`、SKK 辞書 `/skk/skk.dic`。docs/JWP.md の SORA 版)。libos を分割 |
| 0.4.23 | 2026-10-26 | SORA に MK09 の BASIC を移植(SD の `/bin/basic`、`^C` で中断。プログラムの読み込みを PM に移して 33 KB の実行ファイルを起動できるように。プログラム領域は 1800 バイトに制限: docs/OS.md 0.7.0)。コンソールのサーバに `CON_POLL` |
| 0.4.24 | 2026-10-26 | SORA のタイマ割り込みの高速経路(tick を入口で数えて reti)。BASIC のマンデルブロ 実機 112 → 105 秒(docs/OS.md 0.8.0) |
| 0.5.0 | 2026-10-26 | YMK を SORA(Stack-Oriented Resource Arbiter)と改名。カーネル本体は `sora` |
| 0.5.1 | 2026-10-26 | SORA: 起動の表示を 80 桁以内に(HDMI で折り返してロゴが崩れた)、`shutdown` で `SORA: system halted` を表示(docs/OS.md 0.9.1) |
| 0.5.2 | 2026-10-26 | MK09: タイマ割り込みの高速経路(マンデルブロ 模型 224.5 → 167.2 秒)、`f_div` と `f_from_long` のアセンブラ化、`lshl` の不具合の修正(docs/MK09.md 0.16.0) |
| 0.5.3 | 2026-10-26 | MK09 の版を 1.4 に、BASIC の版を 1.1 に(docs/MK09.md 0.17.0) |
| 0.5.4 | 2026-10-26 | SORA の版を 0.2.0 に(SORA だけの版。docs/OS.md 0.10.0) |
| 0.5.5 | 2026-10-26 | MK09 の版を 1.5 に: MK09 の上で `as` `ld` `ar`(アセンブラ、リンカ、アーカイバ。`ld -f mx`)を動かせる開発環境の第 1 段階(docs/MK09.md 0.18.0) |
| 0.5.6 | 2026-10-26 | MK09 の版を 1.6 に: MK09 の上で C のプログラムをコンパイルできる(`cc` = `cpp` + `cc1` + `cg` + `as` + `ld`。docs/MK09.md 0.19.0) |
| 0.5.7 | 2026-10-26 | MK09 の版を 1.7 に: C コンパイラのコード生成を改善(レジスタ変数など。docs/MK09.md 0.20.0) |
| 0.5.8 | 2026-10-26 | MK09 の版を 1.8 に: C コンパイラの小さい関数のインライン化(`inl`。docs/MK09.md 0.21.0) |
| 0.5.9 | 2026-10-26 | MK09 の版を 1.9 に: MK09 の上で Pascal のプログラムをコンパイルできる(`cc` が `.pas` を受け取る。docs/MK09.md 0.22.0) |
| 0.5.10 | 2026-10-26 | MK09 の版を 1.10 に: シェルでパイプ `a | b` が使える(docs/MK09.md 0.23.0) |
| 0.5.11 | 2026-10-26 | MK09 の版を 1.11 に: `ls | more` が使える(docs/MK09.md 0.24.0) |
| 0.5.12 | 2026-10-27 | MK09 の版を 1.12 に: コンパイルが速くなった(hip.pas で 77 秒 → 51 秒。docs/MK09.md 0.25.0) |
| 0.5.13 | 2026-10-27 | MK09 の版を 1.13 に: コンパイルがさらに速くなった(hip.pas 41 秒。docs/MK09.md 0.26.0) |
| 0.5.14 | 2026-10-27 | MK09 の版を 1.14 に: 本家 MC6809 版の高速化(pick、送信者ヒント、メッセージコピー)を取り込んだ。メッセージの往復 3900 → 3240 μs(docs/MK09.md 0.27.0) |
| 0.5.15 | 2026-10-27 | MK09 の版を 1.15、BASIC を 1.2 に: FOR / NEXT / IF の最適化(FOR / NEXT の 1 周が約 1600 → 約 1000 クロック。docs/MK09.md 0.28.0) |
| 0.5.16 | 2026-10-27 | MEMTIMING 0.8.0: MK09 の `ipcbench` を実機と `ysd-sim`(`-mem` あり・なし)で比較。ysd-cc のレジスタ割り当てを修正(スピルはコスト最小の区間から。インタプリタの pc / sp をレジスタに保つ)、`STACK_cg` 3600(実機で cg のスタックがあふれた) |
| 0.5.17 | 2026-11-06 | 文字列処理命令の検討(`docs/STRINSN.md` 0.3.0、`fpga/study/strinsn`): LDZ と SCPY / SCMP / SLEN を RTL とシミュレータの複製で試作して測定した。現状のプロセッサには反映しない |
| 0.5.18 | 2026-11-08 | FUZIX 0.5.0: `getty` と `login` を移植し、`init` が `/dev/tty1` で `getty` を動かして終了後に再起動する(実機で `login:` を確認。`docs/FUZIX.md`) |
| 0.5.19 | 2026-11-09 | FUZIX 0.5.1: `/etc/issue` を本家のバナーに、`getty` が名前の制御文字を除く(`docs/FUZIX.md`) |
| 0.5.20 | 2026-11-19 | MK09 の版を 1.16(本家 MC6809 版から BASIC 1.3 の `^C`、シェルの `^C`、`more`、`time`、`jwp` の辞書登録。版をシステムとカーネルに分けた)、1.17(`date -s` で時計を合わせる、カーネル 1.6: 32 ビットの稼働時間)に(docs/MK09.md 0.29.0 / 0.30.0、`docs/MK09_UPSTREAM.md`) |
| 0.5.21 | 2026-11-25 | MK09 の版を 1.18 に: ファイルシステムが 2 GB まで(本家 MC6809 版 1.33 の取り込み。FAT16 の限り、ボリュームもファイルも 32 MB の制限がなくなった。`make -C mk09 fstest`。docs/MK09.md 0.31.0) |
| 0.5.22 | 2026-11-25 | MK09 の版を 1.19(カーネル 1.7)に: 非同期ディスク(DISK サーバが完了割り込みまで眠る。ハードウェアの仕様変更なし。本家 1.32 に対応。docs/MK09.md 0.32.0) |
| 0.5.23 | 2026-11-26 | YSD8003A 0.6(YSD8800 側の設計レビューの指摘 2 件: 初期化の最後に CMD58 で OCR の CCS を確認し SDSC カードは INIT エラー、EXEC の受付時に WRITE_SETUP を取り込む。YSD8003 は変更なし)。RTL `ysd8003.v` 0.2.2、`ysd-sim -sdsc`、試験 `t_sd8003a_p` `t_sd8003a_sc`(シミュレータと RTL) |
| 0.5.24 | 2026-11-28 | YSD8003A 0.7(YSD8006 の実機確認に基づく: カードの大きさを CSD(CMD9)から取り `SD_DISK` をレジスタにする、書込みの範囲検査を RTL でも行う、`SD_DISK` の読出しは初期化の終わりまで待つ。YSD8003 は変更なし)。RTL `ysd8003.v` 0.2.4、試験 `t_sd8003a_c`(シミュレータと RTL、`tb_soc -csd`) |
| 0.5.25 | 2026-11-28 | SORA のユーザ空間: YXE ヘッダのスタックの大きさをローダが読み(1 ページなら上限が D000 → E000)、SORA の BASIC のプログラム領域を 1800 → 7000 バイト、配列を 400 → 1000 個にした(`docs/OS.md` 0.11.0) |
| 0.5.26 | 2026-11-28 | 回帰試験の並列版 `tests/run_par.sh`(`bash tests/run_par.sh`): `run_tests.sh` を節に切り、MK09 の 4 つの試験プログラムと FPGA(Verilator)の断片を同時に実行する。`run_tests.sh` は変えない。約 21 分 → 約 7 分(358 件合格。下限は `jwp_test.py`) |
| 0.5.27 | 2026-11-29 | **RAM を 512 KB から 704 KB に拡張**(物理 00000-AFFFF。プログラム ROM の窓は 448 KB から 256 KB の B0000-EFFFF に。ISA の命令とページエントリは変えない。シミュレータ、SORA(176 フレーム、ROMFS は 0xB0000)、ブート ROM のメモリ検査(`OK 704K`)、RTL(`psram_if` `sdram_if` `ysd_soc` と NPU の DMA、GPU の面のアドレスを 20 ビットに)、`docs/ISA.md` 0.3.1 ほか) |
| 0.5.28 | 2026-11-29 | MK09 の版を 1.20 に: RAM 704 KB に合わせ、プログラム用のフレームを 32 → 80 に(`mk09/memmap.mk`。`docs/MK09.md` 0.33.0) |
| 0.5.29 | 2026-11-29 | 本家 MK09 2.x の移植の見積りを文書に(`docs/MK09_V2_PORT.md` 0.1.0: 差分の大きさ、機能ごとの作業と規模、先に決めること。移植は未決定。`docs/MK09_UPSTREAM.md` 0.5.0) |
| 0.5.30 | 2026-12-02 | YSD8003A に**ワードポート `SD_DATAW`**(FCB6 / FCB7。16 ビットの 1 回のアクセスでセクタバッファの 2 バイト、`SD_ID` bit2)。ブートローダと SORA の `sdrv` が使う。シミュレータで 1 セクタ 31,188 → 19,166 クロック、起動 17.3 M → 13.1 M クロック(`docs/YSD8003A.md` 0.8、`ysd8003.v` 0.3.0)。Tang Nano 9K は論理 93% なのでワードポートなし(`WORD_PORT = 0`)、20K はあり。シミュレータの `-nowp` は 9K 相当 |
| 0.5.31 | 2026-12-26 | SORA で Pascal のプログラムを動かす: PC でコンパイルして SD カードの `/bin` に入れる(`os/user/*.pas`。`docs/PASCAL.md` 0.2.0) |
| 0.6.0 | 2026-12-27 | 全体を現状に合わせて見直し: Tang Nano 20K、NPU、GPU、液晶、`as` / `pc`、性能の表を今の値に。古い `-O1` の値と「`-O2` は予約のみ」を削除 |
| 0.6.1 | 2026-12-30 | 「ライセンス」の節と `LICENSES.md` を追加 |
