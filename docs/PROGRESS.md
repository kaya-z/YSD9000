# YSD9000_poc 作業メモ(進捗・設計判断)

## 状況 (更新: 作業ログ)
- [x] ISA 仕様 docs/ISA.md、共通ヘッダ src/common/ysd_isa.h
- [x] アセンブラ ysd-as (src/as/as.c): ラベル/式/前方参照/分岐緩和/マクロ/.rept/条件/.comm/.incbin/.reg、インラインasm用バックエンド
- [x] リンカ ysd-ld (src/ld/ld.c): YOF/YAR、COMDAT無し、COMMON、弱シンボル、VMA/LMA、Intel HEX / YXE / bin / map 出力
- [x] シミュレータ ysd-sim (src/sim/sim.c): CPU+MMU+YSD8001/8002/8004(RTL準拠)、サイクル計測、Dhrystone報告(-D/SW_*)
- [x] Cコンパイラ ysd-cc (src/cc): cpp → parse → IR(三番地) → opt(-O1 / -O2) → regalloc(線形走査) → asm。long(32bit)は16bit対に展開
- [x] libc (lib/): string/stdio/stdlib/ctype/rt(long乗除算)、bare-metal crt0
- [x] Dhrystone 2.1 (bench/dhrystone.c): 検証値OK。2000runs = 966 D/s (0.55 DMIPS)
- [x] Forth コンパイラ ysd-forth (「Forceコンパイラ」= Forth と解釈): Forth→DTCアセンブリ、CODE/ASM:=インラインasm、[IF]、ヘッダ/immediate
- [x] OS(SORA): Forthカーネル+HAL(asm)、同期IPC、ユーザランド(C/Forth)、UARTコンソールサーバ、Forthシェル、ROMFS、`make run-os`
- [x] ドキュメント(README/TOOLCHAIN/ABI/OS/PERIPHERALS)、テストスイート(51項目 全pass)
- [x] SD カード対応: YSD8003 ストレージコントローラ(sim `-S`)、ブートローダ(os/hal/sdboot.s)、DOS モード/ROMFS モード、ysd-mkdisk、`make run-dos`
- [x] SD カード上のアプリ起動: sdrv(ブロックドライバ)、fs(YFS サーバ)、SYS_EXEC/PUTDATA/GETDATA、シェルの ls/cat/run(docs/FS.md)
- [x] その後: SD への書込み(YSD8003A、YFS 版数 2)、`-O2`、RTL 実装(Tang Nano 9K / 20K)、カーネルのホットパスの asm 化
- [ ] 今後: SD の割込み駆動(IRQ1 の共有)、float
- [ ] TODO(SORA の物理メモリ、2026-11-28): F_NPU のプログラムに、**物理アドレスの分かる RAM フレーム**を割り当てる仕組み(システムコール、またはメモリサーバの呼出し)。SORA のユーザープログラムは 64 KB の論理空間で、物理アドレスを持てないため、**NPU の DMA で 32 KB に入らない大きなネットワーク(例: 784→256→128→10、重み 235 KB)を SDRAM から流すデモ**が作れない(ROM のアーカイブ領域は RAM の 0x30000 に固定で、すでに満杯)。今は単独のカーネルイメージ(`p8007d` と同じ形)でなら作れる。あわせて、F_NPU の窓の代わりに **NPU サーバ(IPC)** にして、DMA の物理アドレスを検査する案(DMA は MMU を迂回する: `docs/YSD8007.md` §4)も検討する。
- [ ] TODO(GPU YSD8008 の次の候補、2026-12-01。GPU の実装は一旦終了。仕様は docs/YSD8008.md 1.7、§9):
  1. **TRI を TRIA のしきい値にする**: TRI を、TRIA と同じエンジンで、被覆が 50% 以上の画素を塗る規則にし、TRI 専用の辺の歩きと行の処理をなくす。論理が約 1,500 減る見込み(チップの約 8%)。ただし TRI の規則が変わる(画素の中心が内側にある画素 → 被覆 50% 以上。隙間はできないが、境目の画素が重なることがある)ので、仕様変更の了承が要る。立方体のデモ(TRIA の縁取り + TRI)はそのまま動くはず。
  2. **RAM への書込み(DMA)**: 面から RAM、RAM から RAM への転送と塗り(CPU の memcpy / memset の代わり)。論理が約 400 増えるので、1 のあと、または先に整理が要る(今 87%)。
  3. **ホットスポットの測定**: デモ /bin/cube の CPU の時間がどこにかかっているか(頂点の計算、レジスタ書込み、OS のタイマー割込み、printf)を別々に測って表示し、さらに速くする。GPU に頂点の変換をさせる(MESH)案は、規模が大きく、論理の余裕が少ないので、1 のあと。
     - 2026-12-27: 測定済み(シミュレータのプロファイル。`docs/YSD8008.md` 1.10)。CPU の実際の仕事は、表示の 80% ではなく約 60%。残りの大きい項目は面・線のレジスタ書込み(約 29%)と頂点の投影(約 14%)。
  4. **シミュレータの GPU の時間を RTL に合わせる**: `sim.c` の時間は RTL の実測より長い(TRIA 約 6 倍、LINE 約 3 倍、CLS と FILL 約 2〜3 倍、TRI と LINEA 約 1.6 倍)。絵は同じで、`ysd-sim` で GPU の速さを見るときだけ影響する。

## 重要な設計判断
- 命令: 16bit+ext。OP5/A/B/X。X=ソースモード(0 reg,1 #imm16,2 [Rb],3 [Rb+d],4 [Rb]+,5 -[Rb],6 #imm4,7 [abs])
- 論理16bit→物理20bit: 4KB×16ページMMU(KMAP/UMAP)。MMU off時 phys=0xF0000|la (ブートROM)
- ベクタ: VBR+2n (RESET=0,..., TRAP#n=16+n, IRQ0=32 timer, IRQ1=33 INTC)。例外時 SP バンク自動切替、[SP]=PC [SP+2]=PSW
- ペリフェラル: ref/ の RTL に忠実。UART FFC80, TIMER FFC90, INTC FFCB2。タイマIRQ0 は TCR=0x23 でACK+再武装
- C ABI: 引数は全てスタック(呼出側の[sp+0..])、戻りr0(:r1)、r2-r7 caller-saved、r8-r14 callee-saved、r0/r1 は codegen のスクラッチ
- C シンボルは先頭に `_`。リンカは `__sec_start/end/load/size` と `___sec_...`(C用) を自動定義。`__x_load` は window を引いた値
- Forth(DTC): SP=データスタック(R15), RP=R14, IP=R13, W=R12, TOS=R11。NEXT = `jmp [r13]+`
- OS: イベント駆動カーネル。TCB内コンテキストフレームに KSP を向けて RETI すると、次のトラップで HW が PSW/PC を TCB に積む → pushm #0x7FFF で全レジスタ保存

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
| 0.1.1 | 2026-11-28 | 「今後」に TODO(SORA の物理メモリ: F_NPU のプログラムへ物理アドレス付きの RAM フレーム、NPU サーバ)を追加 |
| 0.1.2 | 2026-12-01 | 「今後」に TODO(GPU YSD8008 の次の候補: TRI を TRIA のしきい値に、RAM への書込み(DMA)、ホットスポットの測定)を追加。GPU の実装は一旦終了 |
| 0.1.3 | 2026-12-08 | SPI 液晶出力(YSD8009、ILI9341 320×240、`LCD=1`、HDMI と排他)の RTL とシミュレーションまで実装(`docs/YSD8009.md`)。実機は未確認。`文書管理台帳.md` を作成 |
| 0.1.4 | 2026-12-27 | 「今後」の項目を現状に合わせた |
