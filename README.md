# YSD9000_poc

16bit データ / 20bit アドレス / 16bit 外部バス / 4 MHz の CPU **YSD9000_poc**、周辺 YSD8001(UART)・YSD8002(タイマ)・YSD8004(割込みコントローラ)、
ツールチェーン一式、マイクロカーネル OS (YMK) の一括実装です。全てこのリポジトリ内で完結します(外部依存は C コンパイラと make のみ)。

| ディレクトリ | 内容 |
|---|---|
| `docs/` | ISA.md(命令セット仕様・正本) / TOOLCHAIN.md / ABI.md / OS.md / PERIPHERALS.md / FPGA_MAPPING.md(シミュレータの FPGA 写像可能性の監査) / PROGRESS.md |
| `ref/` | 元の周辺仕様(YSD8001/8002 RTL, YSD8004 設計書) |
| `src/as` `src/ld` `src/sim` `src/cc` `src/forth` `src/tools` | アセンブラ、リンカ、シミュレータ、C コンパイラ、Forth コンパイラ、ar/objdump/mkromfs/mkdisk(全て C) |
| `mk09/` | MK09 マイクロカーネルの移植(カーネル、TTY/DISK/FS/PM サーバ、シェルとコマンド、ツール、テスト。`docs/MK09.md`) |
| `lib/` | libc 一式(string/stdio/stdlib/ctype/long 演算ランタイム)、crt0(ベアメタル/OS) |
| `forth/` | Forth ランタイム(DTC 内部インタプリタ、コアワード、常駐外部インタプリタ) |
| `os/` | YMK: HAL(asm)・カーネル(Forth)・サーバ/シェル(Forth)・C ユーザプログラム |
| `bench/dhrystone.c` | Dhrystone 2.1 |
| `tests/` | 回帰テスト(`make test`、51 項目) |

## クイックスタート

```sh
make            # 全ツール + ライブラリ
make test       # 回帰テスト一式 (51 pass)
make run-dos    # SD カードイメージから OS を読み込んで起動(DOS モード)
make run-os     # YMK を ROMFS モードで起動 (UART=標準入出力。シェルで: ps / progs / run hello / run sieve / run dhry)
bin/ysd-cc -O1 -I lib/include foo.c -o foo.s
```

ベアメタルの Dhrystone(`build/dhrystone.hex`)はシミュレータで `bin/ysd-sim -D 2000 build/dhrystone.hex`。
結果: 約 966 Dhrystones/s ≈ 0.55 DMIPS(4 MHz, -O1)、YMK ユーザモード上でも 約 766 D/s。これはシミュレータの見積りサイクルモデル上の値で、RTL 実測値ではありません(docs/ISA.md §9.0)。

## 仕様の解釈(注意)

- 「Forceコンパイラ」は **Forth コンパイラ**(`ysd-forth`)と解釈して実装しました。
- 当初 Python でプロトタイプ→最終 C の指示でしたが、設計が固まっていたため最初から C で実装しています。
- C コンパイラの未対応: float/double、long long、構造体の値渡し/返却、ビットフィールド。`-O2` は IR 上に拡張点のみ予約。

プロセス管理(起動・待機・終了・一覧)は pm サーバ(`docs/PM.md`)、メモリ管理(遅延ヒープ・割当上限・統計)は mm サーバ(`docs/MM.md`)。SD カードのアプリは、シェルで `ls /bin` → `run sdhello`。自分のアプリをカードに入れる手順は `docs/FS.md`(「手順: 自分のアプリを SD カードに入れて実行する」)。

詳細: [FPGA 版(Tang Nano 9K)](docs/FPGA.md) / [FUZIX の移植](docs/FUZIX.md) / [MK09 の移植](docs/MK09.md) / [YSD8003A(書込み付き SD コントローラ)](docs/YSD8003A.md) / [YSD8005(HDMI テキストディスプレイ)](docs/YSD8005.md) / [TOOLCHAIN](docs/TOOLCHAIN.md) / [ABI](docs/ABI.md) / [OS](docs/OS.md) / [PERIPHERALS](docs/PERIPHERALS.md) / [FPGA写像監査](docs/FPGA_MAPPING.md) / [ISA](docs/ISA.md)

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
| 0.1.0 | 2026-10-12 | FPGA 版(Tang Nano 9K): CPU の RTL、周辺、SoC、UART ブート。実機で YMK と FUZIX が起動(`docs/FPGA.md`) |
| 0.1.0 | 2026-10-16 | MK09(MC6809 のマイクロカーネル)の移植(`make mk09` / `run-mk09`、`docs/MK09.md`)。シミュレータは WAIT で標準出力を flush |
| 0.1.0 | 2026-10-17 | YSD8003A(YSD8003 に 1 ブロック書込みを追加)を設計し、シミュレータに実装(`ysd-sim -sd 8003a`、`docs/YSD8003A.md`) |
| 0.1.0 | 2026-10-17 | 周辺(YSD8001〜YSD8004)の仕様適合確認(シミュレータと RTL の両方、`tests/periph/`)、YSD8005(HDMI テキストディスプレイ)をシミュレータと RTL に追加、FPGA の資源(LUT 数)の表(`docs/FPGA.md`) |
| 0.1.0 | 2026-10-17 | 実機で FUZIX と MK09 が SD カードから起動し、カードへの書込みが残ることを確認(`make fpga-bit-sdw`、`fpga/scripts/sdtest.py`) |
