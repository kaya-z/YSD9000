# YMK — YSD9000 マイクロカーネル

方針: **機械依存部は HAL(asm、`os/hal/hal.fs` + `boot.s`、約 200 行)に隔離**し、カーネル本体(`os/kernel/*.fs`)は Forth(機械非依存)。ユーザランドは C または Forth。

## 構成
```
os/hal/     hal.fs boot.s          ベクタ表、トラップ/IRQ エントリ、コンテキスト保存/復帰、MMU 操作
os/kernel/  defs mem task ipc syscall loader kernel
os/user/    init console shell (Forth) / hello sieve dhrystone ipc* (C)
```
- **メモリ**: 論理 64KB は 4KB×16 ページ。カーネルは KMAP、タスクごとに UMAP(TCB 内 16 エントリ)。
  ユーザ配置: text 0x1000(ROM を XIP、X のみ)、data/bss は私有 RAM ページ(4KB 境界)、stack ページ D/E(USP=0xF000)、page F は I/O(F_IO 権限のドライバのみ)。
- **タスク**: 最大 8(TCB 128B)、固定優先度 3 段(P_SERVER/NORMAL/LOW)、同優先度はタイムスライス(タイマ 100Hz、3 tick = 30 ms)。ready マスクで O(1) 選択。
- **IPC**(同期ランデブー): `send / recv / call / reply / replyrecv`。メッセージ = 4 ワード(tag,w1,w2,w3 → r2..r5)。
- **割込み**: ユーザドライバ型。`SYS_IRQ_ATTACH` したタスクへ「tid 0(HW)からのメッセージ」として通知し、`SYS_IRQ_DONE` でマスク解除。
- **システムコール**: `trap #0` 1 本(ベクタ 16)。詳細は下の「システムコール仕様」。
- **ローダ**: ROMFS(0x80000、ディレクトリ 'RF')から YXE を読み、アドレス空間を構築して起動。権限フラグ F_IO / F_SPAWN / F_IRQ / F_EXEC(シェルはデータ RWX)。
- **サービス**: console サーバ(UART をユーザモードで駆動、RX リング 256B、CON_PUTC/WRITE/GETC)。init がサーバ起動後 shell を spawn。
- **シェル**: 常駐 Forth 外部インタプリタ。`ps`, `progs`, `run <name>`, 任意の Forth 式/ワード定義。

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
| 12 | SBRK | r1=増分バイト | 呼出し前のブレーク(確保領域の先頭)を返す。ページを割当て UMAP 再ロード。上限 0xD000 を超えると E_NOMEM | – |
| 13 | SETSVC | r1=サービス番号(0–7) | 自分の tid をそのサービスとして登録(0=console, 1=timer) | – |
| 14 | GETSVC | r1=サービス番号 | 登録 tid(名前解決) | – |
| 15 | GETTID | – | 自分の tid | – |
| 16 | DEBUG | r1=文字 | シミュレータのデバッグ出力ポートへ 1 文字 | – |
| 17 | KILL | r1=tid | 他タスクを強制終了(自分は E_INVAL) | F_SPAWN |
| 18 | PS | r1=スロット | r0=状態+256×優先度、r2=プログラム id、r3=flags | – |
| 19 | PROGNAME | r1=プログラム id | ROMFS の名前(8 文字)を r2..r5 に | – |
| 20 | SHUTDOWN | r1=終了コード | システム停止(シミュレータ終了) | F_SPAWN |

エラー値: E_NOTASK −1(存在しない tid/id)、E_DEAD −2(相手が死んでいる)、E_PERM −3、E_NOMEM −4、E_INVAL −5(未定義番号など)。

**設計上のポイント**
- システムコールは IPC(0–4)がほとんど: ファイル/コンソール/タイマ等は全てユーザ空間のサーバへのメッセージ。カーネルはスケジューリング・IPC・メモリ・割込み転送だけ。
- IRQ はメッセージとして届く: 送信元 = HW(tid 0)、tag = `0xF000 + irq 番号`(IRQ1 は `0xF001`)。受信待ちならすぐ配送、そうでなければ保留ビット(`TCB_IRQP`)。
- ディスパッチは `os/kernel/kernel.fs` の `syscall`(`case`)。ホットな番号(REPLYRECV/CALL/SEND/RECV/REPLY/YIELD)を先頭に並べてある。
- ユーザ例外(不正アクセス等)はシステムコールではなくカーネルが報告してタスクを終了(`user-fault`)。
- 新しいシステムコールの追加: `defs.fs` に番号定数 → `syscall` の `case` に 1 行 → `ysdos.h` / `ulib.fs` にラッパ。

## 起動シーケンス
リセット → boot ROM(F0000)→ HAL init(ベクタ/MMU)→ kernel 初期化 → init(prog 0)→ console(prog 1)→ shell(prog 2)。

## ポーティング
1. HAL(`hal.fs`/`boot.s`)のプリミティブ(トラップ/IRQ エントリスタブ、`hal-resume`、`hal-load-umap`、`hal-kmap`、`hal-mmu-on`、`hal-wait`、`hal-halt`、`hal-timer-ack`、`hal-irqmask`、`hal-cycles`、`hal-faddr/fcause`)を新アーキテクチャで再実装。
2. `defs.fs` の定数(TCB レイアウト、ページ数)を調整。
3. カーネル本体(task/ipc/syscall/loader)は変更不要(Forth で記述され、レジスタ操作は `reg!`/`reg@` 経由)。

## 既知の制限: コンソールの連続受信速度
UART 受信は、`RX_READY` が立っている間に届いた文字を捨てる(`PERIPHERALS.md`)。コンソールサーバが RX を読んでクリアするまでの時間は、IRQ → カーネル(Forth)→ 通知 → サーバ(Forth)の経路で、定常時でも約 1 万クロック、シェルの出力(UART 送信 1 文字 4167 クロック)が続いている間は 4 万クロック以上になる。9600 baud の連続受信(4167 クロック間隔)には間に合わないため、実機で長い行を一気に貼り付けると文字が落ちる。人が打つ入力(1 秒に十数文字)では問題ない。
自動テストでは、テストベンチ側フロー制御 `ysd-sim -F`(読まれるまで次の文字を送らない)と、ブート完了待ち `-R`(約 48 万クロック)を使っている。
改善案: HAL に UART 受信の高速 ISR(割込みでバイトを読み、`RX_READY` をクリアしてリングに積む asm)を置き、サーバは通知を受けてリングから取り出す。カーネルのハードウェア依存が増える代わりに、line rate に追従できる。

## 性能
OS 上 Dhrystone ≈ 766 D/s(ベアメタル 966 D/s)。カーネルモードの 〜45% は Forth 内部インタプリタ(`lit`, `exit`, `@`, `+`…)が占有。ホットパス(IPC・スケジューラ)を `CODE` ワード化すればさらに短縮可能。

## テスト
`make test`: カーネル起動/シェル、ユーザ定義ワード、ROMFS 一覧、C プログラム(hello/sieve)、2 クライアント+サーバの IPC ストレス(プリエンプション込み)。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
| 0.1.0 | 2026-10-03 | sim_impl_policy 監査対応(FPGA_MAPPING.md): コンソール連続受信速度の制限を追記 |
