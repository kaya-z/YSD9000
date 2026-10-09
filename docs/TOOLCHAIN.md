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
`ysd-sim [opts] image.hex` — CPU + MMU + YSD8001/8002/8004(`ref/` の RTL と同一の振る舞い)をクロック精度(命令ごとの `2×バスサイクル+E`)で実行。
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
- **最適化パス**(`opt.c`): CFG 整理 → ブロック内 定数/コピー伝播・畳み込み・強度削減(乗除→シフト)・アドレス折畳み([Rb+d])→ DCE → レジスタ合体。`-O0` は無効、`-O1` が現在の最大。
- **-O2 拡張点**: `opt_run(fn, level)` に level≥2 のパス列を差し込む設計(SSA 化・大域 CSE・ループ不変式移動・インライン展開・命令選択でのメモリオペランド融合を予定)。IR が仮想レジスタ化されているため既存の regalloc/cg はそのまま利用できます。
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
`ysd-forth [-c] [-nohead] [-I dir] [-o out] file.fs…` — Forth ソースを **DTC アセンブリ**へ翻訳(`-c` で .o まで)。
- コロン定義はスレッデッドコード(`call __docol` + ワード列)、`NEXT = jmp [ip]+`(7 クロック)。
- `CODE name … END-CODE` / `ASM: … ;ASM` でアセンブラを直接記述。`{word}` はそのワードのラベルに展開。
- `CONSTANT` は `.equ k_<name>` も出力 → asm からも参照可能。`[IF] [ELSE] [THEN]`、`[ DEBUG ]`、`IMMEDIATE`、`DO/LOOP/+LOOP/LEAVE/UNLOOP`、`BEGIN/WHILE(複数)/REPEAT/UNTIL/AGAIN`、`CASE/OF`、文字列 `."`(`(.")` / `(s")` プリミティブ)、`VARIABLE`、`CREATE`。
- ヘッダ生成(`[link][flags|len][name]`)で常駐の外部インタプリタ(`forth/outer.fs`)が実行時にワードを検索/コンパイル可能(YMK のシェルが使用)。`-nohead` で省サイズ。
- レジスタ: データスタック=sp(r15)、rp=r14、ip=r13、w=r12、tos=r11。

## その他
- `ysd-mkfuzixbin` — FUZIX 実行形式のヘッダ付け(`docs/FUZIX.md`)。
- `ysd-ar` — `ysd-ar rc lib.a a.o b.o`(libc 等)。`ysd-objdump` — オブジェクト/シンボルダンプ(逆アセンブラ共有)。`ysd-mkromfs [-b PPN] -o rom.bin name=file.yxe …` — YMK の ROMFS 作成(`-b`: アーカイブを置く物理フレーム。既定 0x80=プログラム ROM)。`ysd-mkdisk -o disk.img -k kernel.bin -m kernel.map -r romfs.bin -b PPN` — SD カードイメージ(ブートブロック + カーネル + プログラムアーカイブ)の作成。`-a /パス=ホストファイル`/`-d /ディレクトリ` は YFS ボリューム(`docs/FS.md`)を追加(OS 無しなら LBA 0 のデータカード)。`-p N`/`-z N` はテスト用のパターン/ゼロディスク(OS 無し)。`make run-dos` で SD から起動。

## 拡張・移植のロードマップ
O2 パス / float(ソフト浮動小数)/ long long / 構造体値渡し / ビットフィールド / C++ は未対応。RTL 実装は `docs/ISA.md` §10 と `ref/` の周辺 RTL を再利用可能。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
| 0.1.0 | 2026-10-03 | sim_impl_policy 監査対応(FPGA_MAPPING.md): シミュレータの -F/-I オプション、サイクルモデルの位置づけ |
| 0.1.0 | 2026-10-03 | SD カード対応(YSD8003): ysd-mkdisk、ysd-mkromfs -b、ysd-sim -S を追加 |
| 0.1.0 | 2026-10-03 | SD カード上のアプリ起動(YFS): ysd-mkdisk -a/-d |
| 0.1.0 | 2026-10-04 | ysd-sim -fifo |
| 0.1.0 | 2026-10-09 | ysd-cc: 隣接する文字列リテラルの連結、-I の探索順。ysd-mkfuzixbin(FUZIX の移植) |
