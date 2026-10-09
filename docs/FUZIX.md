# FUZIX の移植(YSD9000_poc)

FUZIX(<https://github.com/EtchedPixels/FUZIX>、GPL v2)をこの CPU とシミュレータで動かす。**YMK とは別の OS** として、SD カードの起動ブロックで切り替える(`ysd-mkdisk` で作るカードに FUZIX カーネルを入れれば FUZIX、YMK のカーネルなら YMK が起動する)。FUZIX のソースはこのリポジトリに含めない。`make fuzix-src` が固定版(`FUZIX_REV`)を `build/fuzix-src` に取得する(ネットワークが必要)。

## 使い方
```
make fuzix-src       # 本家のソースを取得(1 回)
make fuzix-image     # build/fuzix/fuzix.img (SD カードイメージ) を作る
make run-fuzix       # シミュレータで起動(キーボード入力は標準入力)
```
起動すると `init` がルート(RAM ディスク)を読み書き可能にして V7 `sh` を動かす(`#` プロンプト)。`reboot` でシミュレータが終了する。`make test` には FUZIX の項目があり、ソースが未取得なら SKIP する。

## 構成
| 場所 | 内容 |
|---|---|
| `fuzix/kernel/cpu/` | `cpu.h` `types.h` `stdbool.h`(FUZIX の `Kernel/cpu-*` に相当) |
| `fuzix/kernel/platform/` | `config.h`、`ysd.s`(ベクタ、起動、例外入口、コンテキスト切替、fork、exec)、`ysdtrap.c`(システムコール、例外、割込み、シグナル、ユーザメモリ)、`ysdmm.c`(メモリ管理)、`devtty.c`(UART)、`devrd.c`(RAM ディスク)、`devices.c`、`libc.c` |
| `fuzix/lib/` | `crt0.s`、`setjmp.s`、`user.ld`、`include/`(stdarg 等)、`libsrcs.txt`(libc のソース一覧) |
| `fuzix/tools/` | `syscall_ysd9000.c`(システムコールスタブの生成)、`mkfuzixbin.c`(`ysd-mkfuzixbin`: FUZIX 実行形式のヘッダ付け) |
| `fuzix/apps/` | `init.c`、テスト用 `hello` `sigtest` `forktest` |
| `fuzix/rootfs/etc/` | ルートに入れる `/etc` のファイル |
| `fuzix/fuzix.mk` | ビルド規則(`Makefile` から include) |

## メモリの使い方
カーネルマップ(KMAP)とユーザマップ(UMAP)が別なので、プロセスごとに 64 KB の独立した空間を持てる。
| | 内容 |
|---|---|
| KMAP ページ 0-B | カーネル(text/rodata/data/bss。連続する RAM フレーム 12 枚。約 41 KB + bss 7 KB) |
| KMAP ページ C | **実行中プロセスの u_data とカーネルスタック**(プロセスごとに RAM フレーム 1 枚。切替で差し替える。`udata` は固定アドレス `0xC000`) |
| KMAP ページ D, E | 窓(フレーム間コピー、RAM ディスクの読み書き用) |
| KMAP ページ F | I/O |
| UMAP ページ 0-E | プロセスのフレーム(プロセスごとに `pmap[][]` で管理。ページ F は無効) |
プログラムは 0100 に読み込まれ(先頭 16 バイトは FUZIX ヘッダを上書きする信号復帰用スタブ)、スタックは確保した領域の上端から下に伸びる。**プロセスのメモリは起動時に全部確保**する(スワップ・遅延割当なし)。fork は全ページをコピーする。
ユーザメモリのアクセスは、ISA の特権命令 `LDU`/`STU`(ユーザマップ経由のワード読み書き)で行う(奇数アドレスはバイト処理)。
物理 RAM: カーネル(フレーム 0-B)、最初のプロセスの u_data(フレーム C)、RAM ディスク(`FZROOT_PPN`=0x48 から 56 枚=224 KB)、残りがプロセス用(約 236 KB)。

## 起動
ブートローダ(`sdboot.s`)がカーネルを 12 フレームに、ルートのイメージを RAM ディスクのフレームに読み込む(起動ブロック `YOS1` の「カーネル」=FUZIX カーネル、「プログラム」=ルートファイルシステム)。ブートローダが論理 0000-6FFF だけをマップして `__kstart` へ渡すので、`ysd.s` の先頭(カーネルの最初のページに置かれる)が KMAP を作り直し、bss をクリアして `fuzix_main` を呼ぶ。そのため **`ysd.o` を最初にリンクする**。カーネルは最大 120 セクタ(60 KB、`ysd-mkdisk`)。

## システムコールとシグナル
- `trap #0`、r0 = 番号。引数は C の呼出し規約どおりユーザスタックに積んだまま(スタックの `[sp+2..]`)。戻りは r0 = 値、r1 = errno(0 なら成功、スタブが `errno` に入れる)。スタブは `syscall_ysd9000` が全番号分を生成する。
- シグナルのハンドラは V7 の意味(配信すると SIG_DFL に戻る)。ユーザスタックにレジスタ一式と戻り先(プログラム先頭の `trap #1` のスタブ)を積んでハンドラを呼び、`trap #1` で復帰する。
- 例外 → シグナル: ページ/保護フォールト SIGSEGV、不正命令・特権違反 SIGILL、アドレスエラー・バスエラー SIGBUS、ゼロ除算 SIGFPE。
- 割込み: IRQ0 = 100 Hz タイマ、IRQ1(YSD8004 bit 0)= UART 受信(16 段 FIFO。割込みごとに空になるまで取り出す)。UART 送信に割込みは無いので、FIFO が満杯で待つ書き手は 100 Hz のタイマで起こす。

## ユーザランド
FUZIX の libc(`Library/libs`)を `ysd-cc` でそのままコンパイルする(浮動小数点なし。`double` と `float` は `-D` で `long` にして宣言だけ通す。`atof`/`strtod` は含めない)。実行形式は `ysd-ld -T fuzix/lib/user.ld -f bin` の出力に `ysd-mkfuzixbin` が 16 バイトのヘッダ(`a_cpu` = 14)を付ける。プロセスに与えるメモリは既定で「プログラムの大きさ + 8 KB」。ルートに入るもの: `sh`(V7)、`ls cat echo cp rm mkdir rmdir pwd ps kill sleep date free sync wc head true false touch chmod uname reboot`、テスト `sigtest forktest`。ルートのファイルシステムは FUZIX の `mkfs`/`ucp`(ホスト用にビルド)で作る。

## 制限
- ルートは RAM ディスク(SD から読み込む。変更は再起動で消える。YSD8003 に書込み機能が無いため)。224 KB に収めるためユーティリティは一部。
- SD カードは FUZIX から使えない(ブロックドライバ未実装)。読み出し専用で `/usr` にマウントする案が次の候補。
- 同時プロセス 15、メモリは起動時に全部確保、スワップ無し。`ps` の時間・名前表示は不完全。
- 性能・サイクルはシミュレータの見積りモデル上の値(`ISA.md` §9.0)。

## 変更履歴
| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-09 | 初版(カーネル、libc、V7 sh、RAM ディスクのルート、テスト) |
