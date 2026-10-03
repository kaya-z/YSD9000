# 周辺デバイス(正本は `ref/` の RTL / 設計書)

アドレスは物理 FFC80 〜(論理 FC80 〜、ユーザからは MMU で page F を I/O にマップした場合のみ)。

## YSD8001 UART(FFC80)
| off | reg | 内容 |
|---|---|---|
| +0 | TX | 書込みで送信開始。1 文字 4167 クロック(9600 baud @ 4 MHz) |
| +2 | RX | 受信データ |
| +4 | STAT | リセット値 0x01(TX_READY)。RX_READY は RX 読出しで W2C |
| +6 | BAUD | ボーレート分周 |
割込み: RX → INTC IRQ ライン(下記)。

## YSD8002 タイマ(FFC90)
| off | reg |
|---|---|
| +0 TCR | bit0 EN, bit1 IRQ_EN, bit2 SW_START, bit3 SW_STOP, bit4 SW_BUSY, bit5 IRQ_ACK |
| +2/+4 | PERIOD HI/LO(既定 100 Hz) |
| +6/+8 | CYCLE LO/HI(自由走行クロックカウンタ) |
| +A | SW_RUNS(Dhrystone 回数) |
| +C/+E | SCORE LO/HI(Dhrystones/s) |
IRQ0 は `TCR=0x23`(EN+IRQ_EN+ACK)の書込みで ACK し再武装。SW_START〜SW_STOP 間のクロック数からスコアを算出。

## YSD8004 割込みコントローラ(FFCB2)
| off | reg |
|---|---|
| +0 | IRQ_STAT(W2C: 1 を書いたビットをクリア。パルスをラッチ) |
| +2 | IRQ_MASK(1=マスク、リセット値 0x04) |
CPU へは IRQ1(ベクタ 33)。タイマは直接 IRQ0(ベクタ 32)。

## シミュレータ制御ポート(ハード非存在)
FFF00: 書込みで終了(コード)。FFF02: 文字を stderr へ。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
