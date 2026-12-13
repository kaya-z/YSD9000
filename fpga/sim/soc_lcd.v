// ============================================================
// YSD9000_poc  fpga/sim/soc_sdh.v
// Version : 0.2.0
// Date    : 2026-12-13
// History :
//   0.2.0  2026-12-13  The kanji loader with the model of the SPI flash (as soc_sdh.v): the kanji of the text screen of the panel; the CPU waits until the image is in the SDRAM.
//   0.1.0  2026-12-08  Initial release (from soc_sdh.v 0.2.0): the SPI panel (ysd8009_lcd.v, docs/YSD8009.md) in place of the HDMI screen; a model of the ILI9341 writes the frames as PPM files.
//   (soc_sdh.v 0.2.0  2026-11-28  The 20K arbiter ysd_sdram_arb.v (the GPU YSD8008 and the picture read as masters), sdram_ctl 0.3.0 (wide access), ysd_soc GPU = 1.
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// ysd_soc with the RAM path of the Tang Nano 20K with the SPI panel (LCD = 1, HDMI = 0), as in tn20k_top.v with `TN20K_LCD; no kanji loader: psram_if (CPU clock -> SDRAM clock), the arbiter (CPU, HDMI decoder, HDMI glyph
// engine, kanji loader), sdram_ctl and the SDRAM model, the kanji loader with a model of the SPI flash.  The SDRAM clock is 2 x the CPU clock.  The module has the name and the ports of
// ysd_soc_ps (soc_ps.v) for tb_ps.cpp (-R 2, -screen).
module ysd_soc_ps #(
    parameter ROM_FILE = "bootrom.mem",
    parameter [15:0] BAUD_RST = 16'd3515,
    parameter [31:0] PERIOD_RST = 32'd337500,
    parameter FONT_FILE = "ysd8005_font.hex",
    parameter ROM_FOLD = 1'b1,
    parameter SD_WRITE_EN = 1'b1,
    parameter [7:0] SD_SLOW_DIV = 8'd41,
    parameter [7:0] SD_FAST_DIV = 8'd1,
    parameter [31:0] CLK_HZ = 32'd33750000,
    parameter CPU_PREFETCH = 1'b0,
    parameter RAM_SEQ = 1'b0
) (
    input  wire        clk,
    input  wire        clk_ps,
    input  wire        rst_n,
    output wire        uart_txd,
    input  wire        uart_rxd,
    output wire        sd_cs,
    output wire        sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    input  wire        clk_pix,
    input  wire        rst_pix,
    input  wire        pix_locked,
    output wire [9:0]  tmds_b,
    output wire [9:0]  tmds_g,
    output wire [9:0]  tmds_r,
    output wire        halted,
    output wire        done,
    output wire [7:0]  exit_code,
    output wire [4:0]  dbg_state,
    output wire        os_run,
    output wire [15:0] dbg_pc,
    output wire        dbg_boundary
);
    `include "ysd8005_kanji.vh"
    wire lcd_cs, lcd_rst, lcd_dc, lcd_sck, lcd_mosi;
    wire        ram_req, ram_we, ram_byte, ram_ack;
    wire [19:0] ram_addr;
    wire [15:0] ram_wdata, ram_rdata;
    wire        x1_req, x1_ack, x2_req, x2_ack;
    wire        g_req, g_we, g_ack, s_req, s_ack;
    wire [21:0] g_addr, s_addr;
    wire [31:0] g_din, g_rdata, s_rdata;
    wire [3:0]  g_be;
    wire [21:0] x1_addr, x2_addr;
    wire [15:0] x1_rdata, x2_rdata;
    reg [1:0] rs = 2'b00;
    always @(posedge clk_ps) rs <= {rs[0], rst_n};
    wire rst_ps_n = rs[1];
    // the PLL is always locked here; SYSTEM READY: the SDRAM is initialised
    wire        ps_busy;
    reg         ps_ready67 = 1'b0;
    always @(posedge clk_ps) begin
        if (!rst_ps_n) ps_ready67 <= 1'b0;
        else if (!ps_busy) ps_ready67 <= 1'b1;
    end
    reg [1:0] ps_ready_s = 2'b00;
    always @(posedge clk) ps_ready_s <= {ps_ready_s[0], ps_ready67};
    // (the program of the test looks at the KANJI bit of the screen at once: the CPU waits until the loader has copied the image; the board does not wait)
    reg [1:0] kj_s = 2'b00;
    always @(posedge clk) kj_s <= {kj_s[0], kanji_ok};
    wire sys_ready = ps_ready_s[1] & kj_s[1];
    wire m0_req, m0_we, m0_byte, m0_ack;
    wire [21:0] m0_addr;
    wire [15:0] m0_wdata, m0_rdata;
    wire        ps_rd, ps_wr, ps_bw;
    wire [21:0] ps_addr;
    wire [15:0] ps_din, ps_dout;
    reg         m3_req = 1'b0;
    wire        m3_ack, ld_wr, ld_done, kanji_ok;
    wire [21:0] ld_addr;
    wire [7:0]  ld_data;
    reg  [21:0] m3_addr = 22'd0;
    reg  [7:0]  m3_din = 8'd0;
    always @(posedge clk_ps) begin
        if (m3_ack) m3_req <= 1'b0;
        if (ld_wr) begin m3_req <= 1'b1; m3_addr <= ld_addr; m3_din <= ld_data; end
    end
    wire        s_go, s_take, s_seq, s_idle;
    wire [19:0] s_addr_w;
    wire [15:0] s_len, s_data;
    ysd_soc #(.ROM_FILE(ROM_FILE), .BAUD_RST(BAUD_RST), .PERIOD_RST(PERIOD_RST), .FONT_FILE(FONT_FILE), .ROM_FOLD(ROM_FOLD), .SD_WRITE_EN(SD_WRITE_EN),
              .SD_SLOW_DIV(SD_SLOW_DIV), .SD_FAST_DIV(SD_FAST_DIV), .CLK_HZ(CLK_HZ), .CPU_MERGE(1'b0), .CPU_PREFETCH(CPU_PREFETCH), .RAM_POST(1'b0),
              .HDMI(1'b0), .LCD(1'b1), .LCD_CLK_HZ(32'd1000000), .LCD_SPI_HALF(1), .LCD_MADCTL(8'h28), .NPU(1'b1), .GPU(1'b1)) soc (
        .clk(clk), .rst_n(rst_n & sys_ready), .ram_req(ram_req), .ram_we(ram_we), .ram_byte(ram_byte), .ram_addr(ram_addr), .ram_wdata(ram_wdata),
        .ram_ack(ram_ack), .ram_rdata(ram_rdata), .ram_s_go(s_go), .ram_s_addr(s_addr_w), .ram_s_len(s_len), .ram_s_take(s_take), .ram_s_ok(1'b1), .ram_s_seq(s_seq), .ram_s_data(s_data), .ram_s_idle(s_idle), .uart_txd(uart_txd), .uart_rxd(uart_rxd), .sd_cs(sd_cs), .sd_clk(sd_clk), .sd_mosi(sd_mosi),
        .sd_miso(sd_miso), .clk_pix(clk_pix), .rst_pix(rst_pix), .pix_locked(pix_locked), .clk_ps(clk_ps), .rst_ps(!rst_ps_n), .kanji_ok(kanji_ok),
        .x1_req(x1_req), .x1_addr(x1_addr), .x1_ack(x1_ack), .x1_rdata(x1_rdata), .x2_req(x2_req), .x2_addr(x2_addr), .x2_ack(x2_ack), .x2_rdata(x2_rdata),
        .g_req(g_req), .g_we(g_we), .g_addr(g_addr), .g_din(g_din), .g_be(g_be), .g_ack(g_ack), .g_rdata(g_rdata), .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata),
        .tmds_b(tmds_b), .tmds_g(tmds_g), .tmds_r(tmds_r), .halted(halted), .done(done), .exit_code(exit_code), .dbg_state(dbg_state), .os_run(os_run),
        .dbg_pc(dbg_pc), .dbg_boundary(dbg_boundary),
        .lcd_cs(lcd_cs), .lcd_rst(lcd_rst), .lcd_dc(lcd_dc), .lcd_sck(lcd_sck), .lcd_mosi(lcd_mosi));
        psram_if #(.SEQ(1'b0), .STREAM(1'b1)) ram (.s_go(s_go), .s_addr(s_addr_w), .s_len(s_len), .s_take(s_take), .s_seq(s_seq), .s_data(s_data), .s_idle(s_idle), .clk(clk_ps), .rst_n(rst_ps_n), .clk_c(clk), .req(ram_req), .we(ram_we), .isbyte(ram_byte), .addr(ram_addr), .wdata(ram_wdata),
                  .ack(ram_ack), .rdata(ram_rdata), .m0_req(m0_req), .m0_we(m0_we), .m0_byte(m0_byte), .m0_addr(m0_addr), .m0_wdata(m0_wdata),
                  .m0_ack(m0_ack), .m0_rdata(m0_rdata));
    wire        ps_wide;
    wire [31:0] ps_din32, ps_dout32;
    wire [3:0]  ps_be;
    ysd_sdram_arb arb (
        .clk(clk_ps), .rst(!rst_ps_n), .c_rd(ps_rd), .c_wr(ps_wr), .c_addr(ps_addr), .c_din(ps_din), .c_bw(ps_bw), .c_wide(ps_wide), .c_din32(ps_din32), .c_be(ps_be),
        .c_dout(ps_dout), .c_dout32(ps_dout32), .c_busy(ps_busy),
        .g_req(g_req), .g_we(g_we), .g_addr(g_addr), .g_din(g_din), .g_be(g_be), .g_ack(g_ack), .g_rdata(g_rdata), .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata),
        .m0_req(m0_req), .m0_we(m0_we), .m0_byte(m0_byte), .m0_addr(m0_addr), .m0_wdata(m0_wdata), .m0_ack(m0_ack), .m0_rdata(m0_rdata),
        .m1_req(x1_req), .m1_addr(x1_addr), .m1_ack(x1_ack), .m1_rdata(x1_rdata),
        .m2_req(x2_req), .m2_addr(x2_addr), .m2_ack(x2_ack), .m2_rdata(x2_rdata),
        .m3_req(m3_req), .m3_addr(m3_addr), .m3_din(m3_din), .m3_ack(m3_ack));
    wire        sd_cke, sd_cs_n, sd_ras_n, sd_cas_n, sd_we_n, dq_oe, m_oe;
    wire [3:0]  sd_dqm;
    wire [10:0] sd_a;
    wire [1:0]  sd_ba;
    wire [31:0] dq_o, m_o, dq_bus, m_err;
    assign dq_bus = dq_oe ? dq_o : (m_oe ? m_o : 32'hFFFFFFFF);
    sdram_ctl ctl (.clk(clk_ps), .rst_n(rst_ps_n), .rd(ps_rd), .wr(ps_wr), .addr(ps_addr), .din(ps_din), .bw(ps_bw), .wide(ps_wide), .din32(ps_din32), .be(ps_be), .dout(ps_dout), .dout32(ps_dout32), .busy(ps_busy),
                   .sd_cke(sd_cke), .sd_cs_n(sd_cs_n), .sd_ras_n(sd_ras_n), .sd_cas_n(sd_cas_n), .sd_we_n(sd_we_n), .sd_dqm(sd_dqm), .sd_a(sd_a), .sd_ba(sd_ba),
                   .dq_o(dq_o), .dq_oe(dq_oe), .dq_i(dq_bus));
    sdram_model mdl (.clk(clk_ps), .cs_n(sd_cs_n), .ras_n(sd_ras_n), .cas_n(sd_cas_n), .we_n(sd_we_n), .dqm(sd_dqm), .a(sd_a), .ba(sd_ba),
                     .dq_i(dq_bus), .dq_o(m_o), .dq_oe(m_oe), .errors(m_err));
    // the kanji image: SPI flash -> SDRAM, once the SDRAM is initialised
    reg ld_start = 1'b0, ld_started = 1'b0;
    always @(posedge clk_ps) begin
        ld_start <= 1'b0;
        if (!rst_ps_n) ld_started <= 1'b0;
        else if (ps_ready67 && !ld_started) begin ld_start <= 1'b1; ld_started <= 1'b1; end
    end
    wire fl_cs, fl_clk, fl_mosi, fl_miso;
    ysd8005_loader loader (
        .clk(clk_ps), .rst(!rst_ps_n), .start(ld_start), .j_flash(`KJ_FLASH), .j_psram(`KJ_PSRAM), .j_size(`KJ_SIZE), .j_magic(1'b1),
        .done(ld_done), .ok(kanji_ok), .fl_cs(fl_cs), .fl_clk(fl_clk), .fl_mosi(fl_mosi), .fl_miso(fl_miso),
        .wr(ld_wr), .wr_addr(ld_addr), .wr_data(ld_data), .busy(m3_req), .dbg());
    spiflash_model flash (.cs_n(fl_cs), .sck(fl_clk), .mosi(fl_mosi), .miso(fl_miso));
    // the panel: a model of the ILI9341 (+lcdfile=NAME: the last frame as a PPM file; every frame is counted)
    ili9341_sink #(.MADCTL(8'h28)) panel (.cs(lcd_cs), .rst(lcd_rst), .dc(lcd_dc), .sck(lcd_sck), .mosi(lcd_mosi));
endmodule

// A model of the ILI9341 for the test: the commands (DC = 0) and the data (DC = 1) at the rising edge of SCK; after the memory write (0x2C) the pixels of RGB565 fill a frame of 320 x 240;
// the frame is written as a PPM file (+lcdfile=NAME) and a line "LCD frame N" is printed.
module ili9341_sink #(parameter [7:0] MADCTL = 8'h28) (input wire cs, input wire rst, input wire dc, input wire sck, input wire mosi);
    reg [7:0]  sh = 8'd0;
    integer    nb = 0, nbytes = 0, ncmd = 0, frames = 0, pxb = 0, hdr = 0;
    reg        inpix = 1'b0, got_id = 1'b0, dcb = 1'b0;
    reg [7:0]  hib = 8'd0, lastcmd = 8'd0, madctl = 8'd0;
    reg [7:0]  img [0:230399];                         // 320 x 240 x 3
    integer    fd;
    reg [1023:0] fname;
    integer    have_file;
    initial have_file = $value$plusargs("lcdfile=%s", fname);
    integer i;
    always @(posedge sck) begin
        if (!cs) begin
            if (nb == 0) dcb = dc;
            sh = {sh[6:0], mosi};
            nb = nb + 1;
            if (nb == 8) begin
                nb = 0; nbytes = nbytes + 1;
                if (!dcb) begin ncmd = ncmd + 1; lastcmd = sh; if (sh == 8'h2C) begin inpix = 1'b1; pxb = 0; end else inpix = 1'b0; end
                else if (inpix) begin
                    if (!pxb[0]) hib = sh;
                    else begin
                        img[(pxb >> 1) * 3 + 0] = {hib[7:3], hib[7:5]};
                        img[(pxb >> 1) * 3 + 1] = {hib[2:0], sh[7:5], hib[2:1]};
                        img[(pxb >> 1) * 3 + 2] = {sh[4:0], sh[4:2]};
                    end
                    pxb = pxb + 1;
                    if (pxb == 153600) begin
                        inpix = 1'b0; frames = frames + 1;
                        $display("LCD frame %0d (commands %0d)", frames, ncmd);
                        if (have_file != 0) begin
                            fd = $fopen(fname, "wb");
                            $fwrite(fd, "P6\n320 240\n255\n");
                            for (i = 0; i < 230400; i = i + 1) $fwrite(fd, "%c", img[i]);
                            $fclose(fd);
                        end
                    end
                end else if (lastcmd == 8'h36) madctl = sh;
            end
        end
    end
endmodule
