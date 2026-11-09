# FUZIX の移植(YSD9000_poc)

FUZIX(<https://github.com/EtchedPixels/FUZIX>、GPL v2)をこの CPU とシミュレータで動かす。**SORA とは別の OS** として、SD カードの起動ブロックで切り替える(`ysd-mkdisk` で作るカードに FUZIX カーネルを入れれば FUZIX、SORA のカーネルなら SORA が起動する)。FUZIX のソースはこのリポジトリに含めない。`make fuzix-src` が固定版(`FUZIX_REV`)を `build/fuzix-src` に取得する(ネットワークが必要)。

## 使い方
```
make fuzix-src       # 本家のソースを取得(1 回)
make fuzix-image     # build/fuzix/fuzix.img (SD カードイメージ) を作る
make run-fuzix       # シミュレータで起動(キーボード入力は標準入力)
```
起動すると `init` がルート(RAM ディスク)を読み書き可能にして、SD を整えて `/mnt` にマウントし、端末に **`getty` → `login` → ユーザのシェル**を動かす(`login:` が出る。root は `/etc/passwd` でパスワードが空なので、`root` と打つだけで入れ、V7 `sh` の `#` プロンプトになる。ほかのユーザは `$`)。シェルを Ctrl-D で終えると、`init` が `getty` を起動し直す。`halt`(または `shutdown`)でシミュレータが終了する。`reboot` はシステムをリセットして、もう一度起動する(YSD8F00 RESET)。`make test` には FUZIX の項目があり、ソースが未取得なら SKIP する。

## 構成
| 場所 | 内容 |
|---|---|
| `fuzix/kernel/cpu/` | `cpu.h` `types.h` `stdbool.h`(FUZIX の `Kernel/cpu-*` に相当) |
| `fuzix/kernel/platform/` | `config.h`、`ysd.s`(ベクタ、起動、例外入口、コンテキスト切替、fork、exec)、`ysdtrap.c`(システムコール、例外、割込み、シグナル、ユーザメモリ)、`ysdmm.c`(メモリ管理)、`devtty.c`(UART)、`devrd.c`(RAM ディスク)、`devices.c`、`libc.c` |
| `fuzix/lib/` | `crt0.s`、`setjmp.s`、`user.ld`、`include/`(stdarg 等)、`libsrcs.txt`(libc のソース一覧) |
| `fuzix/tools/` | `syscall_ysd9000.c`(システムコールスタブの生成)、`mkfuzixbin.c`(`ysd-mkfuzixbin`: FUZIX 実行形式のヘッダ付け) |
| `fuzix/apps/` | `init.c`、`getty.c`、`login.c`、テスト用 `hello` `sigtest` `forktest` |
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
- 割込み: IRQ0 = 100 Hz タイマ、IRQ1(YSD8004 bit 0)= UART 受信(16 段 FIFO)。実機(33.75 MHz 版で 115200 baud にしたとき)では 1 文字の処理(`tty_inproc` とエコー)が 1 文字の時間より長く、そのままだと貼り付け(ペースト)で FIFO が溢れて文字が欠けた(行が約 30 文字を超えると欠けた)。通常の構成は 9600 baud で、1 文字の時間が長いので余裕がある。そこで割込みハンドラは文字をまず 128 バイトのリングへ移し、1 文字処理するごとに FIFO を見直す。実機で 60 文字の行や、合計 130 文字ほどの複数行の貼り付けが欠けずに通る。それを超える先行入力は、FUZIX の tty 入力キュー(`TTYSIZ` = 132)であふれる。UART 送信に割込みは無いので、FIFO が満杯で待つ書き手は 100 Hz のタイマで起こす。

## SD カード(`/dev/hd1`、`/mnt`)
`devsd.c` が SD カードの 2048 セクタ目(1 MB)以降を FUZIX のファイルシステムとしてブロックデバイス `/dev/hd1`(`hd_*` が minor 0 = RAM ディスク、minor 1 = SD を振り分ける)に見せる。`init` が `/mnt` にマウントする。
- **YSD8003**(読み出し専用): `mount` は `MS_RDONLY`(起動メッセージ `init: /mnt is the SD card (read only)`)。読めるが作れない。
- **YSD8003A**(`docs/YSD8003A.md`、`ysd-sim -sd 8003a`): 読み書きできる(`init: /mnt is the SD card (read-write)`)。書いた内容は 1 ブロックごとにカードへ書かれる(`sync` でバッファが書き出される)。書込み禁止のカード(`-sdro`)は読み出し専用になる。シミュレータでファイルに残すには `-sdw`(`make fuzix-image` のイメージは `build/fuzix/fuzix.img`、使い捨てにするならコピーして使う)。
- イメージの作り方: `make fuzix-image` が `fuzix/sdfs/` の内容で 2 MB のファイルシステム(`build/fuzix/sdfs.img`)を作り、`fuzix.img` の 2048 セクタ目に置く。ホストの `fsck` を通して、ucp が残す空き i-node の表を空にしておく(通さないと、カーネルが 2 つ目のファイルを作れない)。
- 転送は PIO で CPU が待つ(1 セクタあたり実機で約 2 ms)。割込みは使わない。
- **dirty と `fsck`**: 読み書きでマウントしたファイルシステムは、`umount /dev/hd1` で切り離すまで「dirty」の印が付く(`sync` では消えない)。リセットなどで dirty のまま残ると、次の起動でカーネルが警告を出して**読出し専用に落とす**(マウント自体は成功したと返す)。そこで `init` は、書込み可能なカード(ドライバの `SDIO_WRITABLE`)に限り、起動時に `/bin/fsck-fuzix -a /dev/hd1` を実行してから読み書きでマウントする(`fsck` は「Continue?」を必ず尋ねるので、答えは `/etc/yes` の `y` の行を標準入力にして与える)。実機の最初の書込み試験で、この欠陥(書込みが `cannot create` になる)が見つかった。`/bin/umount` は引数に**デバイス**(`/dev/hd1`)を取る。

## カーネルの大きさの制限
カーネル(bss まで)は論理 0000-BFFF に収まる必要がある。C000 には実行中のプロセスの u_data のページが映るため、その上に置かれた変数は**プロセスごとに別物になる**(i-node の割当やブロックの割当が元に戻るように見える不具合の原因になった)。`make fuzix-image` はカーネルのリンク後に `___bss_end` が C000 以下かを検査する。バッファ数 `NBUFS` を 6 から 4、メモリ上の i-node `ITABSIZE` を 20 から 16 にして収めた(受信リングの 128 バイトを足しても余裕は約 270 バイト)。

## ユーザランド
**終了**: `shutdown`(`halt` も同じもの)が、SD カードを `umount`(ファイルシステムを clean にする)して `sync` し、`uadmin(A_SHUTDOWN)` でマシンを止める(`Halted.` を出して終了ポートに書く。ボードでは LED4 が消えて LED5 が点く。この後で電源を切るか、リセットを押す)。`reboot` は同じ手順(umount、`sync`)のあと、`uadmin(A_REBOOT)` でシステムリセット(YSD8F00 RESET、`plt_reboot`)をかけ、ブートローダからもう一度起動する。`shutdown`、`halt`、`reboot` は 1 つのプログラム(`fuzix/apps/shutdown.c`)で、起動された名前で動きを変える。
FUZIX の libc(`Library/libs`)を `ysd-cc` でそのままコンパイルする(浮動小数点なし。`double` と `float` は `-D` で `long` にして宣言だけ通す。`atof`/`strtod` は含めない)。実行形式は `ysd-ld -T fuzix/lib/user.ld -f bin` の出力に `ysd-mkfuzixbin` が 16 バイトのヘッダ(`a_cpu` = 14)を付ける。プロセスに与えるメモリは既定で「プログラムの大きさ + 8 KB」。ルートに入るもの: `sh`(V7)、`ls cat echo cp rm mkdir rmdir pwd ps kill sleep date free sync wc head true false touch chmod uname shutdown halt reboot`、テスト `sigtest forktest`。ルートのファイルシステムは FUZIX の `mkfs`/`ucp`(ホスト用にビルド)で作る。

## コンソール入力の上限と改善の余地
**今の上限**(実機、4 MHz、9600 baud、`-O2`。2026-10-18): シェルが読む前に溜められる入力は **約 130 文字**。回線速度いっぱいの貼り付けで、120 文字の 1 行、60 文字の 2 行、25 文字の 3 行は欠けずに全部実行される。それを超えると欠ける(25 文字の 8 行では 3 行だけ実行、100 文字の 3 行は 0 行)。`-O1` でも同じで、最適化のせいではない。

**原因**は受信の経路ではなく、FUZIX の tty 入力キュー(`TTYSIZ` = 132 バイト、`devtty.c` の `tbuf1`)があふれること。受信割り込みは FIFO の文字をまず 128 バイトのリング(`rxq`)に移し、`tty_inproc` が 1 文字ずつ入力キューに入れる(`tty_inproc` はキューが満杯だと BEL を返して文字を捨てる)。シェルが 1 行目のコマンドを実行している間(`fork` と `exec` で数百 ms かかる)、後ろの行は入力キューに溜まるだけで、132 バイトを超えた分が捨てられる。UART の FIFO(16 文字)やリングが原因ではない: 送信待ちの間(`tty_putc`、`kputchar`)とメモリのコピーの間(`ysd_copy1k`)にリングへ移すので、FIFO はあふれない(RTL と実機で確認)。

**改善の余地**(今はやらない。必要になったら):
1. **入力キューを広げる**(一番小さい変更)。`TTYSIZ` を 132 から 384 程度に(`config.h` で定義)、受信リング `RXQ` を 128 から 256 に。先行入力の上限が 約 380 文字になる。**代償はカーネルの bss**: `fuzix.mk` が bss の終わりを 0xC000 以下に保つ検査をしていて(0xC000 からが `u_data` のページ)、今の bss の終わりは 0xBDF2 なので余裕は 約 520 バイト。+252(キュー)+128(リング)= +380 で収まるが、残りは 約 140 バイトしかない。これ以上広げるにはほかの表(`NBUFS` = 4 の buffer cache など)を削る必要がある。
2. **ソフトウェア フロー制御**(XON/XOFF)。入力キューが半分を超えたら XOFF(0x13)を送り、空いたら XON(0x11)を送る。端末ソフト(minicom の貼り付けなど)が XON/XOFF に従うことが前提。キューの大きさに依らず、長い貼り付けが欠けなくなる。FUZIX の `tty_inproc` は IXOFF を持つので、`devtty.c` で `tty_putc` の送信に XOFF/XON を割り込ませる形になる。
3. **ボーレートを下げる**。受信が欠けるのは「溜まる速さ」が決めるので効かない(キューのあふれは速度に比例しない)。
4. **YSD8001 の受信 FIFO を深くする**(仕様は 16 段)。リングが 128 バイトあるので意味が小さい。
5. **シェルを先に動かす**。`fork`/`exec` が遅い(4 MHz)のが溜まる原因なので、プロセスのコピーを減らす(`vfork` 相当、コピーオンライト)と、行の消化が速くなる。大きな変更。

おすすめは 1(小さく安全)で、足りなければ 2 を足す。

## 制限
- ルートは RAM ディスク(SD から読み込む。変更は再起動で消える)。224 KB に収めるためユーティリティは一部。永続させたいファイルは SD の `/mnt`(下記)に置く。
- 同時プロセス 15、メモリは起動時に全部確保、スワップ無し。
- 先行入力(貼り付け)は約 130 文字まで。それを超えると欠ける(下の「コンソール入力の上限と改善の余地」)。
- 性能・サイクルはシミュレータの見積りモデル上の値(`ISA.md` §9.0)。

## ログイン(`getty` と `login`)
FUZIX 本家の `init`(`Applications/util/init.c`)は `getty` と `login` を中に持っているが、この移植の `init` は SD の `fsck` やマウントなど起動の仕事が別にあるので、**`getty` と `login` を別のプログラム(`fuzix/apps/getty.c`、`login.c`)にして**、`init` の最後で `getty` を動かす。
- `init`: 子プロセスが新しいセッション(`setsid`)で `/dev/tty1` を標準入出力にして `/bin/getty /dev/tty1` を `exec` する。終わったら(`login` の失敗、シェルの終了)、`session ended, restarting` と言って起動し直す。`/bin/getty` が無いときは `/bin/sh` に落ちる。
- `getty`: `/etc/issue`(あれば)とホスト名を出し、`login: ` を表示して名前を読み、`/bin/login 名前` を動かす。空行は無視、EOF(Ctrl-D)で終わる。
- `login`: `getpwnam`、パスワードがあれば `getpass` + `crypt`(先頭 2 文字が salt)。間違いなら `Login incorrect` と言って 1 秒待ち、終わる(`init` が `getty` を起動し直す)。成功したら、端末の持ち主と gid / uid を設定し、`PATH` `HOME` `SHELL` `LOGNAME` を作り、`umask 022`、ホームへ `chdir`、`/etc/motd` を出し、シェルを `-sh`(ログインシェル)として動かす。utmp は使わない。
- ユーザの追加は `/etc/passwd`(ルートのファイルシステム。`fuzix/rootfs/etc/passwd` から作るので、RAM ディスクの変更は再起動で消える)に行を足す。**パスワードは `crypt` の形で書く**(`passwd` コマンドは無い)。
- 試験: `tests/run_tests.sh` の FUZIX の項目(入力の先頭に `root` を足した。`getty` / `login` の試験: 名前の拒否、ユーザのログイン、Ctrl-D での再起動)。

## 変更履歴
| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-09 | 初版(カーネル、libc、V7 sh、RAM ディスクのルート、テスト) |
| 0.2.0 | 2026-10-17 | SD カードを `/dev/hd1` として使えるように(`/mnt`。YSD8003A なら読み書き、YSD8003 は読み出し専用)。ルートの i-node 表を 16 ブロックに、イメージを `fsck` に通す。カーネルの大きさの検査(bss は C000 以下) |
| 0.2.1 | 2026-10-17 | 実機(Tang Nano 9K、読出し専用ビットストリーム、NitrOS-9 のカード)で起動を確認。`hd1` の容量表示を MB に |
| 0.2.2 | 2026-10-17 | 実機で見つかった入力の取りこぼしを修正(受信リング、`ITABSIZE` 16) |
| 0.3.0 | 2026-10-17 | `init` が起動時に SD の `/dev/hd1` を `fsck` で整える(書込み可能なカードだけ。dirty のままだとカーネルが読出し専用に落とす)、`/bin/umount`、`/bin/fsck-fuzix`。`ysd-cc` が `char s[] = { "text" };` を受け付けるように。実機で SD からの起動と書込みを確認 |
| 0.3.1 | 2026-10-18 | 起動時に u_data ページ(C000-CFFF)をゼロクリア(FUZIX は `udata.u_ptab` がゼロの前提。実機の RAM は電源投入時に前回の内容が残っていて、`ptab_alloc` で落ちた。シミュレータの `-I 55` で再現、テストに追加)。`ps` の名前と TIME が正しく出るように、アプリには `p_udata` を足した `proc.h` を使う(カーネルの `struct p_tab` と揃える) |
| 0.3.2 | 2026-10-18 | `shutdown` と `halt` を追加(`/dev/hd1` を umount、sync、停止)。試験を追加 |
| 0.3.3 | 2026-10-18 | 送信待ちの間(`tty_putc`、`kputchar`)と、プロセスのメモリのコピー(1 KB ずつに分けた `ysd_copy1k`)の間に、受信 FIFO を空にする(`ysd_rx_service`)。`-O2` でカーネルが速くなって、受信割り込み中のエコーが送信 FIFO に詰まり、入力を取りこぼしたため。`-O2` でビルド(既定) |
| 0.3.4 | 2026-10-18 | `-O2` 版を実機で確認(起動、コマンド、貼り付け、`shutdown`)。コンソール入力の上限(約 130 文字)と改善の余地を記録 |
| 0.4.0 | 2026-10-18 | `reboot` がシステムリセットで再起動する(YSD8F00 RESET)。`shutdown`/`halt`/`reboot` は 1 つのプログラム。試験は `halt` で終わる |
| 0.5.0 | 2026-11-08 | **`getty` と `login`** を移植し、`init` が端末に `login:` を出すようにした(`fuzix/apps/getty.c` `login.c`、`/etc/issue`)。シェルを Ctrl-D で終えると `getty` が起動し直す。試験の入力に `root` を足し、`getty` / `login` の試験を追加 |
| 0.5.1 | 2026-11-09 | `/etc/issue` を FUZIX 本家(sim09 版)のバナー(`Fuzix 0.5` / `Welcome to Fuzix`)に。`getty` は名前の印字可能文字だけを使う(BS / DEL は消去。回線のノイズや制御文字で `root` が通らないことがあったため) |
