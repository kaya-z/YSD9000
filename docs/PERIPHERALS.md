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

## YSD8003 ストレージコントローラ(FFCA0)
SD カード(SPI モード、SDHC/SDXC のみ)のブロックリーダ。512 バイトセクタ、32bit LBA、PIO(8bit 幅)転送。設計書は `ref/ysd8003_storage_design_v0_3.md`(RTL v0.7 の挙動を正とする)。バスは **8bit バイトアクセス**で、16bit アクセスは偶数アドレス=下位、奇数アドレス=上位の 2 バイトに分解される。

| アドレス | 名前 | R/W | 内容 |
|---|---|---|---|
| FCA0 | SD_CMD | W | 0=READ_SETUP / 1=WRITE_SETUP / 2=EXEC |
| FCA2 | SD_STAT | R | bit0 BUSY、bit1 ERROR、bit2 READY(上位バイトは常に 0) |
| FCA4 / FCA6 | SD_LBA_LO / HI | R/W | LBA[15:0] / LBA[31:16](ブロックアドレス) |
| FCA8 | SD_BUF_PTR | R/W | 0〜511(EXEC で 0、DATA アクセスごとに +1、511 の次は 0) |
| FCAA | SD_DATA | R/W | セクタバッファの 1 バイト |
| FCAC | SD_IRQ_CTRL | R/W | bit0 = IRQ_EN(完了時とエラー時に割込み)。bit1 は保持のみ |
| FCAE / FCB0 | SD_DISK_LO / HI | R | 総セクタ数(外部入力。カードの CSD は読まない) |

使い方: `LBA` を設定 → `SD_CMD=0` → `SD_CMD=2`(EXEC)→ `SD_STAT` を読んで `READY`/`ERROR` を待つ(1 回目の読出しは BUSY を返してラッチを落とす。以降は転送中は 0、完了で 4、失敗で 2)→ `SD_DATA` を 512 回読む。IRQ_EN=1 なら完了時に 1 クロックのパルスが INTC の `IRQ_STAT` bit1 へ入る(IRQ1)。
- **カードの初期化**: リセット後に自動で始まる(CMD0/CMD8/ACMD41。MMIO には現れない)。初期化中の EXEC は保留され、完了後に実行される。このとき `SD_STAT` の読出しは `ready_o` を下げて CPU を待たせ(案D の wait-state)、完了後の値(READY/ERROR)を返す。初期化に失敗すると(カード無し等)`SD_STAT=ERROR` になる。
- **RTL の既知の制約をそのままモデル化している**(sim_impl_policy 原則0): ① **EXEC は常に読出し**(WRITE_SETUP は保持されるだけ。書込み機能は無く、D-1)② 初期化完了後の直接 EXEC では wait-state が働かない(U-13)③ データ CRC16 は検査しない(D-7)。書込みは未実装なので、ソフトは WRITE_SETUP を使わないこと。
- **シミュレータ**: カードは `ysd-sim -S image` のホストファイル(512 バイト単位、SDHC 相当)。見積りタイミング: 初期化 6872 クロック(RTL 実測)/カード無しは 4100 クロックで ERROR、1 ブロック読出し 8404 クロック(SCK 2 MHz)、失敗 276 クロック(`ISA.md` §9.0 の見積り)。カード無し・範囲外の LBA は ERROR。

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
| 0.1.0 | 2026-10-03 | SD カード対応(YSD8003): YSD8003 ストレージコントローラの仕様を追加 |
