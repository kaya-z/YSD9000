# fpga/data

`kanji.bin` — the kanji image of the YSD8005 HDMI screen (185,856 bytes): glyph pages for the symbols, digits, Latin, hiragana, katakana, Greek and Cyrillic
(JIS X 0208 rows 1-8) and the level 1 kanji (rows 16-47), 16 x 16 dots, and the Unicode to glyph tables for UTF-8.  Layout: `fpga/rtl/ysd8005_kanji.vh`.
It is written to the SPI flash of the board at 0x100000 (`openFPGALoader -b tangnano9k -f -o 0x100000 fpga/data/kanji.bin`, see `docs/FPGA.md`) and copied to the PSRAM
by the YSD8005 after every reset.

Made by `fpga/scripts/mkkanji.py --src kanji-16.bit` from the Shinonome 16 dot font (JIS X 0208 gothic, `16/kanjic/font_src.bit` of
https://github.com/code4fukui/shinonome-font, a mirror of the /efont/ archive of The Electronic Font Open Laboratory, 2001).  Licence of the font: Public Domain
("すべてのフォントデータ、ドキュメント、スクリプト類はすべて Public Domain で提供されています"; the authors listed in the AUTHORS file of the archive declare not to exercise their rights).
The source file (2.5 MB) is not kept here; the tool takes its path as an argument.
