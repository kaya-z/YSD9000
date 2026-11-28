# ABI

名称「**SORA — Stack-Oriented Resource Arbiter**  
A microkernel written in direct-threaded Forth, for YSD9000-POC.」  
(旧称 YMK。カーネル本体(HAL を含む)の名称は `sora`。)

## レジスタ
| reg | 用途 |
|---|---|
| r0, r1 | 戻り値(r0、long は r0:r1 = 下位:上位)/ コード生成スクラッチ(callee で自由) |
| r2–r7 | caller-saved(呼出しで破壊される) |
| r8–r14 | callee-saved |
| r15 (sp) | スタックポインタ(カーネル/ユーザでバンク切替) |

フレームポインタなし(sp 相対)。スタックは下方成長、ワードアライン。

## 呼出規約
- 引数は**全てスタック**。呼出側が `[sp+0], [sp+2], …` に積み(自分のフレーム内の出力引数領域)、`call`。被呼出側では引数 i は `[sp+2+2i]`(戻り番地の分)。long は 2 ワード(下位が低アドレス)。
- 戻りは r0(long は r0:r1)。呼出側がスタックを調整する必要なし(出力領域はフレームに常設)。
- 可変長引数: 全てスタックなので `va_list` = 最初の可変引数を指すポインタ。
- 割込み関数(`__attribute__((interrupt))`)は使用する全レジスタを保存し `reti` で復帰。

## シンボル・セクション
- C シンボルは `_` を前置(`main` → `_main`)。asm から C を呼ぶ場合 `call _func`。
- セクション: `.text .rodata .data .bss`(および `section` 属性)。`.data` の初期値は LMA(ROM)に置き crt0 が VMA(RAM)へコピー。

## Forth ABI(DTC)
sp=データスタック(r15)、rp=r14(戻りスタック)、ip=r13、w=r12、tos=r11(TOS をレジスタキャッシュ)。ワード間で r11–r14 は保存必須。C からは Forth ワードを呼べる(asm でレジスタ設定後 `jmp`)。

## システムコール ABI(SORA)
`trap #0`:r0=syscall 番号、r1=相手 tid、メッセージ = r2..r5(tag,w1,w2,w3)。戻り: r0=ステータス(0 ok / 負=エラー)、r1=相手 tid、r2..r5=受信メッセージ。C ラッパ `lib/os_ipc.s`(`_ipc`)。

## ファイル形式(概要)
- **YOF1**: ヘッダ、セクション表(名前/サイズ/属性)、シンボル表(名前/セクション/値/bind: local/global/weak/common)、再配置表(オフセット/種別 abs16・rel16・disp9/シンボル/addend)、各セクションの内容。
- **YAR1**: メンバ名+YOF1 の連結 + シンボル索引。
- **YXE**: 16 バイトヘッダ `'YX' entry t_vma t_size d_vma d_filesz d_memsz stack`(`stack` はスタックの大きさ(バイト): 0x1000 = 1 ページ、0x2000 = 2 ページ。1 ページだとコード・データ・bss の上限が D000 から E000 に上がる。SORA 0.2.0 のローダが読む) + text + data。ローダ(カーネル)が text を ROM から XIP マップ、data/bss を私有ページへコピー。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
