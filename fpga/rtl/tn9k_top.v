// ============================================================
// YSD9000_poc  fpga/rtl/tn9k_top.v
// Version : 0.1.1
// Date    : 2026-10-22
// History :
//   0.1.1  2026-10-25  `RAM_SEQ_EN / `CPU_PF_EN (tn9k_cfg.vh, build.sh NOFEAT=1): a build without the RAM read-ahead / posted write and the CPU prefetch.
//   0.1.0  2026-10-12  Initial release.
//   0.1.1  2026-10-22  CPU_MERGE: the 4 MHz build merges the instruction fetch into the boundary state of the CPU, the 33.75 MHz build does not.
//   0.1.0  2026-10-19  YSD8005 kanji: the PSRAM arbiter (CPU, HDMI decoder, HDMI glyph engine, kanji loader) and the SPI flash with the kanji image.
// ============================================================
// Sipeed Tang Nano 9K: the YSD9000_poc machine.  27 MHz crystal -> 72 MHz (PSRAM) and 4 MHz (CPU, SoC: the clock of the specification);
// the fast build (`CPU_FAST) uses 67.5 MHz and 33.75 MHz.  RAM 512 KB in the PSRAM, boot ROM / boot RAM in block RAM,
// console = USB serial (9600 8N1, second port of the BL702), SD card in SPI mode.  LEDs (on = 1):
//   0 alive (blinks)  1 SYSTEM READY (PLL locked, reset released, PSRAM initialised)  2 SD card ready (steady) / initialisation failed (blinking)  3 SD busy / init  4 OS started (the boot loader wrote A4 to FFF04; out at the exit)  5 stopped (exit port, HALT or double fault)
`include "ysd8005_kanji.vh"
`include "tn9k_cfg.vh"
`ifndef RAM_SEQ_EN
`define RAM_SEQ_EN 1'b1
`endif
`ifndef CPU_PF_EN
`define CPU_PF_EN 1'b1
`endif                // `SD_WRITE_EN: 1'b1 (YSD8003A, the normal build) or 1'b0 (YSD8003, read only); `CPU_FAST: 1'b0 (4 MHz, the normal build) or 1'b1 (33.75 MHz); written by fpga/scripts/build.sh
module tn9k_top (
    input  wire        sys_clk,
    input  wire        sys_resetn,
    input  wire        uart_rx,
    output wire        uart_tx,
    output wire [5:0]  led,
    output wire        sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    output wire        sd_cs,
    output wire [1:0]  O_psram_ck,
    output wire [1:0]  O_psram_ck_n,
    inout  wire [1:0]  IO_psram_rwds,
    inout  wire [15:0] IO_psram_dq,
    output wire [1:0]  O_psram_reset_n,
    output wire [1:0]  O_psram_cs_n,
    output wire        tmds_clk_p,           // YSD8005 HDMI (DVI) output
    output wire        tmds_clk_n,
    output wire [2:0]  tmds_d_p,
    output wire [2:0]  tmds_d_n,
    output wire        flash_csb,            // the SPI flash of the board (MSPI pins, GPIO after the configuration): the kanji image of the HDMI screen
    output wire        flash_clk,
    output wire        flash_mosi,
    input  wire        flash_miso
);
    localparam FAST = `CPU_FAST;
    localparam [31:0] RAM_HZ = FAST ? 32'd67_500_000 : 32'd72_000_000;
    localparam [31:0] CPU_HZ = FAST ? 32'd33_750_000 : 32'd4_000_000;
    wire clk67, clk_p, clk, locked;                 // clk67: PSRAM (72 or 67.5 MHz);  clk: CPU and SoC (4 or 33.75 MHz)
    tn9k_pll #(.FAST(FAST)) pll (.clkin(sys_clk), .clkout(clk67), .clkoutp(clk_p), .clkoutd(clk), .lock(locked));

    reg [2:0]  btn;
    reg [15:0] por = 16'd0;
    always @(posedge clk) begin
        btn <= {btn[1:0], sys_resetn};
        if (!locked) por <= 16'd0;
        else if (por != 16'hFFFF) por <= por + 16'd1;
    end
    reg rst_n = 1'b0;
    always @(posedge clk) rst_n <= btn[2] && por == 16'hFFFF;
    reg [1:0] rst67 = 2'b00;                         // the same reset, released in the 67.5 MHz domain
    always @(posedge clk67) rst67 <= {rst67[0], rst_n};
    wire rst_n67 = rst67[1];
    assign O_psram_reset_n = {2{rst_n67}};
    assign O_psram_ck_n = 2'b11;

    wire        ram_req, ram_we, ram_byte, ram_ack;
    wire [19:0] ram_addr;
    wire [15:0] ram_wdata, ram_rdata;
    wire        ps_rd, ps_wr, ps_bw, ps_busy;
    wire [21:0] ps_addr;
    wire [15:0] ps_din, ps_dout;
    // SYSTEM READY (LED1): the PLL is locked, the reset is released and the PSRAM has finished its initialisation (the controller is busy until then)
    reg ps_ready67 = 1'b0;
    always @(posedge clk67) begin
        if (!rst_n67) ps_ready67 <= 1'b0;
        else if (!ps_busy) ps_ready67 <= 1'b1;
    end
    reg [1:0] ps_ready_s = 2'b00;                    // into the CPU clock domain
    always @(posedge clk) ps_ready_s <= {ps_ready_s[0], ps_ready67};
    wire sys_ready = rst_n & ps_ready_s[1];

    // PSRAM: master 0 the CPU (psram_if), master 1 the decoder of the HDMI screen, master 2 its glyph engine, master 3 the kanji loader (ysd_psram_arb.v)
    wire        m0_req, m0_we, m0_byte, m0_ack;
    wire [21:0] m0_addr;
    wire [15:0] m0_wdata, m0_rdata;
    wire        x1_req, x1_ack, x2_req, x2_ack;
    wire [21:0] x1_addr, x2_addr;
    wire [15:0] x1_rdata, x2_rdata;
    reg         m3_req = 1'b0;
    wire        m3_ack, ld_wr, ld_done, kanji_ok;
    wire [21:0] ld_addr;
    wire [7:0]  ld_data;
    reg  [21:0] m3_addr;
    reg  [7:0]  m3_din;
    always @(posedge clk67) begin                      // the loader's one-clock write pulse becomes a request that is held until the acknowledge
        if (m3_ack) m3_req <= 1'b0;
        if (ld_wr) begin m3_req <= 1'b1; m3_addr <= ld_addr; m3_din <= ld_data; end
    end
    psram_if #(.SEQ(!FAST && `RAM_SEQ_EN)) ram (.clk(clk67), .rst_n(rst_n67), .clk_c(clk), .req(ram_req), .we(ram_we), .isbyte(ram_byte), .addr(ram_addr), .wdata(ram_wdata),
                  .ack(ram_ack), .rdata(ram_rdata), .m0_req(m0_req), .m0_we(m0_we), .m0_byte(m0_byte), .m0_addr(m0_addr), .m0_wdata(m0_wdata),
                  .m0_ack(m0_ack), .m0_rdata(m0_rdata));
    ysd_psram_arb arb (
        .clk(clk67), .rst(!rst_n67), .c_rd(ps_rd), .c_wr(ps_wr), .c_addr(ps_addr), .c_din(ps_din), .c_bw(ps_bw), .c_dout(ps_dout), .c_busy(ps_busy),
        .m0_req(m0_req), .m0_we(m0_we), .m0_byte(m0_byte), .m0_addr(m0_addr), .m0_wdata(m0_wdata), .m0_ack(m0_ack), .m0_rdata(m0_rdata),
        .m1_req(x1_req), .m1_addr(x1_addr), .m1_ack(x1_ack), .m1_rdata(x1_rdata),
        .m2_req(x2_req), .m2_addr(x2_addr), .m2_ack(x2_ack), .m2_rdata(x2_rdata),
        .m3_req(m3_req), .m3_addr(m3_addr), .m3_din(m3_din), .m3_ack(m3_ack));
    PsramController #(.FREQ(RAM_HZ), .LATENCY(3)) psram (
        .clk(clk67), .clk_p(clk_p), .resetn(rst_n67), .read(ps_rd), .write(ps_wr), .addr(ps_addr), .din(ps_din), .byte_write(ps_bw),
        .dout(ps_dout), .busy(ps_busy), .O_psram_ck(O_psram_ck), .IO_psram_rwds(IO_psram_rwds), .IO_psram_dq(IO_psram_dq),
        .O_psram_cs_n(O_psram_cs_n));
    localparam [21:0] KJ_PSRAM_W = `KJ_PSRAM;
    localparam [18:0] KJ_SIZE_W  = `KJ_SIZE;
    // the kanji image is copied from the SPI flash to the PSRAM once the PSRAM is initialised (it is read by the HDMI screen only: the CPU cannot address it)
    reg ld_start = 1'b0, ld_started = 1'b0;
    always @(posedge clk67) begin
        ld_start <= 1'b0;
        if (!rst_n67) ld_started <= 1'b0;
        else if (ps_ready67 && !ld_started) begin ld_start <= 1'b1; ld_started <= 1'b1; end
    end
    wire fl_cs, fl_clk, fl_mosi;
    reg  fl_cs_r = 1'b1, fl_clk_r = 1'b0, fl_mosi_r = 1'b1;       // the pins are driven from registers of their own (the loader's logic is far from them)
    always @(posedge clk67) begin fl_cs_r <= fl_cs; fl_clk_r <= fl_clk; fl_mosi_r <= fl_mosi; end
    assign flash_csb = fl_cs_r;  assign flash_clk = fl_clk_r;  assign flash_mosi = fl_mosi_r;
    ysd8005_loader loader (
        .clk(clk67), .rst(!rst_n67), .start(ld_start), .j_flash(`KJ_FLASH), .j_psram(KJ_PSRAM_W), .j_size(KJ_SIZE_W), .j_magic(1'b1),
        .done(ld_done), .ok(kanji_ok), .fl_cs(fl_cs), .fl_clk(fl_clk), .fl_mosi(fl_mosi), .fl_miso(flash_miso),
        .wr(ld_wr), .wr_addr(ld_addr), .wr_data(ld_data), .busy(m3_req), .dbg());

    wire clk_pix, hlocked;                          // YSD8005: the pixel clock (25.2 MHz) from its own PLL
    wire [9:0] tmds_b, tmds_g, tmds_r;
    reg  [3:0] rpx = 4'hf;
    always @(posedge clk_pix or negedge hlocked) begin
        if (!hlocked) rpx <= 4'hf;
        else          rpx <= {rpx[2:0], 1'b0};
    end
    wire rst_pix = rpx[3];
    ysd8005_phy phy (
        .clkin(sys_clk), .clk_pix(clk_pix), .locked(hlocked), .rst_pix(rst_pix),
        .tmds_b(tmds_b), .tmds_g(tmds_g), .tmds_r(tmds_r),
        .tmds_clk_p(tmds_clk_p), .tmds_clk_n(tmds_clk_n), .tmds_d_p(tmds_d_p), .tmds_d_n(tmds_d_n)
    );

    wire       halted, done;
    wire [7:0] exit_code;
    wire [4:0] dbg;
    wire       os_run;
    ysd_soc #(.SD_WORD_PORT(1'b0), .ROM_FILE("bootrom.mem"), .BAUD_RST(FAST ? 16'd3515 : 16'd416), .PERIOD_RST(FAST ? 32'd337500 : 32'd40000), .FONT_FILE("ysd8005_font.hex"), .SD_WRITE_EN(`SD_WRITE_EN),
                .SD_SLOW_DIV(FAST ? 8'd41 : 8'd4), .SD_FAST_DIV(FAST ? 8'd1 : 8'd0), .CLK_HZ(CPU_HZ), .CPU_MERGE(!FAST), .RAM_POST(!FAST && `RAM_SEQ_EN), .CPU_PREFETCH(`CPU_PF_EN)) soc (
        .clk(clk), .rst_n(rst_n), .ram_req(ram_req), .ram_we(ram_we), .ram_byte(ram_byte), .ram_addr(ram_addr), .ram_wdata(ram_wdata),
        .ram_ack(ram_ack), .ram_rdata(ram_rdata), .ram_s_ok(1'b0), .ram_s_seq(1'b0), .ram_s_data(16'd0), .ram_s_idle(1'b0), .uart_txd(uart_tx), .uart_rxd(uart_rx), .sd_cs(sd_cs), .sd_clk(sd_clk),
        .sd_mosi(sd_mosi), .sd_miso(sd_miso), .clk_pix(clk_pix), .rst_pix(rst_pix), .pix_locked(hlocked),
        .clk_ps(clk67), .rst_ps(!rst_n67), .kanji_ok(kanji_ok),
        .x1_req(x1_req), .x1_addr(x1_addr), .x1_ack(x1_ack), .x1_rdata(x1_rdata), .x2_req(x2_req), .x2_addr(x2_addr), .x2_ack(x2_ack), .x2_rdata(x2_rdata), .g_ack(1'b0), .g_rdata(32'd0), .s_ack(1'b0), .s_rdata(32'd0),
        .tmds_b(tmds_b), .tmds_g(tmds_g), .tmds_r(tmds_r), .halted(halted), .done(done), .exit_code(exit_code), .dbg_state(dbg), .os_run(os_run),
        .dbg_pc(), .dbg_boundary());

    reg [24:0] hb;
    always @(posedge clk) begin
        hb <= hb + 25'd1;
    end
    // as on the sbc09 board: LED2 = the card is ready (steady) / failed (blinking), LED4 = the OS has been started (it goes out at the exit / shutdown)
    assign led = ~{halted | done, os_run, dbg[2], dbg[4] ? hb[FAST ? 22 : 19] : dbg[3], sys_ready, hb[FAST ? 24 : 21]};
endmodule
