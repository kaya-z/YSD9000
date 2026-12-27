# ツールチェーン

全ツールは `bin/` に生成されます(`make`)。ファイル形式: オブジェクト `YOF1`、アーカイブ `YAR1`、ユーザ実行形式 `YXE`、ROM イメージ Intel HEX(type 04 で 20bit アドレス)/ bin。

全ツールは `-V` でバージョン(`<tool> 0.1.0 (日付)`)を表示します。版数は `src/common/version.h` の `YSD_VERSION` が唯一の定義です。

### バージョン管理の運用
- 各ソース/スクリプト/Makefile/リンカスクリプトの先頭に `Version / Date / History` ブロックがあります。変更したファイルは版・日付・履歴を更新します。
- 文書(README と docs/*.md)は末尾の「変更履歴」表を更新します。
- 出荷時は `version.h` の `YSD_VERSION` / `YSD_VERSION_DATE` を上げ、`tests/run_tests.sh` の整合チェック(全ヘッダ版 = version.h)を通します。

## ysd-as — アセンブラ
`ysd-as [-I dir] [-o out.o] file.s`
- ラベル(ローカル `.L`/数字ラベル含む)、式、前方参照、`Bcc` の短/長自動緩和、マクロ、`.rept`、`.if`、`.equ`、`.comm`、`.incbin`、`.reg 別名,rN`。
- セクション `.text .rodata .data .bss` + 任意名(`.section name`)。`.global`/`.weak` /`.extern`。
- アドレシング: `Rb` `#imm` `[Rb]` `[Rb+d]` `[Rb]+` `-[Rb]` `[abs]`(ISA.md §2)。`mov [mem],reg` は `st` の別名。
- **インラインアセンブラ**: C の `asm("…" : outs : ins)`(GCC 風、制約 `r`/`m`/`i`)は cc が同じバックエンドで展開。Forth では `CODE … END-CODE` と `ASM: … ;ASM`。

## ysd-ld — リンカ
`ysd-ld [-T script] [-f hex|yxe|bin] [-o out] [-m map] [-e entry] objs/archives…`
- 分割コンパイル: YOF の再配置(abs16 / rel16 / 分岐)、COMMON、弱シンボル、アーカイブは未解決が無くなるまで繰返し取り込み。
- **他言語混在**: C / asm / Forth の .o は同一形式なので単純にリンク可(`tests/mixed/`)。
- リンカスクリプト:
  ```
  window 0xF0000              # 論理 0 に対応する物理ベース
  entry  _start
  define __stack_top 0xF000
  place .text at 0x0080 load 0xF0080     # VMA と LMA(ROM)を分離
  place .data after .rodata load-after .rodata
  place .bss  after .data align 2
  ```
- 自動定義: `__<sec>_start/_end/_size/_load`(`_load` は window 相対)と C 用の `___<sec>_…`。
- `-m` のマップはシミュレータのプロファイル(`-p`)で使います。

## ysd-sim — シミュレータ
`ysd-sim [opts] image.hex`(`-mem FILE` でメモリサイクルのパラメータを読み、実装のメモリサイクルのレベルで動く。Tang Nano 9K は `fpga/timing/tn9k.tim`、20K は `tn20k.tim`: `docs/MEMTIMING.md`)— CPU + MMU + YSD8001/8002/8004(`ref/` の RTL と同一の振る舞い)をクロック精度(命令ごとの `2×バスサイクル+E`)で実行。
主なオプション: `-q` 統計なし、`-c N` 打切り、`-t/-T` トレース、`-b ADDR` ブレーク、`-r` レジスタ、`-i FILE` UART 入力、`-P CLK` 受信文字間隔、
`-L ADDR:FILE` 物理 ROM 読込、`-S FILE` SD カードイメージ(YSD8003)、`-fifo both|rx|tx|none` UART の FIFO(既定 both = RX・TX とも 16 段。`none` = v0.4 の 1 バイトバッファ)、`-F` UART 入力のテストベンチ側フロー制御(FIFO なしでは `RX_READY=0`、FIFO ありでは満杯でなくなるのを待ってから次の文字を送る。既定は RTL どおり、未読の間に来た文字は捨てる)、`-I BYTE` 電源投入時の RAM・レジスタ・ページマップを 0 ではなく BYTE で埋める(リセット状態への依存を検出)、`-m map -p/-pk/-pu` シンボル別プロファイル(全体/カーネル/ユーザ)、`-D RUNS` Dhrystone 回数。
終了時に総クロック・命令数・カーネルモード占有率・Dhrystone 結果(YSD8002 `SW_START/STOP/SW_RUNS/SCORE`)を stderr へ。シミュレータ制御ポート FFF00(終了)/FFF02(デバッグ文字)。

### サイクルモデルと性能値の位置づけ
シミュレータのクロック数は `ISA.md` §9 の**見積りサイクル表**に基づく(RTL とのサイクル一致は保証しない)。Dhrystones/s や DMIPS も見積りモデル上の値で、RTL 実測値ではない。検証は完走 + 論理結果の一致で行う。

### Dhrystone の測り方
`bench/dhrystone.c` はタイマ SW レジスタ(`SW_RUNS` に回数、`TCR` の `SW_START`/`SW_STOP`)で計測区間を指定し、シミュレータが `Dhrystones/s` と DMIPS(÷1757)を出力します。OS 上では `-DOS_USER` で `ysd_cycles()`(CYCLO/CYCHI SR)を使用。

## ysd-cc — C コンパイラ
`ysd-cc [-S|-c] [-O0|-O1|-O2] [-I dir] [-D n[=v]] file.c [-o out]`

パイプライン: **cpp(マクロ/#if/#include) → lex/parse(AST、型検査) → irgen(IR) → opt → regalloc → cg(asm) → ysd-as**

- 隣接する文字列リテラルは連結される(初期化子でも)。`#include <...>` は `-I` の後に組み込みの `lib/include` を探す。
- 型: char/short/int(16bit)/long(32bit、irgen で 16bit 対に展開、`___mulsi3` 等のヘルパ)/ポインタ(16bit)/配列/struct/union/enum/関数ポインタ/可変長引数。
- **IR**(`src/cc/ir.h`): 関数ごとの基本ブロック列、三番地コード、無限個の 16bit 仮想レジスタ。命令: MOV/ADD/SUB/…/LOAD/STORE/ADDR/CALL/RET/BR/CBR など。メモリ変数は名前付きスロット。
- **最適化パス**(`opt.c`、`-O2` は `opt2.c` と `inline.c`): `-O0` は最適化なし、`-O1` は CFG 整理 → ブロック内 定数/コピー伝播・畳み込み・強度削減(2 のべき乗の乗除→シフト)・アドレス折畳み([Rb+d])→ DCE → レジスタ合体。
- **-O2**: `-O1` に次を足す(IR は SSA ではない。1 回しか定義されない vreg は SSA の値のように扱い、変数は版番号で追う)。
  - `mulk`: 定数の乗算をシフトと加減算に(符号付き桁表現。MUL は 11 クロックと定数のレジスタが要る。5 命令まで)。
  - `cse`: 拡張基本ブロック(条件分岐の fall-through を越える)の共通部分式と冗長ロード。ストア・呼び出し・asm でメモリの値を殺す(アドレスを取られていないフレームスロットはポインタ書込みや呼び出しの影響を受けない。同じベースで重ならない書込みは殺さない)。ワードのストアは直後のロードの値になる(即値のストアも)。volatile は対象外。
  - `addrfuse`: `a[i]` → `[Rindex+_a]`(ベースアドレスの `mov` と `add` が要らない)。
  - `licm`: ループ不変式の移動(支配木から自然ループを求め、前ヘッダへ。移すのは副作用が無くトラップしない演算と、ループが書き換えない大域/フレームのロードだけ。DIV/MOD とポインタ経由のロードは移さない。1 ループで 3〜5 個まで: レジスタを使い切らないため)。
  - `memfuse`(段階 2): 1 度だけ使うワードのロードを ADD/SUB/AND/OR/XOR と比較の右オペランドのメモリ参照に(`sub r3,[_g]`)。
  - `postinc`(段階 2): `*p++` を ISA の `[Rb]+` に(コピーと加算が要らない)。
  - インライン展開(`inline.c`): 翻訳単位の関数をためてから最適化し、小さい関数(呼び出しより大きくならないもの)と、1 回しか呼ばれない static 関数を呼び出し側へコピーする。参照されなくなった static 関数は出力しない。パラメータは読むだけの関数だけ、asm・割込み・naked・再帰は対象外。
  段階 1(IR の書換え)の後でインライン展開し、段階 2(メモリオペランドと `[Rb]+`)は最後。結果: Dhrystone 967 → 1277 Dhrystones/s(+32%)、ループと配列のベンチマークで 約 1.47 倍、コードは同じかやや小さい。`tests/c/t_opt2.c` が各パスの意味(エイリアス、ループ不変式、`[Rb]+` の形)を `-O0`/`-O1`/`-O2` で確かめ、全 OS(SORA、FUZIX、MK09)を `-O2` でビルドして全テストが通ることを確認してある(`OPT=-O2 make test`)。既定は `-O2`(`Makefile` の `OPT`、`mk09/Makefile` の `OPT`。FUZIX も `OPT`)。`OPT=-O1 make ...` で従来の `-O1`。
  その後の追加(2026-12-24、`cg.c`): インライン展開で呼び出しが無くなった関数は、引数領域を確保しない(不要な `sub sp` / `add sp` を出さない)。`MUL` `DIV` `MOD` 類は、できる場合は `r0` を経由せず出力先レジスタで計算する。Dhrystone 100 回は ISA モデルで 250,523 → 248,423 クロック。
- レジスタ割付: 線形走査、r2–r7 caller-saved / r8–r14 callee-saved(ABI.md)。
- OS をフリースタンディングで書くための機能: `__attribute__((interrupt))`(RETI/全保存)、`naked`、`section("…")`、`asm()`、`volatile`、`static inline`。例: `tests/c/t_osc.c`(C で書いたミニ OS: 割込み+asm コンテキストスイッチ)。

### C だけで OS を書く(フリースタンディング)
`tests/kc/kc.c`(+ リンカスクリプト `kc.ld`)は、**libc・crt0・別 .s ファイルを一切使わず 1 つの C ソースだけ**で書いたプリエンプティブな保護モードカーネルです(`make test` で毎回検証)。
- ベクタ表: `const vec_t vectors[64] __attribute__((section(".vectors"))) = { reset, xs_trap, … }`
- リセット: `__attribute__((naked))` の関数 + asm() でスタック設定 → C の `kmain`。`.data` コピー/`.bss` クリアも C で記述(`__data_start` 等はリンカが定義)
- 例外/IRQ/TRAP の入口(`pushm` でフレーム保存 → C の `kernel_event(cause, frame)` → 返り値のフレームを `popm; reti`)はファイルスコープ `asm()` 十数行
- MMU(`mapw`/`mtsr mmuctl`)、USP 設定、特殊レジスタ参照は `asm volatile("…" : : "r"(v))`
- ユーザモードタスクは同じ C ファイル内で `__attribute__((section(".utext")))` により独立ページに配置。sleep/yield/exit/getpid(TRAP)、タイマ割込みによるプリエンプション、メモリ保護違反・特権命令違反でのタスク強制終了、ラウンドロビンを検証。
C コンパイラ側で OS 記述に必要な機能: `interrupt` / `naked` / `section` 属性、ファイルスコープ・インライン asm、`volatile`、関数ポインタ定数テーブルの静的初期化、フリースタンディング(標準ヘッダ不要)。

## ysd-forth — Forth コンパイラ(Force コンパイラ)
`ysd-forth [-c] [-O0|-O1|-O2] [-nohead] [-I dir] [-o out] file.fs…` — Forth ソースを **DTC アセンブリ**へ翻訳(`-c` で .o まで)。
- コロン定義はスレッデッドコード(`call __docol` + ワード列)、`NEXT = jmp [ip]+`(7 クロック)。
- `CODE name … END-CODE` / `ASM: … ;ASM` でアセンブラを直接記述。`{word}` はそのワードのラベルに展開。
- `CONSTANT` は `.equ k_<name>` も出力 → asm からも参照可能。`[IF] [ELSE] [THEN]`、`[ DEBUG ]`、`IMMEDIATE`、`DO/LOOP/+LOOP/LEAVE/UNLOOP`、`BEGIN/WHILE(複数)/REPEAT/UNTIL/AGAIN`、`CASE/OF`、文字列 `."`(`(.")` / `(s")` プリミティブ)、`VARIABLE`、`CREATE`。
- ヘッダ生成(`[link][flags|len][name]`)で常駐の外部インタプリタ(`forth/outer.fs`)が実行時にワードを検索/コンパイル可能(SORA のシェルが使用)。`-nohead` で省サイズ。
- レジスタ: データスタック=sp(r15)、rp=r14、ip=r13、w=r12、tos=r11。
- **最適化**(ソースは普通の Forth のまま。定義の本体を `;` まで溜めて、書き出す前に直す):
  - `-O0`: ソースの 1 語が 1 セル。
  - `-O1`: 定数の畳み込み(`5 3 +`、`x 0 +` など)と、よく続く語の列を **1 語の複合語**に置き換える: `n +`、`n and`、`n or`、`n =`、`変数 @`、`変数 !`、`n + @`、`n + c@`、`n + !`、`2* +`、`0= if`、`= if`、`n = if`、`n and if`。複合語は `forth/prims.fs` の `(~…)` という名前の CODE 語で、その語があるときだけ使う。辞書には載らない。分岐の飛び先をまたぐ置き換えはしない。
  - `-O2`(既定): さらに、短いコロン定義(最適化後に 3 セル以下、分岐・リターンスタック・文字列なし)の呼び出しを本体に展開する。
  - 新しい複合語を足すときは、`prims.fs` に CODE 語、`forth.c` の `reduce()` に規則、`tests/forth/opt.fs` に使用例を加える(回帰試験は、3 段階の出力が同じことと、全部の複合語が使われたことを確かめる)。

## その他
- `ysd-mkfuzixbin` — FUZIX 実行形式のヘッダ付け(`docs/FUZIX.md`)。
- `ysd-ar` — `ysd-ar rc lib.a a.o b.o`(libc 等)。`ysd-objdump` — オブジェクト/シンボルダンプ(逆アセンブラ共有)。`ysd-mkromfs [-b PPN] -o rom.bin name=file.yxe …` — SORA の ROMFS 作成(`-b`: アーカイブを置く物理フレーム。既定 0x80=プログラム ROM)。`ysd-mkdisk -o disk.img -k kernel.bin -m kernel.map -r romfs.bin -b PPN` — SD カードイメージ(ブートブロック + カーネル + プログラムアーカイブ)の作成。`-a /パス=ホストファイル`/`-d /ディレクトリ` は YFS ボリューム(`docs/FS.md`)を追加(OS 無しなら LBA 0 のデータカード)。`-f セクタ数` はボリュームの終わりに付ける空き領域(既定 2048 = 1 MB。YFS 版数 2 で書込み可。`-f 0` は読出し専用の版数 1)。`-p N`/`-z N` はテスト用のパターン/ゼロディスク(OS 無し)。`make run-dos` で SD から起動。

## 拡張・移植のロードマップ
float(ソフト浮動小数)/ long long / 構造体値渡し / ビットフィールド / C++ は未対応。RTL 実装は `docs/ISA.md` §10 と `ref/` の周辺 RTL を再利用可能。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
| 0.1.0 | 2026-10-03 | sim_impl_policy 監査対応(FPGA_MAPPING.md): シミュレータの -F/-I オプション、サイクルモデルの位置づけ |
| 0.1.0 | 2026-10-03 | SD カード対応(YSD8003): ysd-mkdisk、ysd-mkromfs -b、ysd-sim -S を追加 |
| 0.1.0 | 2026-10-03 | SD カード上のアプリ起動(YFS): ysd-mkdisk -a/-d |
| 0.1.0 | 2026-10-04 | ysd-sim -fifo |
| 0.1.0 | 2026-10-09 | ysd-cc: 隣接する文字列リテラルの連結、-I の探索順。ysd-mkfuzixbin(FUZIX の移植) |
| 0.2.0 | 2026-10-18 | ysd-cc: `-O2`(定数乗算、CSE、`[Rb+sym]`、ループ不変式、メモリオペランド、`[Rb]+`、インライン展開)。`tests/c/t_opt2.c`。Dhrystone +32% |
| 0.3.0 | 2026-10-18 | ysd-mkdisk: YFS 版数 2(空きセクタのビットマップ、`-f`)。`tests/yfs_check.py`(YFS ボリュームの検査) |
| 0.3.1 | 2026-10-20 | ysd-cc: 3 文字以上の文字列リテラルを偶数番地に置く。libc の `strcpy` / `strcmp` は手書きアセンブラ(`lib/strasm.s`) |
| 0.3.2 | 2026-10-20 | ysd-sim: `-mem FILE`(メモリサイクルのパラメータ。`docs/MEMTIMING.md`、`fpga/timing/tn9k.tim`)
| 0.3.3 | 2026-10-20 | libc の `memcpy` `memset` `strlen` `strcat` も手書きアセンブラ(`lib/strasm.s`) |
| 0.3.4 | 2026-10-21 | ysd-sim: `-atrace FILE`(全バスサイクルの記録)。`fpga/scripts/cachesim.py`(キャッシュの見積り。`docs/CACHE.md`) |
| 0.3.5 | 2026-10-21 | ysd-sim: `-mem` の `prefetch`(先読みの見積り)。`docs/PIPELINE.md` |
| 0.3.6 | 2026-10-21 | `fpga/timing/tn9k.tim` 0.2.0(バスの握手を速くした RTL に合わせた) |
| 0.3.7 | 2026-10-21 | `fpga/timing/tn9k.tim` 0.3.0(CPU の状態を併合した RTL に合わせた) |
| 0.3.8 | 2026-10-22 | `ysd-sim -mem` の見積りは、先読みのある RTL に対して 5% 以内(`study/prefetch.tim`)。先読みなしの RTL(`soc_ps0`)とは `tn9k.tim` で完全に一致 |
| 0.3.9 | 2026-10-27 | `ysd-cc` のレジスタ割り当て(`src/cc/cg.c`): 足りないとき追い出すのを「寿命が最も長い区間」から「使用回数(ループの深さで 4 倍ずつ重み付け)が最も少ない区間」に。ループ全体で使う変数(インタプリタの `pc` `sp` など)がレジスタに残る。Dhrystone 903 → 908(DMIPS×1000)、MK09 の BASIC は約 1.9 KB 小さくマンデルブローは約 14% 速い |
| 0.4.0 | 2026-12-25 | `ysd-forth` の最適化(`-O0` `-O1` `-O2`): 定数の畳み込み、複合語、短い語の展開。SORA 0.2.0 のカーネルにかけると `sys.self` が 20%、ファイル操作が 13〜15%、`proc.run` が 14% 速く、1.6 KB 小さい(シミュレータ) |
| 0.4.1 | 2026-12-26 | `ysd-cc -O2`(`src/cc/cg.c`、2026-12-24 の変更): 不要になった引数領域を取らない。乗除算は出力先レジスタで計算 |
| 0.4.2 | 2026-12-26 | `ysd-mkromfs`: アーカイブが入らないときはエラー(プログラム ROM は `0xEFFFF`、RAM 置きは `0xAFFFF` まで) |
| 0.4.3 | 2026-12-27 | `ysd-sim -mem` に 9K / 20K の定義ファイル名を追記 |
