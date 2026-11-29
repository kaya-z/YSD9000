# YFS ファイルシステムと SD カード上のアプリケーション

名称「**SORA — Stack-Oriented Resource Arbiter**  
A microkernel written in direct-threaded Forth, for YSD9000-POC.」  
(旧称 YMK。カーネル本体(HAL を含む)の名称は `sora`。)

SORA は、SD カード(YSD8003 / YSD8003A)に格納したアプリケーションを起動でき、YSD8003A のカードならファイルとディレクトリを作り、書き、消すことができる(YFS 版数 2)。構成は 3 層:

```
 シェル / C アプリ ──IPC──▶ fs サーバ(os/user/fs.c、YFS を解釈) ──IPC──▶ sdrv ブロックドライバ(os/user/sdrv.c、YSD8003) ──▶ SD カード
                                   │ SYS_EXEC(YXE イメージ)
                                   ▼
                                 カーネル(新しいタスクを作る)
```

- **sdrv**(ブロックドライバ、F_IO): `BLK_READ`(LBA の 512 バイトを呼び出し側のバッファへ)、`BLK_WRITE`(呼び出し側のバッファの 512 バイトを LBA へ。YSD8003A のみ、`SD_ID` bit0)、`BLK_INFO`(セクタ数と、w3 = 書込み可否: bit0 書込み機能あり、bit1 書込み禁止)。`SD_STAT` をポーリングし、待つ間は `yield` する(IRQ1 はコンソールサーバが使っているため、割込みは使わない)。サービス `SVC_BLOCK`(2)。
- **fs**(ファイルシステムサーバ、F_SPAWN): YFS を読み書きし、`FS_STAT`/`FS_READ`/`FS_READDIR`/`FS_EXEC`/`FS_INFO` と、書込みの `FS_CREATE`/`FS_WRITE`/`FS_TRUNC`/`FS_UNLINK`/`FS_RENAME`/`FS_STATFS` を提供する。サービス `SVC_FS`(3)。
- init が起動時に console → sdrv → fs → shell の順に起動する(ROMFS モードでも DOS モードでも同じ)。カードが無いときは各要求が `FS_EIO` で失敗するだけで、システムは通常どおり動く。

## YFS(連続割付。版数 1 は読出し専用、版数 2 は書込み可)

512 バイトセクタ。ボリュームは「LBA 0」(データカード)または OS ディスクのブートブロックに記録された位置にある(`docs/OS.md`: `+64` LBA 下位、`+66` LBA 上位、`+68` セクタ数)。
**スーパーブロック**(ボリュームの先頭セクタ、リトルエンディアンのワード):

| オフセット | 内容 |
|---|---|
| +0 | `"YFS1"` |
| +4 | 版数(1) |
| +8 | 総セクタ数(32bit) |
| +12 | ルートディレクトリの開始セクタ(32bit、ボリューム先頭からの相対) |
| +16 | ルートディレクトリのセクタ数(16bit)= ルートの確保セクタ数 |
| +20 | 版数 2: ビットマップの開始セクタ(32bit、ボリューム先頭からの相対) |
| +24 | 版数 2: ビットマップのセクタ数(16bit) |
| +32 | ラベル(NUL 終端、31 文字まで) |

版数 1 は読出し専用(`ysd-mkdisk -f 0`)。版数 2 が書込み可で、現在の `ysd-mkdisk` が作る。版数 1 のボリュームも読める(書込みは `FS_EROFS`)。

**ディレクトリ**: 32 バイトのエントリが連続するセクタに並ぶ(1 セクタ 16 エントリ)。種別 0 のエントリが終端。

| オフセット | 内容 |
|---|---|
| +0 | 名前(16 バイト、NUL 終端、15 文字まで、`/` を含まない、大文字小文字を区別) |
| +16 | 種別(1=ファイル、2=ディレクトリ、0=終端、**3=削除済みの枠**(版数 2。名前は空)) |
| +18 | フラグ(bit0=実行形式 YXE) |
| +20 | 開始セクタ(32bit、ボリューム先頭からの相対) |
| +24 | サイズ(バイト、32bit。ディレクトリはエントリ数(削除済みの枠を含む)× 32) |
| +28 | 予約(`/rom` のエントリではプログラム id) |
| +30 | 版数 2: **確保しているセクタ数**(16bit)。0 のときは `ceil(サイズ/512)`(版数 1、空のファイル) |

ファイルとディレクトリは**連続したセクタ**に置く(`FS_EXEC` と読出しは開始セクタと長さだけで読める)。パスは `/bin/sdhello` のように `/` 区切り(先頭の `/`、連続する `/` は許す。全体で 63 文字まで、名前は 15 文字まで)。

### 版数 2: 空きセクタのビットマップと書込み
- **ビットマップ**: ボリュームの 1 セクタにつき 1 ビット(1 = 使用中)。1 セクタのビットマップが 4096 セクタ(2 MB)ぶん。スーパーブロック、ビットマップ自身、ディレクトリ、ファイルの全てが「使用中」。ボリュームの終わりより後ろのビットは使用中にしておく。
- **割付**: 新しい領域は最初に合う空き(first fit)。**ファイルが大きくなる**ときは、直後のセクタが空いていればそのまま延ばし、空いていなければ(`SLACK` = 8 セクタの余裕をつけて)大きな空きに**コピーして移す**。移したあとで古い領域を空きに戻す。ディレクトリも同じ(1 セクタずつ延ばし、増えたセクタは 0 で埋める)。空きはあっても連続した領域が無ければ `FS_ENOSPC`(断片化)。
- **ファイル**: 書込みの位置は サイズ以下(隙間は作れない。末尾への追記は offset = サイズ)。1 ファイルは 65535 セクタ(約 32 MB)まで。`FS_TRUNC` は小さくするだけで、後ろのセクタは空きに戻る(0 にすると全部戻る)。
- **ディレクトリ**: 消したエントリは種別 3 の枠になり、次に作るときに再利用される。末尾の削除済みの枠は取り除かれ、要らなくなった末尾のセクタは空きに戻る(1 セクタは残す)。ルートはスーパーブロックの +12/+16 を書き換えて延ばす/縮める。
- **書込みの順序**(リセットや電源断のあとでもボリュームが使えるように): 新しい領域を先にビットマップで「使用中」にする → データ → ディレクトリのエントリ → 古い領域を空きに戻す(削除はエントリを先に消して、それから空きに戻す)。途中で切れるとセクタが漏れる(使用中のまま誰のものでもない)ことはあるが、1 つのセクタが 2 つのファイルに渡ることはない。`tests/yfs_check.py` がイメージを検査する(範囲、重なり、ビットマップとの一致)。
- **できないこと**: 時刻、権限、リンク、複数の更新をまとめて一度に行うこと(原子性)、`/rom` への書込み(`FS_EROFS`)、断片化したファイル。書込み禁止のカードと YSD8003(書込み機能なし)は読出し専用(`FS_EROFS`)。

## 作り方(ysd-mkdisk)
```sh
ysd-mkdisk -o data.img -a /bin/sdhello=build/uc/sdhello.yxe -a /etc/motd=motd.txt -d /empty        # データカード(YFS が LBA 0)
ysd-mkdisk -o disk.img -k kernel.bin -m kernel.map -r rom_dos.bin -b 0x40 -a /bin/…=…               # OS ディスク(OS の後ろに YFS)
```
`-a /パス=ホストファイル`(途中のディレクトリは自動で作られる)、`-d /ディレクトリ`、**`-f セクタ数`**(版数 2 の空き領域をボリュームの終わりに付ける。既定 2048 = 1 MB。`-f 0` は空き無しの版数 1(読出し専用))。ホストファイルの先頭が `YX` ならフラグの bit0 を立てる。`make build/disk.img` / `make build/data.img` が既定のテスト用カードを作る(`SDFILES`)。

## アプリケーションの起動
- シェル: `run <名前>` は(プロセスサーバ pm が)ROM(ROMFS)にあればそれを、無ければ SD カードの `/bin/<名前>` を起動する(`docs/PM.md`)。`run /パス` は SD カードのそのパスを起動する。`ls [/パス]`、`cat <パス>` も使える。`ps` では SD から起動したタスクは `(sd)` と表示される。
- C から: `ysd_fs_exec("/bin/sdhello", 1)`(戻り値は tid)。そのほか `ysd_fs_stat`/`ysd_fs_read`/`ysd_fs_readdir`/`ysd_fs_info`(`lib/os_fs.c`、`os/include/ysdos.h`)。
- 実行形式は `ysd-ld -f yxe` が作る YXE をそのまま置く(`os/ld/user.ld`)。fs サーバがファイル全体を自分のヒープに読み、`SYS_EXEC` でカーネルに渡す。カーネルはヘッダとサイズを検証し、**専用の RAM フレームにテキストとデータをコピー**して(ROMFS のように ROM を直接実行はしない)新しいタスクを作る。タスクが終了すると、フレームは全て返される(回帰テストで 60 回連続起動して確認)。
- **権限**: SD から起動したプログラムの flags は 0(I/O ページ、SPAWN、IRQ 等の権限なし)。`/bin/sdpriv` がカーネルの拒否を確認する。
- 制限: 実行形式は 28 KB(0x7000)まで(テキスト + データがユーザ空間 0x1000〜0xD000 に収まること)/ ファイル名 15 文字・パス 63 文字 / 書込みは版数 2 の YSD8003A のみ(上の「版数 2」)/ `cat` は 64 KB まで / `FS_READ` は 1 回 32 KB まで。

## 新しいシステムコール(カーネル)
| # | 名前 | 入力 | 動作 | 権限 |
|---|---|---|---|---|
| 21 | SYS_EXEC | r1=イメージのアドレス(偶数)、r2=flags、r3=優先度、r4=長さ、r5=タグ | 呼び出し側のメモリにある YXE イメージから新しいタスクを作る。tid / エラー(`E_INVAL` 不正なイメージ、`E_NOMEM`) | F_SPAWN(flags は自分の部分集合) |
| 22 | SYS_PUTDATA | r1=相手 tid、r2=相手のアドレス、r3=自分のアドレス、r4=長さ | 自分のメモリを、**自分への CALL で待っている**相手のメモリへコピー。長さ / `E_PERM`(相手が待っていない)/ `E_INVAL`(範囲がマップされていない、書込み不可) | なし |
| 23 | SYS_GETDATA | 同じ | 相手のメモリを自分のメモリへコピー | なし |

PUTDATA/GETDATA は、サーバがクライアントの要求・パス・データを受け渡す「長いメッセージ」の仕組み(IPC メッセージは 4 ワードしかない)。コピーできるのは、相手が自分に対して CALL している間だけで、両側の全ページが有効(書込み先は書込み可)であることをカーネルが確認する。

## fs サーバのプロトコル
要求は `tag = 操作`、`w1 = クライアントのメモリにある fs_req_t(12 バイト: path、off_lo、off_hi、buf、len、arg)のアドレス`。サーバは GETDATA で要求とパスを取り、結果を PUTDATA で `buf` へ書く。応答の `tag` が状態(0 以上が成功、負がエラー)。

| 操作 | 内容 | 応答 |
|---|---|---|
| FS_STAT=1 | path の情報 | w1/w2=サイズ、w3=種別 |
| FS_READ=2 | path の offset から len バイトを buf へ | 読んだバイト数(EOF で 0、1 回 32 KB まで) |
| FS_READDIR=3 | ディレクトリ path の arg 番目のエントリ(32 バイト)を buf へ | 0 / 1(終端) |
| FS_EXEC=4 | path を起動(arg=優先度 1 か 2) | tid |
| FS_INFO=5 | ボリュームの総セクタ数 | w1/w2 |
| FS_PROG=6 | プログラム名(または `/rom/名前`)から ROM プログラム id を引く | tag=id、無ければ `FS_ENOENT` |
| FS_CREATE=7 | path に新しい空のファイル(arg=1)かディレクトリ(arg=2)を作る | 0 / `FS_EEXIST` |
| FS_WRITE=8 | 既存のファイル path の offset(≦サイズ)から len バイトを buf から書く(1 回 32 KB まで) | 書いたバイト数 |
| FS_TRUNC=9 | ファイル path を offset(≦サイズ)の大きさにする | 0 |
| FS_UNLINK=10 | ファイル、または空のディレクトリを消す | 0 / `FS_ENOTEMPTY` |
| FS_RENAME=11 | path を buf の文字列(クライアントのメモリの NUL 終端の文字列)へ移す。ファイルもディレクトリも。ディレクトリを自分の下へは移せない | 0 / `FS_EEXIST` / `FS_EINVAL` |
| FS_STATFS=12 | buf に 6 ワード: 総セクタ数(下位、上位)、空きセクタ数(下位、上位)、フラグ(bit0 書込み可)、版数 | 0 |

エラー: `FS_ENOENT -10`、`FS_ENOTDIR -11`、`FS_EIO -12`(カード無し/読出し・書込みエラー)、`FS_ENOFS -13`(YFS ボリュームが無い)、`FS_EBIG -14`、`FS_EEXIST -15`、`FS_ENOSPC -16`(空きが無い、または連続した空きが足りない)、`FS_EROFS -17`(版数 1、YSD8003、書込み禁止のカード、`/rom`)、`FS_ENOTEMPTY -18`、`FS_EINVAL -19`(offset がサイズより後ろ、名前が不正、`.` `..`、自分の下への移動)、不正なポインタ等は `-5`、カーネルが拒否した exec はその値(`-5` など)。

C からは `ysd_fs_create` / `ysd_fs_write` / `ysd_fs_trunc` / `ysd_fs_unlink` / `ysd_fs_rename` / `ysd_fs_statfs`(`lib/os_fs.c`)。

## シェルのコマンド(SORA)
`ls [dir]` `cat <file>` `cd [dir]` `pwd` `mkdir <dir>` `rmdir <dir>` `rm <file>` `mv <from> <to>` `cp <from> <to>` `write <file> <text>`(置き換え)`append <file> <text>`(末尾に追加。どちらも行末に改行)`df`(総セクタ、空きセクタ、書込み可否)。
- **カレントディレクトリはシェルが持つ**(fs サーバは持たない)。`cd` は存在とディレクトリであることを確かめてから変える。相対パス、`.`、`..` はシェルが絶対パスに直してから fs サーバに渡す(`ls`、`cat`、`mkdir`、`rm`、`cp`、`mv`、`write`、`run <相対パス>` など)。`run <名前>`(`/` を含まない)は今までどおり ROM のプログラム、無ければ `/bin/<名前>`。`cd` だけならルート。
- `mv`、`cp` の行き先がディレクトリなら、その下に元の名前で置く。
- 入力は 1 行 80 文字まで(`write` / `append` の文章を含む)。パスは 63 文字まで。
- 書込みは YSD8003A のカードに対してだけ(シミュレータは `ysd-sim -sd 8003a`。`make run-dos` は付けてある。`-sdw` を付けると変更がイメージファイルに残る)。実機のカード(Tang Nano 9K)は YSD8003A なので書ける。**実機では本当にカードに書く**ので、大事なカードで試さないこと。

## ROM のプログラム一覧(`/rom`)
プログラムアーカイブ(ROM、または DOS モードで SD から RAM に読み込んだもの)は、fs サーバが**仮想ディレクトリ `/rom`**として公開する。**カードが無くても使える**(`/rom` の処理はカードの読出しより前に行う)。アーカイブのディレクトリを解析するのは fs サーバで、カーネルは生のバイト列を渡すだけ(`SYS_ROMREAD`)。
- `ls /rom`(シェルの `progs` も同じ内容): アーカイブの順にプログラムが並ぶ。エントリの `rsv0` がプログラム id。
- `FS_STAT /rom/hello`(種別=ファイル、サイズ=イメージのバイト数)、`FS_READDIR /rom`、**`FS_PROG`**(プログラム名または `/rom/名前` → プログラム id。`ysd_fs_prog`、`ysd_findprog`)。
- `FS_EXEC /rom/hello` / `run /rom/hello`: fs サーバが `SYS_SPAWN`(権限なしの flags 0)で起動する。プロセスサーバ(`run hello`)は、名前を `FS_PROG` で id に直し、**自分の権限表の flags**で起動する。
- ROM のプログラムイメージはファイルとしては読めない(`FS_READ` は `FS_EIO`)。`ls /` にはカードのルートだけが出る(`/rom` は載らないが、パスで使える)。

## 手順: 自分のアプリを SD カードに入れて実行する

### A. Makefile を使う(いちばん簡単)
1. アプリを書く。C なら `os/user/myapp.c`(`os/user/sdhello.c` が見本。`#include <stdio.h>` と `"ysdos.h"` が使える)。
2. `Makefile` の `SDFILES` と `SDDEPS` に 1 つずつ足す:
   ```make
   SDFILES = … -a /bin/myapp=$(BUILD)/uc/myapp.yxe
   SDDEPS  = … $(BUILD)/uc/myapp.yxe
   ```
   (`os/user/*.c` から `build/uc/*.yxe` を作る規則は既にあるので、ほかの記述は要らない。)
3. `make run-dos`(カードイメージ `build/disk.img` が作り直され、DOS モードで起動する)。
4. シェルで `ls /bin`、`run myapp`。

### B. 手でコマンドを実行する(Makefile を触らない場合。この手順で動作確認済み)
```sh
make                                                         # ツール、ライブラリ、カーネルを作っておく
bin/ysd-cc -c -O1 -I lib/include -I os/include myapp.c -o myapp.o
bin/ysd-ld -T os/ld/user.ld -f yxe -o myapp.yxe build/lib/crt0_os.o myapp.o build/lib/libos.a build/lib/libc.a
make build/os/kernel.bin build/rom_dos.bin                   # DOS モード用のカーネルとプログラムアーカイブ
bin/ysd-mkdisk -o my.img -k build/os/kernel.bin -m build/os/kernel.map -r build/rom_dos.bin -b 0x40 \
               -a /bin/myapp=myapp.yxe -a /etc/motd=motd.txt
bin/ysd-sim -S my.img build/os/kernel.hex                    # 起動(UART は標準入出力)
```
起動後、シェルで `ls /bin`、`run myapp`。Forth で書いたアプリも、`make build/u/名前.yxe`(`os/user/名前.fs`)で作った YXE をそのまま `-a /bin/名前=…` で入れられる。

### C. OS を持たないデータカード(ROMFS モードでも使える)
`-k/-m/-r` を付けずに `-a` だけを指定すると、YFS が LBA 0 から始まるカードになる。ROMFS モード(`make run-os` 相当)で `-S data.img` を付けて起動すれば、同じ `ls` / `cat` / `run` が使える。
```sh
bin/ysd-mkdisk -o data.img -a /bin/myapp=myapp.yxe
bin/ysd-sim -L 0xB0000:build/rom.bin -S data.img build/os/kernel.hex
```

### 注意
- `run 名前` は **ROM のプログラム(`progs` の一覧)を先に探し**、無ければカードの `/bin/名前` を探す。ROM に同名があるときは `run /bin/名前` と書く(例: ROM にも `hello` と `sieve` がある)。ROM のアーカイブには `dhrystone` が `dhry` という名前で入っている(名前は 8 文字まで)。
- DOS モードで ROM 側のプログラム(`progs` の一覧)は、起動時に SD カードから RAM へ読み込んだアーカイブにあり、`run` のたびに SD を読むわけではない。`/bin` のアプリは `run` のたびに SD から読む。
- 実行形式は `ysd-ld -f yxe` が作る YXE(先頭が `YX`)であること。そうでないファイル(テキストなど)を `run` すると、カーネルが拒否して `no such program` と表示される。28 KB まで。
- カードのアプリの flags は 0 なので、I/O の直接アクセスや SPAWN はできない(コンソール・ファイルシステムは IPC で使える)。

## 標準のテスト用カード(`make build/disk.img` / `make build/data.img`)の内容
| パス | 内容 |
|---|---|
| `/bin/sdhello` | SD 上のアプリの見本。メッセージを表示し、`/etc/motd` を読んで表示する |
| `/bin/sdnop` | 何もしないアプリ(60 回連続起動して、フレームが返ることの確認用) |
| `/bin/sdpriv` | 権限の確認用(SPAWN/KILL などがカーネルに拒否されることを確かめる) |
| `/bin/sieve`、`/bin/hello` | ROM 側と同じバイナリ(`run /bin/sieve` のようにカード側を起動できる) |
| `/bin/bad` | 実行形式ではないテキスト(「実行形式でないものは拒否される」ことの確認用。実用のカードでは外してよい) |
| `/etc/motd` | テキストファイル |
| `/data/pat.bin` | 3072 バイトの検証用パターン(`fstest` が使う) |
| `/empty` | 空のディレクトリ |

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(YFS、sdrv/fs サーバ、SYS_EXEC/PUTDATA/GETDATA) |
| 0.1.0 | 2026-10-03 | 「自分のアプリを SD カードに入れて実行する」手順と標準カードの内容を追記 |
| 0.1.0 | 2026-10-04 | run は pm 経由、アーカイブ位置 0x40 |
| 0.1.0 | 2026-10-04 | /rom(ROM のプログラム一覧)、FS_PROG |
| 0.2.0 | 2026-10-18 | YFS 版数 2: 空きセクタのビットマップ、書込み(`FS_CREATE`/`FS_WRITE`/`FS_TRUNC`/`FS_UNLINK`/`FS_RENAME`/`FS_STATFS`)、sdrv の `BLK_WRITE`、`ysd-mkdisk -f`、シェルの `cd` `pwd` `mkdir` `rmdir` `rm` `mv` `cp` `write` `append` `df`、DOS モードのアーカイブ位置 0x30、検査 `tests/yfs_check.py`、試験 `fswtest` |
