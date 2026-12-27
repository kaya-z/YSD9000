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

**16 段 FIFO(既定。設計書 `ref/ysd8001_uart_design_v1_4_1.md` §15)**: RX・TX とも 16 段の FIFO を持つ。**新しいレジスタは追加しない**(既存のレジスタの意味だけが変わる)。
| | FIFO 無効(v0.4 互換、`-fifo none`) | FIFO 有効(既定) |
|---|---|---|
| `RX_READY`(STAT bit1) | 未読の 1 バイトがある | **RX FIFO が空でない** |
| `RX_READY` への W2C | フラグをクリア | **先頭を 1 つ捨てる(POP)**。空なら何もしない。残りがあれば `RX_READY` は 1 のまま次のバイトが現れる |
| `UART_RX`(読出し) | 最後に受信した値(副作用なし) | **先頭**(副作用なし)。空のときは**最後に格納した値**(満杯で捨てられたバイトは含まない) |
| 受信割込み(INTC bit0) | 受理の 1 クロック後の**パルス** | **FIFO が空でない間の「レベル」**。ISR が INTC をクリアしても、残りがあればすぐ再セットされ、再突入する |
| 満杯のとき届いた文字 | `RX_READY=1` なら捨てる | 16 個溜まっていれば捨てる(同じクロックの POP は考慮しない) |
| `TX_READY`(STAT bit0) | 送信中は 0 | **FIFO が満杯でない**(書込みの後も 1 のままでありうる) |
| `UART_TX` への書込み | 送信中なら再起動 | **エンキュー**。満杯なら**捨てる**(`tx_ovf`) |
| 1 文字の時間 | 4167 クロック(固定) | **`10×(UART_BAUD+1)`**(リセット値 416 で **4170**)。`UART_BAUD` は 1 文字ごとに取り込む |
- RX で 16 文字溜まるまでの猶予は 16×4170 = 66,720 クロック(4 MHz で約 16.7 ms)。1 文字ずつ取り出す ISR(1 割込み 1 バイト)で足りる。
- **送信完了は `TX_READY` では判定できない**(FIFO に空きがあれば 1)。最後の文字の送信終了を待つには、時間で待つか、将来のレジスタ(設計書 §15.11)が必要。`UART_BAUD` を書き換えるときは、FIFO が空になってシリアライザが止まってからにする(滞留中の文字が新しい速度で送られる)。
- `UART-INIT` の `2 UART-STAT !`(W2C)は、FIFO 有効時は先頭を 1 つ捨てるだけで、残留を全消去しない。
- シミュレータ: `ysd-sim -fifo both|rx|tx|none`(既定 both)。シミュレータの TX は、シリアライザが FIFO から取り出した時点で標準出力へ出し、終了時に残りを出し切る(テストベンチが排出を待つ)。デバッグ用の統計: RX 満杯で捨てた数、TX 満杯で捨てた数、RX FIFO の最大深さ。

**受信オーバーラン(FIFO 無効のとき)**(参照 RTL の `rx_accept = rx_valid & ~RX_READY`): `RX_READY` が 1 の間に届いた次の文字は**捨てられる**(先着優先。上書きしない)。ソフトは、1 文字の到着間隔(9600 baud で 4167 クロック)より短い時間内に RX を読み、`RX_READY` を W2C でクリアしなければならない。シミュレータもこの規則で動く(テストベンチ側のフロー制御 `-F` を指定した場合は、`RX_READY=0` になるまで次の文字を送らない)。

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
| FCAE / FCB0 | SD_DISK_LO / HI | R | 総セクタ数(YSD8003: 外部入力。**YSD8003A は CSD(CMD9)から取る**。`docs/YSD8003A.md` §3.2) |
| FCB6 / FCB7 | SD_DATAW | R/W | **YSD8003A だけ**: セクタバッファの 2 バイトを 16 ビットの 1 回のアクセスで読み書きし、`SD_BUF_PTR` が 2 進む(`SD_ID` bit2 で有無。`docs/YSD8003A.md` §2) |

使い方: `LBA` を設定 → `SD_CMD=0` → `SD_CMD=2`(EXEC)→ `SD_STAT` を読んで `READY`/`ERROR` を待つ(1 回目の読出しは BUSY を返してラッチを落とす。以降は転送中は 0、完了で 4、失敗で 2)→ `SD_DATA` を 512 回読む。IRQ_EN=1 なら完了時に 1 クロックのパルスが INTC の `IRQ_STAT` bit1 へ入る(IRQ1)。
- **カードの初期化**: リセット後に自動で始まる(CMD0/CMD8/ACMD41。MMIO には現れない)。初期化中の EXEC は保留され、完了後に実行される。このとき `SD_STAT` の読出しは `ready_o` を下げて CPU を待たせ(案D の wait-state)、完了後の値(READY/ERROR)を返す。初期化に失敗すると(カード無し等)`SD_STAT=ERROR` になる。
- **RTL の既知の制約をそのままモデル化している**(sim_impl_policy 原則0): ① **EXEC は常に読出し**(WRITE_SETUP は保持されるだけ。書込み機能は無く、D-1)② 初期化完了後の直接 EXEC では wait-state が働かない(U-13)③ データ CRC16 は検査しない(D-7)。書込みは未実装なので、ソフトは WRITE_SETUP を使わないこと。
- **シミュレータ**: カードは `ysd-sim -S image` のホストファイル(512 バイト単位、SDHC 相当)。見積りタイミング: 初期化 6872 クロック(YSD8003A は CMD58 と CMD9 を足してさらに長い。`docs/YSD8003A.md` §3.1。RTL 実測)/カード無しは 4100 クロックで ERROR、1 ブロック読出し 8404 クロック(SCK 2 MHz)、失敗 276 クロック(`ISA.md` §9.0 の見積り)。カード無し・範囲外の LBA は ERROR。

### YSD8003A(書込み付き。`docs/YSD8003A.md`)
YSD8003 に 1 ブロックの書込み(`SD_CMD=1` WRITE_SETUP + `SD_CMD=2` EXEC = CMD24)と、`SD_ERRCODE`(FFCA1、失敗の理由)、`SD_ID`(FFCAD、bit0 書込み可 / bit1 書込み禁止)を足したもの。YSD8003 のソフトはそのまま動く。シミュレータは `ysd-sim -sd 8003a`(既定は `-sd 8003`)。FPGA の RTL は未実装。

### YSD8005 HDMI テキストディスプレイ(FFCC0。`docs/YSD8005.md`)
UART の送信に追従して 80 × 25 の文字を HDMI(DVI)に出す。レジスタ(8 ビット): FCC0 DATA(W)、FCC2 STATUS(R: bit0 BUSY、bit1 LOCKED、bit2 KANJI)、FCC4 CTRL(R/W: bit0 MIRROR、bit1 ENABLE。リセット値 3)、FCC6 COLS(= 80)、FCC7 ROWS(= 25)。シミュレータは端末の動作を持ち(`ysd-sim -screen FILE` で画面の内容を書き出す)、映像の信号はシミュレートしない。FPGA は Tang Nano 9K の HDMI コネクタ。

## YSD8004 割込みコントローラ(FFCB2)
| off | reg |
|---|---|
| +0 | IRQ_STAT(W2C: 1 を書いたビットをクリア。パルスをラッチ) |
| +2 | IRQ_MASK(1=マスク、リセット値 0x04) |
CPU へは IRQ1(ベクタ 33)。タイマは直接 IRQ0(ベクタ 32)。

## YSD8F00 デバッグ・終了ポート(オプション周辺)
FFF04(バイト書込み): `A4` = ブートローダが OS に制御を渡した(FPGA ボードの LED4 が点く。終了ポートへの書込みとリセットで消える。シミュレータでは何もしない)。FFF06(バイト書込み): `A5` = **システムリセット**(ソフトリセット)。UART の送信が空になってから、CPU と全周辺(YSD8001〜YSD8005、YSD8F00)に `rst_n` と同じリセットがかかる。RAM、外部メモリ、クロック、SD カードは残る。シミュレータも RTL も同じ(`tests/periph/p8f00.c`)。OS の `reboot` が使う。FFF08(バイト読出し): ビットストリームの表示の種類(0 = 画面なし、1 = HDMI、2 = SPI 液晶。`ysd_soc.v` 0.6.0)。FPGA のブート ROM がタイトル行に `(no screen)` `(HDMI)` `(LCD)` を出す。FFF00(バイト書込み): 終了コード(`done_o`)。FFF02(バイト書込み): デバッグ文字(`dbg_valid_o`/`dbg_data_o`)。シミュレータでは終了とstderr出力。FPGA では LED/GPIO とデバッグ UART に接続できる(仕様は `ISA.md` §8)。

## 仕様との適合確認(2026-10-17)
実装した周辺(YSD8001〜YSD8004。YSD8003A の書込み部分は `docs/YSD8003A.md` で別)が、仕様書(`ref/ysd8001_uart_design_v1_4_1.md`、`ref/ysd8003_storage_design_v0_3.md`、`ref/ysd8004_intc_design_v1_2.md`、タイマーは `ref/ysd8800_ysd8002_v0_4.sv` のヘッダの仕様)どおりかを調べた。
**方法**: 仕様書の条項ごとに確認項目を書き出し、同じ C プログラム(`tests/periph/p8001.c` `p8002.c` `p8003.c` `p8004.c` `p8f00.c`)を **シミュレータ(`ysd-sim`)と RTL(Verilator の SoC)の両方**で動かす。どちらも PASS(`make test` の項目)。
| 周辺 | 確認した項目 | 結果 |
|---|---|---|
| YSD8001 | リセット値(STAT = 0x0001、RX = 0、TX 読出し = 0、予約バイト = 0、16 ビット読出しの上位 0)、UART_BAUD の R/W、TX の 16 段 FIFO(TX_READY = 満杯でない、満杯での書込みは破棄、bit0 への書込みは無視)、RX の 16 段 FIFO(先着 16 を保持、後着の破棄、順序)、RX 読出しに副作用なし、W2C による POP と空の POP、空のときの RX は最後に格納した値、RX 割込み = FIFO が空でない間のレベル、TX 割込み = TX_READY のレベル(リセット直後は IRQ_MASK でマスク) | シミュレータ、RTL とも適合 |
| YSD8001 | UART_BAUD の変更はバイトの境界でラッチされ、送受信の途中では反映されない(仕様 3.4) | RTL は受信側が各ビットで UART_BAUD を読み直していた → **修正**(`ysd8001.v` 0.1.1: スタートビットで `rx_div` にラッチ)。送信側とシミュレータは仕様どおり |
| YSD8002 | TCR(bit0 TIMER_EN、bit1 IRQ_EN は状態、bit2 3 5 はストローブで読むと 0、bit4 は SW_BUSY)、上位バイトは 0、PERIOD のバイト配置、CYCLE と上位のラッチ、SW_START / SW_STOP と SCORE、SW_RUNS、読出し専用レジスタへの書込みは無視、発火条件は TIMER_EN **かつ** IRQ_EN、割込みは ACK(bit5)までレベルで保持され ACK が再武装 | シミュレータ、RTL とも適合 |
| YSD8003 | リセット値(STAT = READY)、LBA、BUF_PTR(9 ビット、DATA で +1、511 の次は 0)、DATA、IRQ_CTRL(bit0、1 を保持)、DISK サイズ(読出し専用)、EXEC で BUF_PTR = 0、STAT の最初の読出しは BUSY、READY / ERROR、STAT の上位バイト 0、範囲外の LBA は ERROR、完了割込み(IRQ_EN = 1 のときだけ INTC の bit1 にパルス)、各セクタの読出し | シミュレータ、RTL とも適合 |
| YSD8003 | タイムアウト(仕様 4.7: INIT 2 s、EXEC 0.5 s)は**クロック数**で測る | RTL はバイト数と試行回数で数えていた → **修正**(`ysd8003.v` 0.2.1: クロックで数えるカウンタ `wd`、パラメータ `CLK_HZ`) |
| YSD8004 | リセット値(STAT = 0、MASK = 0x04)、上位バイトは 0(MASK の上位は予約: 書込み無視)、W2C(0 を書いても消えない、他のビットは不変)、マスクは取り込み時に作用(マスク中の源は立たず、マスクを後から掛けても立ったビットは消えない)、IRQ1 は IRQ_STAT ≠ 0 のレベルで CPU が受理する | シミュレータ、RTL とも適合 |
**仕様とは違うまま残しているもの(仕様書に記録のある差、または機種の違い)**:
* `UART_BAUD` / `PERIOD` のリセット値は機種のクロックで決まる(仕様は 4 MHz で 416 と 40,000。シミュレータは 416 と 40,000。Tang Nano 9K は通常の 4 MHz 版が 416 と 40,000(仕様と同じ)、33.75 MHz 版が 9600 baud の 3515 と 100 Hz の 337,500)。
* YSD8003: 総セクタ数(`SD_DISK`)は外部入力で、RTL は定数(1M セクタ)を返す(仕様 D-5。シミュレータはイメージの大きさ)。範囲外の LBA は、シミュレータは総セクタ数との比較で、RTL はカードが拒否して ERROR にする。CMD58 による CCS の確認は無い(D-11)。データの CRC16 は検査しない(D-7)。電源投入後の 1 ms 待ちは無い(仕様 4.1 のとおり)。
* YSD8001: RX は 1x サンプリング(仕様 7.3 のとおり。送信側が速い方向に外れると、フレーミングエラーを出さずに化ける)。
* 受信の割込みの再発行、TX 割込みの TDRE は、仕様 15.3 のとおり。

## 変更履歴

| 版 | 日付 | 内容 |
|---|---|---|
| 0.1.0 | 2026-10-03 | 初版(全機能実装時点。ソース先頭ヘッダ・`-V` 導入) |
| 0.1.0 | 2026-10-03 | sim_impl_policy 監査対応(FPGA_MAPPING.md): UART 受信オーバーラン規則、タイマ 32bit 境界動作、YSD8F00 ポート |
| 0.1.0 | 2026-10-03 | SD カード対応(YSD8003): YSD8003 ストレージコントローラの仕様を追加 |
| 0.1.0 | 2026-10-04 | YSD8001 の 16 段 FIFO(設計書 v1.4.1 §15) |
| 0.1.0 | 2026-10-17 | YSD8003A(書込み付き SD コントローラ)を追加(`docs/YSD8003A.md`、シミュレータ `-sd 8003a`) |
| 0.1.0 | 2026-10-17 | YSD8005(HDMI テキストディスプレイ)を追加。YSD8001〜YSD8004 の仕様との適合確認(`tests/periph/`)。RTL の 2 件を修正(UART 受信の BAUD ラッチ、SD のタイムアウトをクロック基準に) |
| 0.2.0 | 2026-10-18 | YSD8F00 に FFF04(OSRUN)と FFF06(RESET: ソフトリセット)を記載。適合確認に `p8f00.c`(リセットが UART の送信を待ち、CPU・サイクルカウンタ・周辺を戻し、RAM を残す)。シミュレータ(`soft_reset`)と RTL(`ysd_soc.v`)に実装 |
| 0.3.0 | 2026-10-19 | YSD8005: 漢字(UTF-8、EUC-JP、Shift_JIS の復号と 2 桁の漢字)、STATUS bit2 KANJI(`docs/YSD8005.md` v0.2) |
| 0.3.1 | 2026-11-26 | YSD8003A の初期化に CMD58 を足したので、見積りの初期化が 6872 → 7096 クロック(YSD8003 は 6872 のまま。`docs/YSD8003A.md` 0.6) |
| 0.3.2 | 2026-11-28 | YSD8003A の総セクタ数(`SD_DISK`)を CSD から取る(YSD8003 は定数のまま)。範囲外の書込みは RTL でも コード 2(`docs/YSD8003A.md` 0.7) |
| 0.3.3 | 2026-12-02 | YSD8003A のワードポート `SD_DATAW`(FCB6 / FCB7)を追加(`docs/YSD8003A.md` 0.8。Tang Nano 9K のビルドには入れない) |
| 0.3.0 | 2026-12-27 | YSD8F00 に FFF08(表示の種類、読出し)を追加 |
