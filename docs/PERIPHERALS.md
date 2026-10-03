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

**受信オーバーラン**(参照 RTL の `rx_accept = rx_valid & ~RX_READY`): `RX_READY` が 1 の間に届いた次の文字は**捨てられる**(先着優先。上書きしない)。ソフトは、1 文字の到着間隔(9600 baud で 4167 クロック)より短い時間内に RX を読み、`RX_READY` を W2C でクリアしなければならない。シミュレータもこの規則で動く(テストベンチ側のフロー制御 `-F` を指定した場合は、`RX_READY=0` になるまで次の文字を送らない)。

## YSD8002 タイマ(FFC90)
| off | reg |
|---|---|
| +0 TCR | bit0 EN, bit1 IRQ_EN, bit2 SW_START, bit3 SW_STOP, bit4 SW_BUSY, bit5 IRQ_ACK |
| +2/+4 | PERIOD HI/LO(既定 100 Hz) |
| +6/+8 | CYCLE LO/HI(自由走行クロックカウンタ) |
| +A | SW_RUNS(Dhrystone 回数) |
| +C/+E | SCORE LO/HI(Dhrystones/s) |
**32bit 境界動作**: `PERIOD`、次回発火時刻、`CYCLE`、`SCORE` はいずれも 32bit。発火判定は `armed & EN & IRQ_EN & (cycle >= next)` で、`cycle` が 2³² クロック(4MHz で約 17.9 分)で 0 に折り返すと、`next = cycle + PERIOD` の桁あふれ分は「既に過ぎた」と判定されて直ちに発火する(RTL も同じ挙動)。長時間動かす用途では、ハンドラが `TCR=0x23` を書くたびに `next` が更新されるので、周期が 2³² 未満であれば問題は起きない。SW_START〜SW_STOP の計測区間は 2³² クロック未満に限る。

IRQ0 は `TCR=0x23`(EN+IRQ_EN+ACK)の書込みで ACK し再武装。SW_START〜SW_STOP 間のクロック数からスコアを算出。

## YSD8004 割込みコントローラ(FFCB2)
| off | reg |
|---|---|
| +0 | IRQ_STAT(W2C: 1 を書いたビットをクリア。パルスをラッチ) |
| +2 | IRQ_MASK(1=マスク、リセット値 0x04) |
CPU へは IRQ1(ベクタ 33)。タイマは直接 IRQ0(ベクタ 32)。

## YSD8F00 デバッグ・終了ポート(オプション周辺)
FFF00(バイト書込み): 終了コード(`done_o`)。FFF02(バイト書込み): デバッグ文字(`dbg_valid_o`/`dbg_data_o`)。シミュレータでは終了とstderr出力。FPGA では LED/GPIO とデバッグ UART に接続できる(仕様は `ISA.md` §8)。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
| 0.1.0 | 2026-10-03 | sim_impl_policy 監査対応(FPGA_MAPPING.md): UART 受信オーバーラン規則、タイマ 32bit 境界動作、YSD8F00 ポート |
