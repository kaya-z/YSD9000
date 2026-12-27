# YSD9000 ツールチェーン 使い方マニュアル

**版 1.1(2026-12-26)**。対象: ツール `0.1.0`(`src/common/version.h`)、ブランチ `forth-opt`。
実例はすべて、このマシン上で実際にビルドして `ysd-sim` で動かした結果です。
仕様の詳細は [TOOLCHAIN.md](TOOLCHAIN.md)、呼出規約は [ABI.md](ABI.md)、命令セットは [ISA.md](ISA.md) を見てください。

## 目次
1. [はじめに](#1-はじめに)
2. [Hello World](#2-hello-world)
3. [分割コンパイルとライブラリ](#3-分割コンパイルとライブラリ)
4. [C コンパイラ ysd-cc](#4-c-コンパイラ-ysd-cc)
5. [アセンブラ ysd-as](#5-アセンブラ-ysd-as)
6. [リンカ ysd-ld](#6-リンカ-ysd-ld)
7. [Forth コンパイラ ysd-forth と言語混在](#7-forth-コンパイラ-ysd-forth-と言語混在)
8. [シミュレータ ysd-sim とデバッグ](#8-シミュレータ-ysd-sim-とデバッグ)
9. [OS(SORA)上で動かすプログラム](#9-ossora上で動かすプログラム)
10. [困ったとき](#10-困ったとき)

## 1. はじめに

```bash
make
```

`bin/` にツール、`build/lib/` にライブラリができます。

| ツール | 役割 |
|---|---|
| `ysd-cc` | C コンパイラ |
| `ysd-forth` | Forth コンパイラ |
| `ysd-as` | アセンブラ |
| `ysd-ld` | リンカ |
| `ysd-ar` | 静的ライブラリ作成 |
| `ysd-objdump` | オブジェクトの中身・逆アセンブル表示 |
| `ysd-sim` | シミュレータ |
| `ysd-mkromfs` / `ysd-mkdisk` | SORA 用の ROM / SD カードイメージ作成 |
| `ysd-mkfuzixbin` | FUZIX 実行形式の作成([FUZIX.md](FUZIX.md)) |

`ysd-mkfuzixbin` 以外は `-V` で版を表示します。

流れ:

```
 .c  ── ysd-cc ─┐
 .s  ── ysd-as ─┼─ .o ── ysd-ld ── .hex ── ysd-sim / 実機
 .fs ── ysd-forth┘        ↑
              .a (ysd-ar)┘
```

主なライブラリ(`build/lib/`):

| ファイル | 内容 |
|---|---|
| `crt0_bare.o` | OS なしの起動コード(ベクタ表、`.data` コピー、`.bss` クリア、`main` 呼び出し) |
| `libbare.a` | OS なし用の入出力下請け(UART など) |
| `libc.a` | `stdio` `stdlib` `string` `ctype`、乗除算ヘルパ |
| `crt0_os.o` / `libos.a` | SORA のユーザプログラム用 |

以下の例では、プロジェクト直下を `$R`、次の別名を使います(bash)。

```bash
R=$(pwd)
```
```bash
T=$R/bin; L=$R/build/lib
```

## 2. Hello World

`hello.c`:

```c
#include <stdio.h>
int main(void)
{
    int i;
    printf("Hello, YSD9000!\n");
    for (i = 1; i <= 5; i++)
        printf("%d^2 = %d\n", i, i * i);
    return 0;
}
```

コンパイル → リンク → 実行:

```bash
$T/ysd-cc -c -I $R/lib/include hello.c -o hello.o
```
```bash
$T/ysd-ld -T $R/os/ld/bare.ld -o hello -m hello.map $L/crt0_bare.o hello.o $L/libbare.a $L/libc.a
```
```bash
$T/ysd-sim hello.hex
```

```
Hello, YSD9000!
1^2 = 1
2^2 = 4
3^2 = 9
4^2 = 16
5^2 = 25

--- ysd-sim: 41519 instructions, 171961 clocks (0.042990 s @ 4 MHz), CPI 4.14, 0.966 MIPS
```

(このほか統計が 2 行出ます。`-q` で全部消せます。)

- `-o hello` と指定すると、出力は `hello.hex`(Intel HEX)になります。
- **リンクの順番**: `crt0_bare.o` → 自分のオブジェクト → 自分のライブラリ → `libbare.a` → `libc.a`。
- `main` の戻り値はシミュレータの終了コードになります。

## 3. 分割コンパイルとライブラリ

```c
/* mathu.h */
int gcd(int a, int b);
int lcm(int a, int b);
```
```c
/* gcd.c */
#include "mathu.h"
int gcd(int a, int b)
{
    while (b) { int t = a % b; a = b; b = t; }
    return a;
}
```
```c
/* lcm.c */
#include "mathu.h"
int lcm(int a, int b) { return a / gcd(a, b) * b; }
```
```c
/* app.c */
#include <stdio.h>
#include "mathu.h"
int main(void)
{
    printf("gcd=%d lcm=%d\n", gcd(84, 36), lcm(84, 36));
    return 0;
}
```

```bash
for f in gcd lcm app; do $T/ysd-cc -c -I $R/lib/include $f.c -o $f.o; done
```
```bash
$T/ysd-ar rc libmathu.a gcd.o lcm.o
```
```bash
$T/ysd-ar t libmathu.a
```
```
gcd.o
lcm.o
```
```bash
$T/ysd-ld -T $R/os/ld/bare.ld -o app -m app.map $L/crt0_bare.o app.o libmathu.a $L/libbare.a $L/libc.a
```
```bash
$T/ysd-sim -q app.hex
```
```
gcd=12 lcm=252
```

`-L ディレクトリ` と `-l 名前`(`lib名前.a`)でも指定できます。

```bash
$T/ysd-ld -T $R/os/ld/bare.ld -o app $L/crt0_bare.o app.o -L. -lmathu -L$L -lbare -lc
```

ライブラリを忘れると、こうなります。

```
ysd-ld: error: undefined symbol '_gcd' (referenced from app.o)
ysd-ld: error: undefined symbol '_lcm' (referenced from app.o)
```

C の名前には `_` が付きます(`gcd` → `_gcd`)。

## 4. C コンパイラ ysd-cc

```
ysd-cc [-V] [-S | -c] [-O0|-O1|-O2] [-I dir] [-D name[=val]] [-emit-ir] file.c [-o out]
```

| オプション | 意味 |
|---|---|
| `-c` | オブジェクト(`.o`)まで作る |
| `-S` | アセンブリを出力 |
| `-O0` `-O1` `-O2` | 最適化レベル |
| `-I dir` | ヘッダの検索先 |
| `-D NAME=値` | マクロ定義 |
| `-emit-ir` | 中間表現を標準エラーに出す(最適化前後) |

### 生成コードを見る
```bash
$T/ysd-cc -S -O2 gcd.c -o gcd.s
```
```asm
_gcd:
	mov r2,[sp+4]
	mov r3,[sp+2]
	bra .LF1_100002
.LF1_100001:
	mov r4,r3
	mod r4,r2
	mov r3,r2
	mov r2,r4
.LF1_100002:
	cmp r2,#0
	bne .LF1_100001
	mov r0,r3
.LF1_ret:
	ret
```
引数はスタック渡し(`[sp+2]` が第 1 引数)、戻り値は `r0` です。

最適化の効果は、`hello.c` の `.text` で `-O0` 72 バイト、`-O1` 64 バイト、`-O2` 62 バイトです(`ysd-objdump -n` で確認)。実行時間は `printf` が大半なので、この例ではほぼ変わりません。

### 言語の範囲
- `int` `short` は 16 ビット、`long` は 32 ビット、ポインタは 16 ビット。
- struct / union / enum / 関数ポインタ / 可変長引数は使えます。
- **未対応**: `float`、`long long`、構造体の値渡し、ビットフィールド、C++。
- `printf` の変換: `%d %i %u %x %X %o %p %c %s %%`、フラグ `-` `0`、幅・精度、`l`(`long` は `%ld` `%lu`)。

### ハードウェアを触る・アセンブラを書く
`#include <ysd9000.h>` で I/O レジスタのマクロが使えます。インライン asm は GCC 風です。

```c
#include <stdio.h>
#include <ysd9000.h>
static int bswap(int v)
{
    int r;
    asm("mov %0, %1\n\tswab %0" : "=r"(r) : "r"(v));
    return r;
}
int main(void)
{
    UART_TX = 'A';
    while (!(UART_STAT & 1)) ;
    UART_TX = '\n';
    printf("%x\n", bswap(0x1234));
    return 0;
}
```
出力:
```
A
3412
```

割り込み関数は `__attribute__((interrupt))`、OS を書くための `naked` `section("…")` もあります。C だけで書いたカーネルの例が `tests/kc/kc.c` です。

## 5. アセンブラ ysd-as

```
ysd-as [-V] [-g] [-I dir] [-o out.o] file.s ...   ('-' で標準入力)
```

### C から呼ぶ関数を書く
`swapsum.s`:
```asm
; int sum(int *p, int n)  -- C ABI: p=[sp+2], n=[sp+4], result r0
        .text
        .global _sum
_sum:
        mov   r2, [sp+2]        ; p
        mov   r3, [sp+4]        ; n
        clr   r0
        cmp   r3, #0
        jeq   2f
1:      mov   r1, [r2]+
        add   r0, r1
        dec   r3
        jne   1b
2:      ret
```
`usesum.c`:
```c
#include <stdio.h>
int sum(int *p, int n);
static int tbl[5] = { 10, 20, 30, 40, 50 };
int main(void)
{
    printf("sum=%d\n", sum(tbl, 5));
    return 0;
}
```
```bash
$T/ysd-as -o swapsum.o swapsum.s
```
```bash
$T/ysd-cc -c -I $R/lib/include usesum.c -o usesum.o
```
```bash
$T/ysd-ld -T $R/os/ld/bare.ld -o usesum $L/crt0_bare.o usesum.o swapsum.o $L/libbare.a $L/libc.a
```
```
sum=150
```

**レジスタの約束**: `r2`〜`r7` は自由に使えます。`r8`〜`r14` は使うなら保存して戻します。`r0` は戻り値です。

### libc を使わないプログラム
`bare.s`:
```asm
; UART へ文字列を送り、終了コード 0 で停止(libc なし)
        .section .vectors, "x"
        .word   _start
        .text
        .global _start
_start: mov     r2, #msg
1:      ldb     r0, [r2]+
        cmp     r0, #0
        jeq     3f
2:      ldb     r1, [0xFC84]    ; UART_STAT bit0 = TX ready
        and     r1, #1
        jeq     2b
        stb     r0, [0xFC80]    ; UART_TX
        bra     1b
3:      clr     r0
        stb     r0, [0xFF00]    ; simulator exit
        halt
        .section .rodata
msg:    .asciz  "asm only\n"
```
`bare.ld`:
```
window 0xF0000
entry  _start
place  .vectors at 0x0000
place  .text    after .vectors
place  .rodata  after .text
```
```bash
$T/ysd-as -o bare.o bare.s
```
```bash
$T/ysd-ld -T bare.ld -o bare -m bare.map bare.o
```
```bash
$T/ysd-sim -q bare.hex
```
```
asm only
```

### 主な機能
- ラベル(`.L…` のローカル、`1:` / `1b` `1f` の数字ラベル)、式、前方参照
- 分岐 `Bcc` の短い形/長い形は自動で選択
- `.equ` `.if` `.rept` マクロ `.incbin` `.comm` `.reg 別名,rN`
- セクション `.text .rodata .data .bss`、`.section 名前`、`.global` `.weak` `.extern`
- アドレシング: `Rb` `#imm` `[Rb]` `[Rb+d]` `[Rb]+` `-[Rb]` `[abs]`([ISA.md](ISA.md) §2)

### オブジェクトを調べる
```bash
$T/ysd-objdump swapsum.o
```
```
== swapsum.o
section 0 .text      size=28    align=2 X
  0000: 097B 0002  mov r2,[sp+2]
  0004: 09FB 0004  mov r3,[sp+4]
  0008: 0806       mov r0,#0
  000A: 4986       cmp r3,#0
  000C: A081 0000  jeq 0x0000
  ...
symbols:
    0 .text                    L .text    0000
    1 _sum                     G .text    0000
relocations:
  .text    000E ABS16    .text+26
  .text    0018 ABS16    .text+16
```
(途中と空の `.data` `.bss` は省略。)分岐先が `0x0000` なのはリンク前だからで、`relocations` の値がリンク時に入ります。`-n` で逆アセンブルを省きます。`.a` も指定できます。

## 6. リンカ ysd-ld

```
ysd-ld [-V] [-T script] [-f hex|yxe|bin] [-o out] [-m map] [-e entry] [-Ldir -lname] objs...
```

| オプション | 意味 |
|---|---|
| `-T` | リンカスクリプト |
| `-f` | 出力形式: `hex`(既定)、`yxe`(SORA のユーザ実行形式)、`bin` |
| `-m` | マップファイル(アドレス一覧。プロファイルにも使う) |
| `-e` | 入口シンボル |
| `-s` | YXE のスタックの大きさ(バイト) |

### リンカスクリプト
OS なし用の `os/ld/bare.ld`:
```
window 0xF0000                       # 論理 0 に対応する物理アドレス(ブート ROM)
entry  __reset
place  .vectors at 0x0000
place  .text    after .vectors
place  .rodata  after .text
place  .data    at 0x8000 load-after .rodata   # 実行は RAM、初期値は ROM
place  .bss     after .data
define __stack_top 0xC000
define __heap_limit 0xB000
define __rstack_top 0xBC00
```
`load-after` を付けると、置き場所(LMA、ROM)と実行時の番地(VMA、RAM)が分かれます。`crt0` が起動時に ROM から RAM へコピーします。
各セクションには `__text_start/_end/_size/_load` などのシンボルが自動で定義されます。

### マップの読み方
```
# section .text      vma=0080 lma=F0080 size=3722  code
# section .data      vma=8000 lma=F0F54 size=0     data
0080 T __reset
00C0 T _main
010C T _gcd
```
`T` はコードの番地、`A` はリンカが定義した値です。

## 7. Forth コンパイラ ysd-forth と言語混在

```
ysd-forth [-V] [-c] [-O0|-O1|-O2] [-nohead] [-I dir] [-o out] file.fs ...
```

`hi.fs`:
```forth
include core.fs

CODE (uemit)  mov r0,tos
              mov tos,[sp]+
1:            mov r1,[0xFC84]
              and r1,#1
              jeq 1b
              stb r0,[0xFC80]
              next
END-CODE
: init-io   ['] (uemit) 'emit !  10 base ! ;

: square ( n -- n*n )  dup * ;
: main
    init-io
    ." Hello from Forth" cr
    6 1 do i square . loop cr
    0 ;
```
先に Forth の起動コードを作り(1 回だけ)、コンパイルしてリンクします。
```bash
make build/f_hello.hex
```
```bash
$T/ysd-forth -c -I $R/forth -o hi.o hi.fs
```
```bash
$T/ysd-ld -T $R/os/ld/bare.ld -o hi $R/build/forth/boot_bare.o $R/build/forth/docol.o hi.o
```
```bash
$T/ysd-sim -q hi.hex
```
```
Hello from Forth
1 4 9 16 25 
```
コンパイル時の `warning: word 'bye' referenced but not defined …` は、リンクで解決されるので問題ありません。

- `-O2`(既定)は定数の畳み込み、よく続く語の複合語化、短い語の展開をします。
- `-nohead` は辞書の見出しを省いて小さくします。
- `CODE … END-CODE` / `ASM: … ;ASM` でアセンブラを直接書けます。

### C・アセンブラ・Forth を混ぜる
どれも同じ形式の `.o` なので、そのままリンクできます(`tests/mixed/`)。
```bash
$T/ysd-cc -c -I $R/lib/include $R/tests/mixed/m_main.c -o m.o
```
```bash
$T/ysd-as -o a.o $R/tests/mixed/m_asm.s
```
```bash
$T/ysd-forth -c -I $R/forth -o f.o $R/tests/mixed/m_forth.fs
```
```bash
$T/ysd-ld -T $R/os/ld/bare.ld -o mixed m.o a.o f.o $L/crt0_bare.o $L/libbare.a $L/libc.a
```
```bash
$T/ysd-sim -q mixed.hex
```
```
asm=42 forth=42 callback=50
```

## 8. シミュレータ ysd-sim とデバッグ

```
ysd-sim [options] image.hex
```

| オプション | 意味 |
|---|---|
| `-q` | 統計を出さない |
| `-c N` | N クロックで打ち切る |
| `-t` / `-T N` | 命令トレース(N クロック目から) |
| `-b ADDR` | PC が ADDR(16 進)で停止 |
| `-r` | 終了時にレジスタ表示 |
| `-i FILE` | UART 入力をファイルから |
| `-m MAP -p` | シンボル別プロファイル |
| `-S FILE` | SD カードイメージ |
| `-L ADDR:FILE` | 物理番地にバイナリを置く |

全オプションは `ysd-sim`(引数なし)で表示されます。

### ブレークポイント
マップで番地を調べて指定します。`app.map` の `010C T _gcd` なら:
```bash
$T/ysd-sim -q -r -b 010C app.hex
```
```
break at 010C
PC=010C PSW=0009 [N--C K IE=0] SP=BFF2
r0 =0024 r1 =0F54 r2 =8002 r3 =8002 r4 =0000 ...
```

### 命令トレース
```bash
$T/ysd-sim -t -c 100 app.hex
```
```
        0 K 0080: 0F81 C000 mov sp,#0xC000   | 0000 0000 … ----
        5 K 0084: 0881 0F54 mov r1,#0x0F54   | 0000 0000 … ----
```
列は「クロック、モード(K/U)、番地、命令語、逆アセンブル | r0〜r15 フラグ」です。出力は標準エラーで、大量になるので `-c` や `-T` で絞ります。

### プロファイル
```bash
$T/ysd-sim -m app.map -p app.hex
```
```
--- profile (by symbol, clocks):
  _lcm                               5488 clk   79.5%  1045 insns
  _putchar                            780 clk   11.3%  180 insns
  _gcd                                230 clk    3.3%  42 insns
  ...
```
**注意**: マップに載らない `static` 関数は、直前のシンボルに合算されます。上の `_lcm` には、すぐ後ろにある `printf` 内部の処理が含まれていると考えられます。

### クロック数の意味
クロックは [ISA.md](ISA.md) §9 の見積り表に基づきます。実機の測定値ではありません。実機の時間モデルは `-mem`([MEMTIMING.md](MEMTIMING.md))で指定できます。

## 9. OS(SORA)上で動かすプログラム

`myapp.c`:
```c
#include <stdio.h>
#include "ysdos.h"
int main(void)
{
    printf("myapp: tid=%d ticks=%lu\n", ysd_gettid(), ysd_ticks());
    return 0;
}
```
違いは 3 つです。起動コードは `crt0_os.o`、リンカスクリプトは `os/ld/user.ld`、出力形式は `yxe`。
```bash
$T/ysd-cc -c -I $R/lib/include -I $R/os/include myapp.c -o myapp.o
```
```bash
$T/ysd-ld -T $R/os/ld/user.ld -f yxe -o myapp.yxe -m myapp.map $L/crt0_os.o myapp.o $L/libos.a $L/libc.a
```
SD カードイメージに入れます。
```bash
$T/ysd-mkdisk -o my.img -a /bin/myapp=myapp.yxe
```
カーネルと ROM を作り(1 回だけ)、実行します。
```bash
make build/os/kernel.hex build/rom.bin
```
```bash
$T/ysd-sim -L 0xB0000:$R/build/rom.bin -S my.img $R/build/os/kernel.hex
```
プロンプトで入力します。
```
sora> ls /bin
myapp 4797 
 ok
sora> run /bin/myapp
myapp: tid=9 ticks=46
 ok
sora> shutdown
```
(`tid` と `ticks` の値は実行ごとに変わることがあります。)

自動で流すときは、入力ファイルを作って `-q -F -R 900000 -P 20000 -i in.txt -c 3000000000` を付けます(回帰試験と同じ指定)。

標準の構成を動かすだけなら `make run-os`(ROM から)、`make run-dos`(SD から)です。

### ROM に入れる場合(ysd-mkromfs)
```
ysd-mkromfs [-b PPN] -o rom.bin name=prog.yxe ...
```
- プログラム番号は指定した順です。`init` は番号でサーバを起動するので、順番を変えず、**追加は末尾に**します(`Makefile` の `ROMPROGS`)。
- **大きさの上限に注意**: プログラム ROM は `0xB0000`〜`0xEFFFF`(256 KB)です。超えると `ysd-mkromfs` は `archive too large` のエラーで止まり、ファイルを作りません(`-b` で RAM に置くアーカイブは `0xAFFFF` まで)。今の標準構成は約 252 KB で、余裕はわずかです。新しいプログラムは SD カードに置くのがおすすめです。

## 10. 困ったとき

| 症状 | 原因と対処 |
|---|---|
| `undefined symbol '_xxx'` | オブジェクトかライブラリの指定漏れ。順番は「自分の .o → ライブラリ」 |
| 終了コード 255 で止まる(OS なし) | 未処理の例外か割り込み(`crt0_bare.s` の `__unhandled`)。`-t` で追う |
| `ysd-mkromfs: archive too large` | ROM に入るのは 256 KB まで。プログラムを SD カードに移す(9 章) |
| `cannot start mm` などで SORA が止まる | ROM のプログラム順が標準と違う(9 章) |
| `no such program`(SORA の `run`) | SD カード上のものはパスで指定: `run /bin/myapp` |
| 入力待ちで終わらない | `-c N` で打ち切る。自動入力は `-i` |

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 1.0 | 2026-12-26 | 初版 |
| 1.1 | 2026-12-26 | `ysd-mkromfs` の容量検査の追加を反映 |
