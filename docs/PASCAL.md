# MK09 と SORA の Pascal 使い方(YSD9000_poc)

文書の版 0.2.0。Pascal のプログラムを書いて、コンパイルして、動かす手引き。

- **MK09**(`docs/MK09.md`、1.9 以降): MK09 の上でコンパイルする。システムの中だけで完結する(PC は要らない)。1〜7 節。
- **SORA**(`docs/OS.md`): PC でコンパイルして、SD カードに入れて動かす。**8 節**。言語は MK09 と同じ(5 節)。SORA の上で動くコンパイラはない。

## 1. 最短の手順(3 ステップ)

SD カードイメージに入っている見本 `/dev/hip.pas` で試す。

```
/> cc -o /hip /dev/hip.pas        ← ① コンパイルして /hip を作る(少し時間がかかる)
/> /hip                           ← ② 動かす
Pascal on MK09
   2   3   5   7  11  13  17  19  23  29
10 primes up to 30
fib(15) = 610
```

`cc` が `.pas` という拡張子を見て、Pascal のコンパイラを順に呼ぶ。コンパイル中は何も出ないことがある。エラーがなければプロンプト(`/> `)に戻る。

## 2. 自分のプログラムを作る

### 2.1 ソースを書く
MK09 の上にはエディタがある: **`jwp`**(日本語ワープロ。ふつうの文字ファイルも書ける。使い方は `docs/JWP.md`)。

```
/> jwp /sq.pas                    ← ファイルを開く(なければ新規)。^S で保存、終了は docs/JWP.md
```

```pascal
program sq;
var i: integer;
begin
  for i := 1 to 5 do
    writeln(i, ' squared = ', i * i)
end.
```

短いものは `echo` でも作れる(`>` で新規、`>>` で追記)。**シェルは引用符 `'` を取り除く**ので、文字列を含むプログラムは `jwp` で書く:

```
/> echo program t; > /t.pas
/> echo begin writeln(3:4) end. >> /t.pas
/> cc -o /t /t.pas
/> /t
   3
```

**PC で書いてカードに入れる**こともできる: ソースを `mk09/disk/dev/` に置いて PC で `make -C mk09` を実行すると、`/dev/` に入ったイメージ(`mk09/build/mk09.img`)ができる(見本の `hip.pas` と同じ)。

### 2.2 コンパイルして動かす
```
/> cc -o /sq /sq.pas
/> /sq
1 squared = 1
2 squared = 4
...
```
`-o` の名前が実行ファイルの名前になる(`-o` を省くと `/a`)。ファイル名は 8.3 形式(大文字小文字は区別されない)。`x.pas` と同じ場所に、できたオブジェクト `x.o` が残る(消してよい)。

### 2.3 オプション
| 書き方 | 意味 |
|---|---|
| `cc -o 名前 x.pas` | コンパイルして実行ファイルを作る |
| `cc -c x.pas` | `x.o` まで作る(リンクしない。ほかのファイルと一緒にリンクするとき) |
| `cc -S x.pas` | アセンブラの文章 `x.s` まで作る(中を見たいとき。使い方の 1 行が出るが、`x.s` はできる) |
| `cc -v ...` | 各段の名前を出す(どこで止まったか分かる) |
| `cc -s 2000 -o 名前 x.pas` | プログラムのスタックを 2000 バイトに(既定 800。**深い再帰**で止まるときに増やす) |

C のファイルと混ぜられる: `cc -o /prog /a.pas /b.c`(Pascal の手続きは `_p_名前` という名前で C から呼べる。ふつうは使わなくてよい)。

## 3. 中で何が起きているか
```
x.pas ──pas1──> x.ir ──inl──> x.iro ──cg──> x.s ──as──> x.o ──ld──> 実行ファイル
        Pascal    中間言語   小さい関数を    アセンブラの    機械語    ライブラリと
        の翻訳                展開          文章                      つなぐ
```
各段は独立したプログラム(`/bin/pas1.mx` `inl.mx` `cg.mx` `as.mx` `ld.mx`)で、`cc` が 1 つずつ走らせる。MK09 のプログラムは 60 KB しか使えないので、段の間はファイルでつなぐ。**途中のファイル(`.ir` `.iro`)は消え、`.s` も消える**(`-S` で止めたときだけ `.s` が残る)。オブジェクト `.o` は残る。`inl` と `cg` と `as` と `ld` は C のプログラムのときと同じ。実行時ルーチン(`write` `read` `new` など)は `/lib/libmk.a` に入っていて、使ったものだけがつながる。

## 4. エラーが出たとき

### 4.1 Pascal の文法・型のエラー
`ファイル:行: error: メッセージ` の形で出る(行は目安。1 行ずれることがある)。10 個で打ち切る。

| メッセージ | 意味 |
|---|---|
| `X is not declared` | 宣言していない名前。つづりと、宣言の順序(使う前に宣言する)を見る |
| `begin expected` / `; expected` / `end expected` ... | 文法の間違い。直前の `;` や `end` を見る(`end` の前の `;` は有っても無くてもよい) |
| `assignment: the types do not fit` | 型が合わない(`integer` に `char` を入れた、など)。`ord` / `chr` で変換する |
| `the index is out of range` | 定数の添字が配列の範囲外 |
| `... is a function: use it in an expression` | 関数を文として呼んだ(値を使う式の中で呼ぶ) |
| `the array is too big` | 配列が約 32000 バイトを超える |
| `a constant is needed here` | `const` や配列の範囲には定数式を書く |

### 4.2 `cc` のメッセージ
| 出力 | 意味と対処 |
|---|---|
| `cc: pas1 failed` | Pascal のエラーが上に出ているはず。直す |
| `cc: cannot run pas1 (no memory)` | メモリが足りない。ほかのプログラム(`ps`、`mem` で確認)を止める |
| `pas1: out of memory` | 宣言が多すぎる。プログラムを分けるか宣言を減らす |
| `cc: cg failed` ほか | たいてい前の段の出力が壊れた。`cc -v` でどの段か見て、小さくして再現し、報告する |
| `ld: undefined symbol _p_xxx` | `forward` で宣言した手続きの本体が無い |

### 4.3 動かしたとき
| 症状 | 意味と対処 |
|---|---|
| `/prog: stopped by the system (fault)` | スタックがあふれた(深い再帰)かポインタの誤り。`cc -s 3000` でスタックを増やして試す |
| 数が負になる・おかしい | `integer` は **16 ビット**(−32768..32767)。`x * 1000` などはあふれる。`longint`(32 ビット)を使う |
| 添字を超えて書いて他の変数が変わる | 添字の範囲検査は**定数の添字だけ**。変数の添字は検査しない |

## 5. 言語の早見表

```pascal
program 名前;
const
  max = 100;  nl = 'x';  title = 'text';
type
  color = (red, green, blue);          { 列挙型 }
  idx   = 1..10;                       { 部分範囲 }
  vec   = array[1..10] of integer;     { 配列(array[0..2, 1..3] of ... も可) }
  point = record x, y: integer end;    { レコード }
  link  = ^node;                       { ポインタ }
  node  = record val: integer; next: link end;
var
  i: integer;  c: char;  b: boolean;  big: longint;  v: vec;  p: point;  l: link;

function gcd(a, b: integer): integer;  { 関数: 結果は 関数名 := 値 }
begin
  if b = 0 then gcd := a else gcd := gcd(b, a mod b)
end;

procedure swap(var a, b: integer);     { var: 参照渡し }
var t: integer;
begin t := a; a := b; b := t end;

begin                                  { 本体 }
  ...
end.                                   { 最後はピリオド }
```

| 分類 | 使えるもの |
|---|---|
| 型 | `integer`(16 ビット)`longint`(32 ビット)`char` `boolean` 列挙型 部分範囲 `array` `record` `^`(ポインタ) |
| 文 | `:=` `begin..end` `if..then..else` `while..do` `repeat..until` `for..to/downto..do` `case..of`(ラベルは `1, 2, 5..9:`、`else` か `otherwise`) 手続き呼び出し |
| 演算 | `+ - * div mod` `and or xor not`(整数に使うとビット演算)`= <> < > <= >=` |
| 入出力 | `write` `writeln`(`x:5` で幅、文字列、文字配列、`boolean` は `TRUE` / `FALSE`)`read` `readln`(`integer` `longint` `char`)`eof` `eoln` |
| メモリ | `new(p)` `dispose(p)` `nil`(約 8 KB の領域から取る) |
| 関数 | `abs` `sqr` `odd` `ord` `chr` `succ` `pred` |
| そのほか | `halt` `halt(コード)`、`maxint`、`true` `false`、入れ子の手続き・関数、`forward` |

**ないもの**: `real`(小数)、`set`、`string` 型、`file`、`with`、`goto` / `label`、手続きを引数にすること、配列やレコードを関数の値にすること。文字列は `'...'` の定数を `write` に渡すか、`array[1..n] of char` に入れて使う。大文字小文字は区別しない(識別子は 32 文字まで)。コメントは `{ ... }` と `(* ... *)`。

### 入出力の例
```pascal
program echo;
var a, b: integer;
begin
  write('two numbers: ');
  readln(a, b);
  writeln(a, ' + ', b, ' = ', a + b:6)
end.
```
キーボードの入力は端末から行単位。`read` は先頭の空白と改行を読み飛ばして数を読む。

## 6. PC 側で試す(開発者向け)
PC で全部の段をビルドして動かす手順は `mk09/tests/dev_host_test.py` と `tests/pas/` に例がある(`pas1` を PC 用に `gcc` でコンパイルし、`inl` `cg` を通し、`bin/ysd-as` `bin/ysd-ld` でベアマシン用に作ってシミュレータ `bin/ysd-sim` で走らせる)。実行時ルーチンは `mk09/lib/mk_pasrt.c` `mk_pasnew.c`。テストは次で全部走る:

```
python3 mk09/tests/dev_host_test.py      # PC で作った段で tests/pas の全プログラムを試す
python3 mk09/tests/mk09_test.py          # MK09 の上で cc -o /hip /dev/hip.pas
```

## 7. 制限と注意(要点)
- 段が多いので、大きなプログラムのコンパイルには時間がかかる。
- 入れ子の手続きを持つ手続きは、変数をすべてメモリに置く(レジスタに載らない)ので少し遅い。入れ子 1 段ごとに `pas1` のスタックを約 0.7 KB 使うので、5 段を超える入れ子は避ける。
- 型の検査は粗い。整数同士・文字・真偽値・同じ列挙型・ポインタは区別するが、レコードや配列の代入は大きさと要素の型だけを見る。

## 8. SORA で動かす(PC でコンパイルする)

### 8.1 手順
見本は `os/user/hip.pas`。`os/user/` に置いた `.pas` は、すべて SD カードイメージの `/bin` に入る(Makefile を直さなくてよい)。

1. `os/user/名前.pas` を書く。
2. PC で `make build/disk.img` を実行し、イメージをカードに書く。シミュレータで試すなら `make run-dos`。
3. SORA のシェルで `run 名前`。

```
sora> run hip
Pascal on SORA
   2   3   5   7  11  13  17  19  23  29
10 primes up to 30
fib(15) = 610
 ok
```

コンパイルだけなら `make build/pas/名前.yxe`。エラーは 4.1 節と同じ形で PC の画面に出て、`make` が止まる。`digits` `lm` `ask` `seiyuu` `cube` という名前は使わない(同じ名前のデモがあり、pm が特別な権限を与える)。

### 8.2 中で何が起きているか
```
x.pas ─pas1→ .ir ─inl→ .iro ─cg→ .s ─ysd-as→ .o ─ysd-ld→ build/pas/x.yxe
                                                  ↑ pas_main.o libpas.a libos.a libc.a
```
| 部品 | 元 | 役割 |
|---|---|---|
| `build/pas/host/` の `pas1` `inl` `cg` | `mk09/dev/`(MK09 と同じソース) | `gcc` で PC 用に作ったコンパイラ |
| `libpas.a` | `mk09/lib/mk_pasrt.c` `mk_pasnew.c`(MK09 と同じソース) | 実行時ルーチン(`new` を使わないプログラムには、8 KB の領域は付かない) |
| `pas_main.o` | `os/user/pas_main.c`(SORA だけ) | `main` から Pascal の本体 `mk_main` を呼ぶ。行入力 |

コンパイラ、実行時ルーチン、カーネルのソースは変えていない。

### 8.3 キーボードの入力
SORA のコンソールは押したキーをそのまま渡す(エコーなし、Enter は CR)。実行時ルーチンは LF で終わる行を待つので、間に `pas_main.c` の行入力を置いた。`mk_pasrt.c` を `-Dgetchar=pas_getchar` でコンパイルしてつなぐ。

| キー | 働き |
|---|---|
| Enter(CR、LF、CR LF) | 行の終わり |
| BS、DEL | 1 文字消す |
| ^D(行の先頭) | 入力の終わり(`eof` が真になる) |
| ^C | プログラムを終える(終了コード 130)。**入力を待っているときだけ効く** |

1 行は 80 文字まで。1 バイト文字だけを想定している(漢字は BS で正しく消えない)。

### 8.4 制限
- `real` `set` `string` `file` はない(5 節)。
- スタックは 8 KB(`ysd-ld` の既定。2 ページ)。
- ファイルの読み書きはできない(キーボードと画面だけ)。

### 8.5 試験
`tests/run_tests.sh` の「Pascal programs on SORA」の節が、`hip` と `tests/pas` の `t_basic` `t_nest` `t_proc` `t_read` を SORA の上で走らせ、`tests/pas/*.out` と比べる。`t_*` は `build/disk.img` には入れず、試験用の `build/pas/disk.img`(`make build/pas/disk.img`)の `/bin` に入れる。

## 変更履歴
| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-26 | 初版(最短の手順、ソースの作り方、オプション、エラーの読み方、言語の早見表)。MK09 1.9 |
| 0.2.0 | 2026-12-26 | SORA で動かす手順(8 節): PC でコンパイルして SD カードから `run`。`build/pas`、`os/user/pas_main.c`(行入力)、見本 `os/user/hip.pas`。冒頭に MK09 と SORA の違い |
