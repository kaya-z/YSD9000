# SORA — YSD9000 マイクロカーネル (v0.16.0)

名称「**SORA — Stack-Oriented Resource Arbiter**  
A microkernel written in direct-threaded Forth, for YSD9000-POC.」  
(旧称 YMK。カーネル本体(HAL を含む)の名称は `sora`。)

## 名称
- 正式名は **SORA — Stack-Oriented Resource Arbiter**(スタック指向の資源調停器)。Forth(スタック指向)で書かれ、資源(メモリ、タスク、割込み)の調停だけをカーネルが受け持つ、という設計を表す。
- **名前の由来は、声優の雨宮天(あまみやそら)さん**。Stack-Oriented Resource Arbiter は、あとから付けた表向きの説明(頭字語)。

方針: **機械依存部は HAL(asm、`os/hal/hal.fs` + `boot.s`、約 200 行)に隔離**し、カーネル本体(`os/kernel/*.fs`)は Forth(機械非依存)。ユーザランドは C または Forth。

## 構成
```
os/hal/     hal.fs boot.s          ベクタ表、トラップ/IRQ エントリ、コンテキスト保存/復帰、MMU 操作
os/kernel/  defs mem pager task ipc syscall loader kernel
os/user/    init console shell (Forth) / mm pm fs sdrv (C のサーバ)/ hello sieve dhrystone ipc* ほかの試験(C)/ デモ digits lm(NPU)cube(GPU)/ jwp basic(SD カード)
```
- **メモリ**: 論理 64KB は 4KB×16 ページ。カーネルは KMAP、タスクごとに UMAP(TCB 内 16 エントリ)。
  ユーザ配置: text 0x1000(ROM を XIP、X のみ)、data/bss は私有 RAM ページ(4KB 境界)、stack ページ D/E(USP=0xF000)、page F は I/O(F_IO 権限のドライバのみ)。
- **タスク**: 最大 15(`NTASKS`=16、tid 0 は予約。TCB 128B)、固定優先度 3 段(P_SERVER/NORMAL/LOW)、同優先度はタイムスライス(タイマ 100Hz、3 tick = 30 ms)。ready マスクで O(1) 選択。
- **IPC**(同期ランデブー): `send / recv / call / reply / replyrecv`。メッセージ = 4 ワード(tag,w1,w2,w3 → r2..r5)。
- **割込み**: ユーザドライバ型。`SYS_IRQ_ATTACH` したタスクへ「tid 0(HW)からのメッセージ」として通知し、`SYS_IRQ_DONE` でマスク解除。
- **システムコール**: `trap #0` 1 本(ベクタ 16)。詳細は下の「システムコール仕様」。
- **ローダ**: ROMFS(0xB0000、ディレクトリ 'RF')から YXE を読み、アドレス空間を構築して起動。権限フラグ F_IO(1)/ F_SPAWN(2)/ F_IRQ(4)/ F_EXEC(8。シェルはデータ RWX)/ F_MEM(16。メモリサーバ)/ **F_GPU**(64。GPU の窓: FED40〜FED7F。NPU の窓と同じページ)/ **F_NPU**(32。NPU の窓だけ: 物理 FED00〜FED37 にあるレジスタの別名のページを、論理 page F に RW でマップする。I/O ページの残り(SD、UART、割込みなど)は見えない。SD から起動するプログラムは権限なしだが、プロセスサーバの `sd_policy`(ファイル名の表: `digits` と `lm` に F_NPU、`cube` に F_GPU)に載った名前には F_NPU を与える。将来は NPU サーバ(IPC)も検討する)。
- **サーバ**: ファイル・コンソール・メモリ管理・プロセス管理などは全てユーザ空間のサーバ(mm / console / sdrv / fs / pm)。init が起動し、最後に shell を起動する。詳細は下の「ユーザ空間のサーバ」。
- **シェル**: 常駐 Forth 外部インタプリタ。 プロンプトは `sora> `(コロン定義の途中は `...> `)。`ps`, `progs`, `run <name>`, 任意の Forth 式/ワード定義。

## システムコール仕様

**呼出し規約**: `r0` = 番号、`r1` = 引数/相手 tid、`r2..r5` = メッセージ(tag,w1,w2,w3)、`trap #0`。
復帰時 `r0` = 状態(0 = 成功、負 = エラー。`recv` 系は送信元 tid)、`r1` = 補助値、`r2..r5` = 受信メッセージ/返り値。
カーネルは TCB 内の保存フレームの r0..r5 を書き換えて復帰させるので、**r6 以降は保存される**(r0–r5 は壊れる)。
C からは `lib/os_ipc.s` の `_ipc(nr, peer, &msg)`(`os/include/ysdos.h` のラッパ経由)、Forth からは `(trap)`(`os/user/ulib.fs`)。

| # | 名前 | 入力 | 出力 / 動作 | 権限 |
|---|---|---|---|---|
| 0 | SEND | r1=宛先 tid, r2..r5=msg | 受信側が待機中なら即配送、そうでなければ宛先の送信キューに並んでブロック。0 / E_NOTASK / E_DEAD | – |
| 1 | RECV | r1=待つ送信元(-1=誰でも。0=HW 通知のみ) | ブロックして受信。r0=送信元 tid、r2..r5=msg | – |
| 2 | CALL | r1=宛先, msg | SEND して REPLY を待つ(S_REPLY)。返信が r2..r5 に入る | – |
| 3 | REPLY | r1=CALL 元 tid, msg | その tid が自分への CALL 待ちのときだけ返信。違えば E_PERM | – |
| 4 | REPLYRECV | r1=返信先(-1=返信なし), msg | REPLY して直ちに RECV(ANY)。サーバのメインループ用(1 回のトラップ) | – |
| 5 | YIELD | – | 同優先度の末尾へ | – |
| 6 | EXIT | r1=終了コード | タスク終了。私有ページ回収、ブロック中の相手に E_DEAD | – |
| 7 | SLEEP | r1=ticks(0 は yield) | tick(10 ms)単位でスリープ | – |
| 8 | TICKS | – | r0=下位、r2=上位(32bit tick カウンタ) | – |
| 9 | SPAWN | r1=プログラム id, r2=flags, r3=prio | 新タスク起動、tid を返す。flags は自分の部分集合のみ | F_SPAWN |
| 10 | IRQ_ATTACH | – | 自分を IRQ1(YSD8004)の通知先にして、マスク解除 | F_IRQ |
| 11 | IRQ_DONE | – | IRQ1 を再度許可(レベル信号を処理し終えた合図) | – |
| 12 | SBRK | r1=増分バイト(負なら縮小) | 呼出し前のブレーク(確保領域の先頭)を返す。ページを割当て UMAP 再ロード。上限 0xD000 を超えると E_NOMEM | – |
| 13 | SETSVC | r1=サービス番号(0–7) | 自分の tid をそのサービスとして登録(0=console, 1=timer(IPC テスト用), 2=block, 3=fs, 4=pm, 5=mm) | – |
| 14 | GETSVC | r1=サービス番号 | 登録 tid(名前解決) | – |
| 15 | GETTID | – | 自分の tid | – |
| 16 | DEBUG | r1=文字 | シミュレータのデバッグ出力ポートへ 1 文字 | – |
| 17 | KILL | r1=tid | 他タスクを強制終了(自分は E_INVAL) | F_SPAWN |
| 18 | PS | r1=スロット | r0=状態+256×優先度、r2=プログラム id、r3=flags | – |
| 19 | (PROGNAME) | – | **廃止**(ROM のプログラム名は fs サーバの `/rom` で引く) | – |
| 20 | SHUTDOWN | r1=終了コード | システム停止(シミュレータ終了)。**終了コード 256 はシステムリセット**(YSD8F00 RESET: ブートローダからもう一度起動する。シェルの `reboot`) | F_SPAWN |
| 21 | EXEC | r1=YXE イメージのアドレス, r2=flags, r3=優先度, r4=長さ, r5=タグ | 呼び出し側のメモリのイメージから新タスクを作る(専用 RAM フレームにコピー)。SD カード上のアプリの起動に使う(`docs/FS.md`) | F_SPAWN |
| 22 | PUTDATA | r1=相手 tid, r2=相手のアドレス, r3=自分のアドレス, r4=長さ | 自分のメモリを、自分への CALL で待っている相手へコピー | – |
| 23 | GETDATA | 同上 | 待っている相手のメモリを自分へコピー | – |
| 24 | SETPM | – | 呼び出し側をプロセスサーバとして登録(終了通知を受ける) | F_SPAWN |
| 26 | SETPAGER | – | 呼び出し側をページャ(メモリサーバ)として登録 | F_MEM |
| 27 | NEXTFAULT | – | ページフォルトの記録を 1 件取り出す(ページャのみ) | – |
| 28 | MAPNEW | r1=tid, r2=通し番号, r3=ページ | 止まっているタスクのヒープにゼロ埋めのフレームを入れる | F_MEM |
| 29 | RESUME | r1=tid, r2=通し番号, r3=コード | 命令を再実行(0)または終了(0 以外) | F_MEM |
| 31 | FRAMEALLOC | – | 持ち主のいない(共有用の)フレームを確保 | F_MEM |
| 32 | FRAMEFREE | r1=ppn | そのフレームを返す(マップが残っていれば拒否) | F_MEM |
| 33 | FINDVA | r1=tid, r2=ページ数 | 空きページ列を探す | F_MEM |
| 35 | ROMREAD | r1=アーカイブのページ, r2=ページ内オフセット, r3=書込み先, r4=バイト数 | プログラムアーカイブのバイト列を呼び出し側に写す(fs サーバがディレクトリを解析する) | F_SPAWN |
| 34 | MAPFRAME | r1=tid, r2=ページ, r3=ppn, r4=rw | 共有フレームのマップの追加/削除 | F_MEM |
| 30 | MEMINFO | r1=tid(0=システム) | フレームの統計 | – |
| 25 | REAP | – | 終了記録を 1 件取り出す(tid、終了コード、タグ)。プロセスサーバだけ | – |

エラー値: E_NOTASK −1(存在しない tid/id)、E_DEAD −2(相手が死んでいる)、E_PERM −3、E_NOMEM −4、E_INVAL −5(未定義番号など)。

**設計上のポイント**
- システムコールは IPC(0–4)がほとんど: ファイル/コンソール/タイマ等は全てユーザ空間のサーバへのメッセージ。カーネルはスケジューリング・IPC・メモリ・割込み転送だけ。
- IRQ はメッセージとして届く: 送信元 = HW(tid 0)、tag = `0xF000 + irq 番号`(IRQ1 は `0xF001`)。受信待ちならすぐ配送、そうでなければ保留ビット(`TCB_IRQP`)。
- ディスパッチは `os/kernel/kernel.fs` の `syscall`(`case`)。ホットな番号(REPLYRECV/CALL/SEND/RECV/REPLY/YIELD)を先頭に並べてある。
- ユーザ例外(不正アクセス等)はシステムコールではなくカーネルが報告してタスクを終了(`user-fault`)。
- 新しいシステムコールの追加: `defs.fs` に番号定数 → `syscall` の `case` に 1 行 → `ysdos.h` / `ulib.fs` にラッパ。

## ユーザ空間のサーバ
カーネルは「仕組み」(スケジューラ、IPC、ページマップ、フレーム、割込みの転送)だけを持ち、「方針と管理」は全てユーザ空間のサーバが持つ。サーバは普通のタスクで、`SYS_SETSVC` で自分の tid をサービス番号に登録し、クライアントは `SYS_GETSVC` で tid を引いて `CALL` する(メインループは `REPLYRECV`)。長いデータ(パス、バッファ)は IPC の 4 ワードに入らないので、要求構造体のアドレスを渡し、サーバが `SYS_GETDATA`/`SYS_PUTDATA` でクライアントのメモリを読み書きする(クライアントはサーバへの CALL 中なので許される)。

| サーバ | プログラム id | 実装 | サービス | 権限 | 役割 | 詳細 |
|---|---|---|---|---|---|---|
| **init** | 0 | Forth(`init.fs`) | – | SPAWN IO IRQ EXEC MEM | 最初のタスク。下の順にサーバを起動し、`[ ok ]` を表示し、shell を起動して**終了する**(常駐しない) | – |
| **mm** メモリサーバ | 14 | C(`mm.c`) | `SVC_MM`=5 | SPAWN MEM | **ページャ**。遅延ヒープのページフォルトを処理し、タスクごとの割当上限を守らせる。共有メモリの管理、`free` の統計 | `MM.md` |
| **console** コンソール | 1 | Forth(`console.fs`) | `SVC_CONSOLE`=0 | IO IRQ | UART(YSD8001)をユーザモードで駆動。受信は HAL の高速経路が溜めるリング(256B)から取り出す。`CON_PUTC`/`CON_WRITE`/`CON_GETC` | 下記、「UART 受信」節 |
| **sdrv** SD ブロックドライバ | 9 | C(`sdrv.c`) | `SVC_BLOCK`=2 | IO | YSD8003 / YSD8003A の 512B ブロックの読出しと書込み(書込みは YSD8003A のカードだけ)。STAT を `yield` しながらポーリング(IRQ1 は console が持つ)。`BLK_READ`/`BLK_WRITE`/`BLK_INFO` | `FS.md` |
| **fs** ファイルシステムサーバ | 10 | C(`fs.c`) | `SVC_FS`=3 | SPAWN | SD 上の YFS(版数 2 は書込み可。ファイルとディレクトリの作成、書込み、削除、名前変更。`docs/FS.md`)を sdrv 経由で読み書きする。`FS_STAT/READ/READDIR/EXEC/INFO/PROG`。仮想ディレクトリ `/rom`(ROM/DOS のプログラムアーカイブ)も公開する | `FS.md` |
| **pm** プロセスサーバ | 12 | C(`pm.c`) | `SVC_PM`=4 | SPAWN EXEC | 名前の解決、起動する権限の決定、`wait`、`kill` の許可判断、`ps`、シャットダウン。終了記録をカーネルから `SYS_REAP` で受ける。`PM_SPAWN/RUN/WAIT/KILL/LIST/SHUTDOWN` | `PM.md` |
| **shell** | 2 | Forth(`shell.fs`) | – | EXEC のみ | サーバではなく対話プログラム(クライアント)。`run`/`kill`/`ps`/`free` などは pm、mm、fs へ依頼する | – |

**起動順**(`init.fs`): mm → console → sdrv → fs → pm → shell。mm を最初に起動するので、それ以降の全タスクの `sbrk` は遅延ヒープになる。console を待ってから `[ ok ]` を UART に出す。init の終了後は、サーバは P_SERVER(最高優先度)、shell と起動したアプリは P_NORMAL/P_LOW で動く。

**サーバ間の依存**(一方向。循環は作らない):
```
shell ─→ pm ──→ fs ──→ sdrv ──→ (YSD8003 SD)
  │      │      └─(/rom)→ カーネル(SYS_ROMREAD)
  │      └──→ カーネル(SYS_SPAWN/EXEC/KILL/REAP)
  ├────→ fs, mm(ls/cat/free)      カーネル ─(ページフォルト)→ mm
  └────→ console ──→ (YSD8001 UART)       全タスク ─(表示)→ console
```
- mm は他のサーバを呼ばない(fs などを呼ぶと、fs のヒープのフォルトを mm が待つデッドロックになるため)。割当上限をサーバ権限かどうかで決めるのも、`SYS_PS` の flags で判断して mm から他のサーバに問い合わせないため。
- pm は SD 上のアプリを起動するとき fs から読んだイメージを `SYS_EXEC` に渡す(カーネルは SD を知らない)。

**権限の与え方**: 権限フラグ(F_IO=1、F_SPAWN=2、F_IRQ=4、F_EXEC=8、F_MEM=16)は `SYS_SPAWN`/`SYS_EXEC` の呼出し側が渡すが、**自分の持つ部分集合だけ**。init は全部持ち、各サーバには必要な分だけ渡す。ユーザが `run` で起動するアプリは pm の権限表で決まり(既定は 0)、シェルは SPAWN/KILL/SHUTDOWN を持たない。

**サービス番号 1(`SVC_TIMER`)**は IPC の負荷テスト(`ipcsrv`/`ipccli`)が使う。タイマ割込みを使う常駐のタイマサーバは無く、`SYS_SLEEP`/`SYS_TICKS` はカーネルが直接処理する。
**カーネルに残してあるもの**: プログラム id からの起動(`SYS_SPAWN`。init がサーバ群を起動するための初期化用)、ROM アーカイブの生バイトの読出し(`SYS_ROMREAD`)。

## 起動シーケンス(ブートローダと 2 つのモード)
リセット → ブート ROM のブートローダ(`os/hal/sdboot.s`、論理 7000)が **SD カード(YSD8003)の LBA 0** を読み、有効な OS があるかを判定する。

| モード | 条件 | カーネル | プログラム(ROMFS) |
|---|---|---|---|
| **DOS モード**(ディスク OS) | SD に有効な OS | SD から RAM に読み込み、論理 0000- にマップ | SD から RAM フレームに読み込んだアーカイブ |
| **ROMFS モード** | カード無し/OS 無し/ヘッダ不正/イメージ破損 | ブート ROM のカーネル | プログラム ROM(物理 B0000-)のアーカイブ |

(「DOS モード」は「ディスクから OS を読み込んで動く」モードと解釈した。)
ブートローダはまず `YSD9000_poc boot ROM 1.1.0`(ブート ROM のバージョン。初版は 1.0.0)を出し、SD カードの判定結果を 1 行で表示する: `SD card : OS found, loading (DOS mode)` / `SD card : not present, ROMFS mode` / `SD card : no OS found, ROMFS mode` / `SD card : invalid OS header, ROMFS mode` / `SD card : OS image corrupt, ROMFS mode`。続いてカーネルがロゴとバージョン(`src/common/version.h` から生成)、起動モード、メモリ量を表示し、init が各サーバの起動状況(`[ ok ] …`)を表示してシェルのバナーが出る。DOS モードの例:

```
YSD9000_poc boot ROM 1.1.0
  SD card : OS found, loading (DOS mode)

   ____    ___   ____      _    
  / ___|  / _ \ |  _ \    / \       SORA microkernel 0.3.0
  \___ \ | | | || |_) |  / _ \      Stack-Oriented Resource Arbiter
   ___) || |_| ||  _ <  / ___ \
  |____/  \___/ |_| \_\/_/   \_\

  YSD9000_poc: 16-bit CPU, 20-bit address space, 4 MHz

  boot mode : DOS  (OS and programs loaded from the SD card)
  memory    : 704 KB RAM, 420 KB free

  [ ok ] memory server (pager)
  [ ok ] console server
  [ ok ] SD card block driver
  [ ok ] file system server (YFS)
  [ ok ] process server
  [ ok ] shell

SORA shell  --  Forth in user mode.  Type 'help' for the commands.
```
(UART は 9600 baud なので、この表示に約 0.4 秒かかる。init の表示はコンソールサーバが起動してから UART に出す。)

**有効な OS の条件**(ブートブロック `YOS1`、`src/tools/mkdisk.c`): マジック `YOS1`、ヘッダ 256 ワードの和が 0、版数 1、カーネル 1〜120 セクタ(ブートローダは論理 0000-6FFF の 7 フレームだけをマップする。それ以上のカーネルは自分で残りをマップする。FUZIX が使用)、プログラムアーカイブ 1 セクタ以上、フレームが RAM(物理 00000-7FFFF)に収まり重ならないこと。さらに読み込み後にカーネルとプログラムそれぞれの **16bit ワード和**がヘッダの値と一致すること(YSD8003 はデータ CRC16 を検査しないので、ここで整合性を確認する)。どれかが違えば ROMFS モードにフォールバックする。

**SD カードの構成**(`ysd-mkdisk`): LBA 0 ブートブロック(512B: マジック、版数、カーネルの LBA/セクタ数/ワード和/読込フレーム/エントリ、プログラムの LBA/セクタ数/ワード和/読込フレーム、名前、ヘッダ和)/ LBA 1- カーネルイメージ(論理アドレス 0 からのバイト列)/ 続けてプログラムアーカイブ(`ysd-mkromfs -b` でフレーム番号を焼き込んだ ROMFS)。

**ブートローダの動作**: ① LBA 0 を PIO で読む(MMU オフ)② 有効なら MMU をオンにし、ブートローダ用のマップ(ページ 0-7 ブート ROM、8-B ブート RAM、F I/O)を作る ③ ウィンドウ(ページ D)に RAM フレームを順にマップしてセクタを書き込み、ワード和を検証 ④ カーネルのフレームを論理 0000- にマップ(ページ 7 はブート ROM のまま)⑤ `__kstart` へジャンプ。レジスタ渡し: r0=モード(0/1)、r1=カーネル先頭フレーム、r2=カーネルフレーム数、r3=プログラム先頭フレーム、r4=プログラムフレーム数。ROMFS モードでは MMU をオフにして r1=F0、r2=8、r3=80、r4=70 で `__kstart` へ。

カーネル(`boot.s` → Forth 変数 `boot_mode`/`kbase_ppn`/`kframes`/`prog_ppn`/`prog_frames`)は、受け取った値で KMAP(論理 0000-7FFF)を作り、カーネルとプログラムのフレームをフリープールから除外し、ローダ(`loader.fs`)はプログラムアーカイブの場所として `prog_ppn` を使う。以降は ROMFS モードと同じ: HAL init → kernel 初期化 → init(prog 0)→ console(prog 1)→ shell(prog 2)。

**DOS モードの RAM 配置**(既定): カーネル = フレーム 00-05(物理 00000-05FFF。22.6 KB、45 セクタ)、プログラムアーカイブ = フレーム 30-6F(物理 30000-6FFFF。256 KB、512 セクタ)、残りがユーザのデータ/スタック用のフリープール(RAM 704 KB のうち、起動直後に約 420 KB)。ブート時間は SD からの読込みが支配的で、約 557 セクタ(カーネル 45 + アーカイブ 512。以前の測定の 270 セクタで約 680 万クロックから、4 MHz で約 3.5 秒と見積もれる)。
**ROM のプログラム一覧**は fs サーバの `/rom`(`progs` = `ls /rom`)。カーネルはアーカイブの生バイトを渡し(`SYS_ROMREAD`)、id からの起動(`SYS_SPAWN`)だけを持つ。
**サーバ**: **mm(メモリサーバ。遅延ヒープのページャ、割当上限、`free`。`docs/MM.md`)**、console(UART)、sdrv(SD ブロック)、fs(YFS)、pm(プロセスサーバ。名前・権限・wait・kill・ps。`docs/PM.md`)。シェルは SPAWN/KILL の権限を持たず、pm に依頼する。
**SD カードの扱い(実行時)**: ブート後は、`sdrv`(ブロックドライバ)と `fs`(YFS ファイルシステムサーバ)が SD カードを読み、**カード上のアプリケーションを `run` で起動できる**(`docs/FS.md`。アプリをカードに入れる手順もここ)。DOS モードのカードには、OS・プログラムアーカイブの後ろに YFS ボリュームを置く(ブートブロックの +64 に位置を記録)。ROMFS モードでも、データカード(YFS が LBA 0)があれば同じように使える。
**制限**: ① 書込みは YSD8003A のカードだけ(YSD8003 は読出し専用)② カーネルは 120 セクタ(60 KB)まで(ブートローダが論理 0000-6FFF の 7 フレームだけをマップする。今のカーネルは 22.6 KB)③ タスクは最大 15(`NTASKS`=16、tid 0 は予約)④ ユーザの論理アドレス空間は 64 KB(16 ビットのポインタ)。

## ポーティング
1. HAL(`hal.fs`/`boot.s`)のプリミティブ(トラップ/IRQ エントリスタブ、`hal-resume`、`hal-load-umap`、`hal-kmap`、`hal-mmu-on`、`hal-wait`、`hal-halt`、`hal-timer-ack`、`hal-irqmask`、`hal-cycles`、`hal-faddr/fcause`)を新アーキテクチャで再実装。
2. `defs.fs` の定数(TCB レイアウト、ページ数)を調整。
3. カーネル本体(task/ipc/syscall/loader)は変更不要(Forth で記述され、レジスタ操作は `reg!`/`reg@` 経由)。

## UART 受信(9600 baud の連続受信に追従する仕組み)
> **16 段 FIFO(既定)について**: YSD8001 の RX・TX は 16 段の FIFO になった(`PERIPHERALS.md`)。受信の猶予は 1 文字 4170 クロックから **66,720 クロック**(約 16.7 ms)に広がるが、以下の高速経路は**そのまま残してある**(FIFO は 1 割込み 1 バイトでの取り出しでも動く。1 バイトバッファの YSD8001 `-fifo none` でも追従できることを回帰テストで確認している)。以下の説明は、猶予の短い 1 バイトバッファを前提にした設計の記述。
YSD8001 には受信 FIFO が無く、`RX_READY` が立っている間に次の文字が届くと**捨てられる**(`PERIPHERALS.md`)。ターミナルから 1 行を打つ(または貼り付ける)と、1 行分が 4167 クロック間隔で一度に届くので、IRQ から読み出しまでを 4167 クロック以内に終える必要がある。従来の「IRQ → カーネル(Forth)→ 通知 → コンソールサーバ(Forth)が読む」経路は約 1 万クロック(出力中は 4 万以上)かかり、文字が落ちていた(`help` が `hl` になる)。次の 3 つで解決した:
1. **IRQ1 の高速経路**(`hal.fs` の `xs_irq1`、asm 約 40 命令): UART 受信割込みを HAL で直接処理する。STAT を見て RX を読み、`RX_READY` と INTC の `IRQ_STAT` を W2C でクリアし、1 バイトをリングへ入れる(約 100〜200 クロック)。クリアの順序は「INTC のラッチを先にクリアし、その後 RX_READY を確認」(間に届いた文字のパルスを取りこぼさない)。
2. **受信リング**: 専用の RAM フレーム(カーネルの論理 C000、コンソールサーバにも同じアドレスで書込み可能にマップ)に、`+0 head`(カーネルが書く)`+2 tail`(コンソールが書く)`+4 捨てたバイト数` `+16 データ 256 バイト`。コンソールサーバは UART の RX を直接読まず、リングから取り出す(`os/user/console.fs`)。リングが一杯のとき(255 バイト溜まったとき)だけ捨てる。
3. **カーネルの割込み許可**: カーネルイベントは長い(1 つで数千〜数万クロック)ため、イベントの間も IRQ1 だけを受け付ける(`hal-kenter` で CPU の `IRQMASK` を IRQ1 のみにして `ei`、タイマ IRQ0 は閉じる。タイマはレベル信号なので、ユーザモードへ戻った後に受理される)。カーネルを中断した高速経路は、TCB やカーネル変数に触れず、フラグ `rx_flag` だけを立てる。カーネルはイベントの最後に、割込みを止めた状態(`hal-kleave`)でそのフラグを見て、コンソールへの通知に変換する。ユーザモードを中断した場合は、コンソールが `recv` で待っていればその場で(通常の経路で)起こし、そうでなければ TCB に「通知保留」を立てる。
受信リングのフレームは「予約済み」で、init やコンソールが終了しても解放されない。
シミュレータの `-F`(テストベンチ側のフロー制御)は、プログラムの実行中に大量の入力を先行して貼る場合の自動テスト用で、通常の回帰テストは**フロー制御なしの 9600 baud**で動かしている(DOS/ROMFS 両モード)。長時間のカーネル区間の確認用に、シミュレータは「カーネルモードが連続する最長のクロック数」を統計に出す。

## 性能
OS 上の Dhrystone は 1,589 D/s(0.90 DMIPS)、ベアメタルは 1,597 D/s(2026-12-02、シミュレータの ISA 見積りモデル)。ホットパスの IPC とスケジューラは 0.5.0 でアセンブラにした(下)。

**IPC とスケジューラのアセンブラ化(0.5.0)**: `ipcbench`(SD カードの `/bin/ipcbench`: `ipcsrv` に 3000 回 `CALL` する、続けて 3000 回 `YIELD`)で測った。シミュレータ(ISA の見積り): `CALL` 1 回(往復で文脈切替 2 回)は約 20800 → 約 4500 クロック(4.6 倍)、`YIELD` 1 回は約 6500 → 約 1900 クロック(3.4 倍)、DOS モードのこの測定の全体は 98.7M → 36.1M クロック。**実機**(Tang Nano 9K、タイマの tick = 10 ms = 40000 クロック): `CALL` 3000 回が 3000 → 546 tick(約 40000 → 約 7300 クロック/回、5.5 倍)、`YIELD` 3000 回が 750 → 231 tick(約 10000 → 約 3100 クロック/回、3.2 倍)。

**システムコールの経路と受け渡しのアセンブラ化(0.16.0、SORA 0.3.0)**: Forth が残っていた、よく通る 3 か所と、ページ表の書き込みを直した。ISA とシステムコールの ABI は変えていない。

| 段 | 変更 | 場所 |
|---|---|---|
| B | 番号 6 以降を先頭から順に比べる `CASE` を、全番号(0〜35)の番地の表 `y_systab` に。`GETTID` はアセンブラ | `kernel.fs` |
| A | `GETDATA` / `PUTDATA` をアセンブラに(`y_getdata` `y_putdata`)。検査をすべて終えるまで何も変えず、普通でない場合(エラー、奇数番地、0 バイト、まだフレームのない遅延ヒープ)は従来の Forth のワード `sys-getdata` / `sys-putdata` が最初からやり直す | `loader.fs` |
| E | `TRAP #0` は `kernel-event`(Forth)を通らず、入口 `xs_trap0` から表で直接飛び、`y_kdone` で終わる(割込みマスク、`rx_flag` の確認、`schedule` は同じ順序)。割込みとフォールトは従来どおり `kernel-event` | `hal.fs` |
| F | タスクを替えるときの、ページ表 16 個の書き込みのループを開く | `task.fs` |

シミュレータ(`tn9k.tim`、4 MHz)の `osbench`、1 回のクロック数。右へ順に重ねた値:

| 試験 | 0.2.0 | B | +A | +E | +F(0.3.0) | 倍率 |
|---|---|---|---|---|---|---|
| `sys.self` | 5,660 | 2,504 | 2,504 | 1,876 | 1,876 | 3.02 |
| `sys.yield` | 4,013 | 4,010 | 4,010 | 3,384 | 2,883 | 1.39 |
| `ipc.echo` | 9,343 | 9,337 | 9,337 | 8,087 | 7,080 | 1.32 |
| `ipc.get512` | 58,090 | 55,349 | 22,066 | 20,209 | 19,183 | 3.03 |
| `ipc.put512` | 58,212 | 55,594 | 22,299 | 20,442 | 19,415 | 3.00 |
| `fs.create` | 618,638 | 599,397 | 379,664 | 373,706 | 365,063 | 1.69 |
| `fs.write512` | 492,277 | 476,227 | 290,795 | 277,837 | 271,596 | 1.81 |
| `fs.read512` | 291,038 | 280,323 | 153,813 | 150,988 | 147,442 | 1.97 |
| `fs.read4k` | 1,150,819 | 1,140,050 | 920,254 | 912,788 | 898,538 | 1.28 |
| `proc.run` | 1,382,392 | 1,331,271 | 964,245 | 940,041 | 929,275 | 1.49 |

`cpu.*` と `mem.copy4k` は変わらない。カーネルは 22,608 → 22,796 バイト(同じ 45 セクタ)。受け渡しの境界条件は `/bin/xcptest`(サーバは `/bin/xcpsrv`)で確かめる。0.2.0 のカーネルでも同じ 997 項目に合格するので、動作は変わっていない。`DEBUG` を 1 にしたときのシステムコールの追跡表示(番号 6 以降だけ)はなくした。実機(Tang Nano 20K)でも効果はほぼ同じ(`docs/OSBENCH.md` 5.3)。`xcptest`(997 項目)、`fswtest`(374 項目)、`ipcbench`、貼り付け、`reboot` も実機で確かめた。

## テスト
`make run-dos`(SD カードイメージ `build/disk.img` から起動)と `make run-os`(ROMFS モード)。全件の回帰試験は `bash tests/run_par.sh`(並列、約 7 分)。
`make test`: SD カードのファイルシステム(ls/cat/exec、60 回連続起動、権限、不正なイメージ)、DOS モード(SD から起動。プログラム ROM 無しで全テストスクリプトを実行)と ROMFS へのフォールバック(カード無し/空のカード/OS の無いカード/ヘッダ不正/カーネル破損/プログラム破損/カード切詰め)、カーネル起動/シェル、ユーザ定義ワード、ROMFS 一覧、C プログラム(hello/sieve)、2 クライアント+サーバの IPC ストレス(プリエンプション込み)。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
| 0.1.0 | 2026-10-03 | sim_impl_policy 監査対応(FPGA_MAPPING.md): コンソール連続受信速度の制限を追記 |
| 0.1.0 | 2026-10-03 | SD カード対応(YSD8003): ブートローダ、DOS モード/ROMFS モード、SD カード構成を追加 |
| 0.1.0 | 2026-10-03 | SD カード上のアプリ起動(YFS): SYS_EXEC/PUTDATA/GETDATA、sdrv/fs サーバ、NTASKS=16 |
| 0.1.0 | 2026-10-03 | UART 受信の高速経路・受信リング・カーネル割込み許可(行単位の入力が落ちる不具合の修正)|
| 0.1.0 | 2026-10-03 | 起動メッセージ(ロゴ、バージョン、モード、メモリ、サーバ状況)を整備 |
| 0.1.0 | 2026-10-04 | プロセスサーバ pm、SYS_SETPM/SYS_REAP、DOS モードのアーカイブ位置 0x40 |
| 0.1.0 | 2026-10-04 | メモリサーバ mm、SYS_SETPAGER〜SYS_MEMINFO、起動メッセージに追加 |
| 0.1.0 | 2026-10-04 | 共有メモリ用のシステムコール(31〜34) |
| 0.1.0 | 2026-10-04 | SYS_ROMREAD、SYS_PROGNAME 廃止 |
| 0.1.0 | 2026-10-04 | UART が 16 段 FIFO になったことの注記 |
| 0.1.0 | 2026-10-04 | 「ユーザ空間のサーバ」の節を追加(一覧、起動順、依存関係、権限)。タスク数・サービス番号の記述を更新 |
| 0.1.0 | 2026-10-04 | シェルにプロンプト `sora> `(定義の途中は `...> `)を追加 |
| 0.1.0 | 2026-10-09 | ブートローダが 120 セクタ(60 KB)までのカーネルを読む(FUZIX の移植。`docs/FUZIX.md`) |
| 0.1.0 | 2026-10-12 | ブートローダに UARTBOOT(FPGA 用: SD に OS が無いとき UART から画像を読む。`docs/FPGA.md`) |
| 0.2.0 | 2026-10-18 | シェルの `reboot`: `SYS_SHUTDOWN` の終了コード 256 でシステムリセット(`hal-reset`、YSD8F00 RESET)。プロセスサーバの `PM_SHUTDOWN` は引数をそのまま渡す |
| 0.3.0 | 2026-10-18 | ブート ROM が起動時にバージョンを表示(`YSD9000_poc boot ROM 1.1.0`、初版は 1.0.0) |
| 0.4.0 | 2026-10-18 | SORA のファイルシステムが書込み可に(YFS 版数 2: `docs/FS.md`)。シェルに `cd` `pwd` `mkdir` `rmdir` `rm` `mv` `cp` `write` `append` `df`。DOS モードのアーカイブ位置を 0x40 から 0x30 に(fs サーバとシェルが大きくなったため)。`make run-dos` は `-sd 8003a` |
| 0.4.1 | 2026-10-19 | ブート ROM 1.1.0: FPGA 版のブート ROM がタイトルのあとに RAM を検査する(`MEMORY CHECK >>>>… OK 512K`。sim09 の FPGA 版に合わせた)。シミュレータ(`ysd-sim`)と ROMFS の `sdboot.s` は検査しない |
| 0.5.0 | 2026-10-25 | IPC とスケジューラをアセンブラ化した(`os/kernel/task.fs` の `enq` `schedule`、`os/kernel/ipc.fs` の `SEND` `RECV` `CALL` `REPLY` `REPLYRECV` と `irq-dev`、`os/kernel/kernel.fs` の `syscall`(番号 0..5 を直接分岐、他は従来の Forth)。ready キューとスケジューラは Forth のレジスタ(ip rp tos)に触れない `y_enq` `y_pick` と `CODE schedule`)。Forth の語とは同じ意味(TCB の形、キュー、ブロックの順序は同じ)。新しい測定プログラム `ipcbench`(SD カード)。`CALL` 往復 約 20800 → 約 4500 クロック、`YIELD` 約 6500 → 約 1900 クロック。ISA・システムコールの ABI は変更なし |
| 0.5.1 | 2026-10-25 | 実機(Tang Nano 9K)で SORA が起動直後に panic した原因を直した: FPGA のブート RAM(Forth のスタックと変数の置き場)が 2 ポートの RAM に合成され、1 ビット化けて格納された(`docs/FPGA.md` 0.2.9)。カーネルの変更ではない(HEAD の SORA も同じ症状だった)。直した後、UART 起動(SD カード無し)の実機で 0.5.0 の SORA が起動し、`run ipcdrv`(IPC のストレス試験)が通ることを確認 |
| 0.6.0 | 2026-10-25 | 日本語ワープロ `jwp` を SORA に移した(`docs/JWP.md` の SORA 版。SD カードの `/bin/jwp` と `/skk/skk.dic`)。ファイルシステムのサーバのプログラムの読み込みを `sbrk` に(26 KB 級のプログラムを起動できるように)、libos を `os_priv.c` `os_fs2.c` に分割(使う関数だけリンクされる) |
| 0.7.0 | 2026-10-26 | MK09 の BASIC(`mk09/apps/basic`、ソフト浮動小数点とトークン化・コンパイルした内部形式)を SORA に移した。ソースは共通(`-DYMK`、`os/user/basic_ymk.h`、`os/user/ymk/types.h`)。SD カードの `/bin/basic`、`/bas/*.bas`(`run basic`)。**プログラムの読み込みをプロセスサーバに移した**: 約 33 KB の実行ファイルはファイルシステムのサーバ(ヒープ 24 KB)では読めないので、PM(ヒープ 36 KB: `0x4000`〜`0xD000`)が `ysd_fs_read` で読んで `SYS_EXEC` で起動する(`os/user/pm.c` の `load_exec`。上限 36 KB。`fs.c` の `FS_EXEC` はそのまま残る)。**SORA のユーザ空間の制限**: コードと rodata が `0x1000` から約 33 KB、データは次のページから、`0xD000` から上はスタック(2 ページ)なので、データ+bss は約 12 KB しか取れない。そのため BASIC のプログラム領域は **1800 バイト**、配列は 400 個(MK09 は 7000 バイトと 2000 個)。大きくするには、ローダーとリンカーの変更(スタックを 1 ページにする、bss がスタックのページを使える、など)が要る。行の編集と**エコーはプログラムの中**(SORA のコンソールは生): `^C` で実行中のプログラムを止める(`?Break in N`)ため、コンソールのサーバに `CON_POLL`(待っている文字数。`libos` の `ysd_kbhit`)を足した(`jwp` も画面の描き直しを省くのに使う)。**注意**: ROM のプログラムの番号は `init` が固定の番号でサーバを起動するので、新しいプログラムは `C_PROGS` の最後に足す(途中に入れると番号がずれて起動しない。ipcbench を ROM に入れて起動しなかった原因はこれ)。ROM の `basic`(最初の版)は `bss` が `0xD000` を超えていたが、ROM からの起動は検査がなく動いてしまった(スタックと重なる): 取り下げた |
| 0.8.0 | 2026-10-26 | タイマ割り込み(IRQ0)の高速経路(`os/hal/hal.fs`、`xs_irq0`): 走っているのがユーザタスクで、眠っているタスクがいなくて、タイムスライスが続く(または使い切っても同じ優先度以上で待つタスクがいない)tick は、入口で数えて `reti` する(数十クロック)。それ以外は従来の Forth のカーネルイベント(`xs_irq0_full`)。判断が済むまで何も書き換えないので tick は二重に数えない。BASIC のマンデルブロ: 模型 153.6 → 142.3 秒、**実機 112 → 105 秒**。`ipcbench`(実機)`CALL` 546 → 500 tick、`YIELD` 231 → 215 tick。きっかけは、MK09 の BASIC が SORA より遅い理由を調べて、カーネルモードの時間(タイマ割り込みなど)が MK09 で 44%、SORA で 25% あったこと(MK09 の C カーネルにも同じ考え方が使える) |
| 0.9.0 | 2026-10-26 | 名称を **SORA — Stack-Oriented Resource Arbiter** にした(旧称 YMK。カーネル本体は `sora`)。起動時の表示(ロゴ、`SORA microkernel`、`SORA shell`、プロンプト `sora> `)、BASIC の名前(`SORA BASIC`)、ディスクの名前、各文書とソースのコメントの名称を改めた。変数・マクロ・ファイルの名前(`-DYMK`、`basic_ymk.h`、`jwp_ymk.h`、`os/user/ymk/`、`YMKROM` など)は変えていない |
| 0.9.1 | 2026-10-26 | 起動時の表示を 80 桁以内にした(`YSD9000_poc: 16-bit CPU, ...` の行がロゴの横で 89 桁あり、HDMI の画面で折り返してロゴが崩れた。ロゴの下の行に移した)。`shutdown`(停止)のとき `SORA: system halted` を表示する(再起動 `reboot` では出さない) |
| 0.10.0 | 2026-10-26 | SORA に独自の版を持たせた: **0.2.0**(起動の表示 `SORA microkernel 0.2.0`。`os/kernel/kernel.fs` の `.sora-ver`)。プロジェクト全体の版(0.1.0、`src/common/version.h`、ソースのヘッダ)とは別。0.1.0 からの変更: IPC とスケジューラのアセンブラ化、タイマ割り込みの高速経路、ブート RAM の修正(1 ポートの RAM)、`jwp` と BASIC の移植、`CON_POLL`、名称 SORA |
| 0.11.0 | 2026-11-28 | **ユーザ空間の使い方を広げた**(SORA の版は 0.2.0 のまま)。YXE ヘッダの word 14(`stack`、これまで未使用)を、**スタックの大きさ(バイト)**としてローダが読む: 0x1000 = 1 ページ、0x2000 = 2 ページ(既定。`ysd-ld -s`)。1 ページのとき、スタックはページ E だけで、**コード + データ + bss の上限が D000 から E000 に上がり**、`sbrk` の上限も E000。`ysd-ld` の既定を 0x2000 に変えた(ヘッダの値が 0x1000 だった古い実行形式は、新しいカーネルでは 1 ページになる。同じイメージのカーネルと実行形式は一緒に作り直す)。BASIC は `-s 0x1000` で作り、プログラム領域 **1800 → 7000 バイト、配列 400 → 1000 個**(MK09 は 7000 バイトと 2000 個)。BASIC の C スタックの使用量はシミュレータで測って最大 約 1.3 KB(式の入れ子は 25 段あたりで `Out of memory`)。実行形式の検査(`exec-valid?`)の上限も同じ値を使う |
| 0.12.0 | 2026-11-28 | **F_NPU**(NPU の窓の権限。`defs.fs` `F_NPU` `NPU_PPN`、`loader.fs` の `map-io`、`ysdos.h`、init の `pm` と最初のタスクに F_NPU、`pm.c` の `sd_policy`)。SORA の版は 0.2.0 のまま。デモ `os/user/digits.c`(`/bin/digits`、重みは `/data/digits.bin`)が NPU を使う。RTL(`ysd_soc.v`)とシミュレータは、NPU のレジスタを FED00〜FED37 にも見せる(別名) |
| 0.13.0 | 2026-11-29 | RAM が 704 KB(176 フレーム。`NPAGES` = $B0)、ROMFS は 0xB0000(フレーム B0-EF) |
| 0.14.0 | 2026-11-30 | **F_GPU**(64。GPU の窓の権限。物理 FED40〜FED7F にあるレジスタの別名のページ = フレーム FE。NPU の窓と同じページなので、F_NPU か F_GPU のプログラムに `map-io` が論理ページ F をマップする。`defs.fs` `F_GPU`、`loader.fs`、`kernel.fs` の最初のタスク、`init.fs` の `pm`、`ysdos.h`、`pm.c` の `sd_policy`)。GPU の BLIT / LIST は物理アドレスの RAM を読むので、信頼できるプログラムだけに与える。デモ `os/user/cube.c`(`/bin/cube`)。SORA の版は 0.2.0 のまま |
| 0.15.0 | 2026-12-02 | **改版**: 「名称」の節を追加(正式名と由来)。起動表示の例を現在のもの(新しいロゴ、SORA 0.2.0、`process server`、704 KB)に。ROMFS の位置(B0000)、sdrv / fs の書込み、DOS モードの RAM 配置(カーネル 00-05、アーカイブ 30-6F)、制限、性能、権限フラグ(F_MEM / F_NPU / F_GPU と `sd_policy`)を現状に合わせた。ロゴの `A` の 4 行目が 1 桁ずれていたのを直した(`kernel.fs`) |
| 0.16.0 | 2026-12-25 | **SORA 0.3.0**: システムコールの表引き、`TRAP #0` の直接の経路、`GETDATA` / `PUTDATA` のアセンブラ化、ページ表の書き込みのループを開く(「性能」の節)。試験 `xcptest` / `xcpsrv`。`make build/disk.img` だけで作ると古い `kernel.map` の入口番地を使うことがあった Makefile の依存を直した |
