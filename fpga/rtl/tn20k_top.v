// ============================================================
// YSD9000_poc  fpga/rtl/tn20k_top.v
// Version : 0.5.0
// Date    : 2026-12-13
// History :
//   0.5.0  2026-12-13  The LCD build has the kanji too: the SPI flash pins and the loader (`TN20K_KJ = HDMI or LCD), kanji_ok to the text screen of the panel.
//   0.4.0  2026-12-08  `TN20K_LCD (build20k.sh LCD=1; the other choice to TN20K_HDMI): the picture of the GPU on an SPI panel (ILI9341, ysd8009_lcd.v, docs/YSD8009.md) in place of the HDMI screen.  The SDRAM path (psram_if, arbiter, sdram_ctl) is the same; there is no pixel PLL, no TMDS, no kanji loader and no text screen.
//   0.2.1  2026-11-28  The HDMI pairs are true LVDS (TLVDS_OBUF, LVDS25), the pixel clock divider has CALIB 1 and the PLL DEVICE GW2AR-18C: as in the matenro system, whose HDMI picture was seen on a monitor on this board.
//   0.3.0  2026-11-28  `CPU_FAST (build20k.sh CPU_MHZ): 0 = the 4 MHz CPU clock of the specification (SDRAM 72 MHz, the default), 1 = 33.75 MHz (SDRAM 67.5 MHz); the parameters as in tn9k_top.v.
//   0.2.2  2026-11-28  The reset key S1 (pin 88).
//   0.2.0  2026-11-28  The HDMI screen (YSD8005) with the kanji image from the SPI flash: psram_if + the arbiter + sdram_ctl share the SDRAM between the CPU, the screen and the loader (`TN20K_HDMI = 1, the default); `TN20K_HDMI 0: the stage 1 machine (sdram_if, no screen).
//   0.1.0  2026-11-28  Initial release: the machine of the Tang Nano 9K (33.75 MHz build) on the Tang Nano 20K, with the YSD8007 NPU; RAM in the SDRAM of the package; no HDMI screen yet.
// ============================================================
// Sipeed Tang Nano 20K (GW2AR-LV18QN88C8/I7): the YSD9000_poc machine.  27 MHz crystal -> 67.5 MHz (SDRAM controller) and 33.75 MHz (CPU, SoC).
// RAM 512 KB in the 32 bit SDR SDRAM of the package (sdram_if.v), boot ROM / boot RAM in block RAM, console = the USB serial port of the BL616 (9600 8N1),
// SD card in SPI mode, the YSD8007 NPU (16 block RAMs).  LEDs (on = 1, the board's LEDs are low-active):
//   0 alive (blinks)  1 SYSTEM READY (PLL locked, reset released, SDRAM initialised)  2 SD card ready (steady) / initialisation failed (blinking)  3 SD busy / init  4 OS started  5 stopped (exit port, HALT or double fault)
// HDMI screen (YSD8005): 640 x 480 text, the kanji image is copied from the SPI flash (0x100000, as on the 9K: openFPGALoader -o 1048576) to the SDRAM at 0x200000 after the reset.
// The key S1 (pin 88, high when pressed: matenro's board test) resets the CPU and the SoC (the SDRAM, its controller and the kanji image stay).
`include "tn20k_cfg.vh"
`ifdef TN20K_HDMI
 `define TN20K_ARB
`endif
`ifdef TN20K_LCD
 `define TN20K_ARB
`endif
`ifdef TN20K_HDMI                                    // the kanji image (SPI flash -> SDRAM) is in both builds that have a screen
 `define TN20K_KJ
`endif
`ifdef TN20K_LCD
 `define TN20K_KJ
`endif
`ifndef LCD_MADCTL
 `define LCD_MADCTL 8'h28
`endif
`include "ysd8005_kanji.vh"
module tn20k_top (
    input  wire        sys_clk,
    input  wire        uart_rx,
    input  wire        s1,
    output wire        uart_tx,
    output wire [5:0]  led,
    output wire        sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    output wire        sd_cs,
`ifdef TN20K_HDMI
    output wire        tmds_clk_p,           // YSD8005 HDMI (DVI) output
    output wire        tmds_clk_n,
    output wire [2:0]  tmds_d_p,
    output wire [2:0]  tmds_d_n,
`endif
`ifdef TN20K_KJ
    output wire        flash_csb,            // the SPI flash of the board (MSPI pins, GPIO after the configuration): the kanji image of the screen
    output wire        flash_clk,
    output wire        flash_mosi,
    input  wire        flash_miso,
`endif
`ifdef TN20K_LCD
    output wire        lcd_cs,               // ILI9341 SPI panel (ysd8009_lcd.v)
    output wire        lcd_rst,
    output wire        lcd_dc,
    output wire        lcd_sck,
    output wire        lcd_mosi,
`endif
    // the SDRAM in the package (the pins are fixed by the device: no LOC)
    output wire        O_sdram_clk,
    output wire        O_sdram_cke,
    output wire        O_sdram_cs_n,
    output wire        O_sdram_cas_n,
    output wire        O_sdram_ras_n,
    output wire        O_sdram_wen_n,
    output wire [3:0]  O_sdram_dqm,
    output wire [10:0] O_sdram_addr,
    output wire [1:0]  O_sdram_ba,
    inout  wire [31:0] IO_sdram_dq
);
`ifdef TN20K_HDMI
    localparam HDMI = 1;
`else
    localparam HDMI = 0;
`endif
`ifdef TN20K_LCD
    localparam LCD = 1;
`else
    localparam LCD = 0;
`endif
`ifndef CPU_FAST
 `define CPU_FAST 1'b0
`endif
    localparam FAST = `CPU_FAST;                    // 0: CPU 4 MHz, SDRAM 72 MHz (the clock of the specification, as the Tang Nano 9K);  1: CPU 33.75 MHz, SDRAM 67.5 MHz
    localparam [31:0] CPU_HZ = FAST ? 32'd33_750_000 : 32'd4_000_000;
    wire clk67, clk_p, clk, locked;                 // clk67: SDRAM controller;  clk_p: SDRAM clock pin;  clk: CPU and SoC
    tn20k_pll #(.PSDA(`SDRAM_PSDA), .FAST(FAST)) pll (.clkin(sys_clk), .clkout(clk67), .clkoutp(clk_p), .clkoutd(clk), .lock(locked));

    reg [15:0] por = 16'd0;
    always @(posedge clk) begin
        if (!locked) por <= 16'd0;
        else if (por != 16'hFFFF) por <= por + 16'd1;
    end
    reg rst_ok = 1'b0;
    always @(posedge clk) rst_ok <= (por == 16'hFFFF);
    reg [1:0] rst67 = 2'b00;                         // the reset of the SDRAM side: released in the 67.5 MHz domain when the PLL is locked
    always @(posedge clk67) rst67 <= {rst67[0], locked};
    wire rst_n67 = rst67[1];

    wire        ram_req, ram_we, ram_byte, ram_ack;
    wire [19:0] ram_addr;
    wire [15:0] ram_wdata, ram_rdata;
    wire        sdr_ready67;                         // the SDRAM is initialised (clk67 domain)
    reg  [1:0]  sdr_ready_s = 2'b00;                 // into the CPU clock domain
    always @(posedge clk) sdr_ready_s <= {sdr_ready_s[0], sdr_ready67};
    wire sys_ready = rst_ok & sdr_ready_s[1];        // the SoC is held in reset until the SDRAM has been initialised
    reg [1:0]  s1_s = 2'b00;                         // the reset key S1: synchronised, and the reset is held for 2 ms after it is released (the contact bounces)
    reg [16:0] s1_h = 17'd0;
    always @(posedge clk) begin
        s1_s <= {s1_s[0], s1};
        if (s1_s[1]) s1_h <= 17'd0; else if (!s1_h[16]) s1_h <= s1_h + 17'd1;
    end
    wire rst_n = sys_ready & s1_h[16];

    wire        dq_oe;
    wire [31:0] dq_o;
    wire        sd_cke, sd_cs_n, sd_ras_n, sd_cas_n, sd_we_n;
    wire [3:0]  sd_dqm;
    wire [10:0] sd_a;
    wire [1:0]  sd_ba;
    wire        x1_req, x1_ack, x2_req, x2_ack, kanji_ok;
    wire        g_req, g_we, g_ack, s_req, s_ack;                 // the GPU YSD8008: its two wide masters of the SDRAM (ysd_sdram_arb.v)
    wire [21:0] g_addr, s_addr;
    wire [31:0] g_din, g_rdata, s_rdata;
    wire [3:0]  g_be;
    wire [21:0] x1_addr, x2_addr;
    wire [15:0] x1_rdata, x2_rdata;
    wire clk_pix, hlocked, rst_pix;
    wire [9:0] tmds_b, tmds_g, tmds_r;
    wire        s_go, s_take, s_seq, s_idle, s_ok;                 // the stream port of the NPU's DMA_IN (psram_if STREAM; s_ok = 0 without the HDMI path)
    wire [19:0] s_addr_w;
    wire [15:0] s_len, s_data;
`ifdef TN20K_ARB                                     // (preprocessor, not generate: the instance names stay flat for the timing constraints: phy/pll, phy/hdiv)
        // SDRAM: master 0 the CPU (psram_if), master 1 the decoder of the HDMI screen, master 2 its glyph engine, master 3 the kanji loader (ysd_psram_arb.v)
        wire        m0_req, m0_we, m0_byte, m0_ack, ps_rd, ps_wr, ps_bw, ps_busy;
        wire [21:0] m0_addr, ps_addr;
        wire [15:0] m0_wdata, m0_rdata, ps_din, ps_dout;
        reg         m3_req = 1'b0;
        wire        m3_ack, ld_wr, ld_done;
        wire [21:0] ld_addr;
        wire [7:0]  ld_data;
        reg  [21:0] m3_addr;
        reg  [7:0]  m3_din;
        always @(posedge clk67) begin                    // the loader's one-clock write pulse becomes a request that is held until the acknowledge
            if (m3_ack) m3_req <= 1'b0;
            if (ld_wr) begin m3_req <= 1'b1; m3_addr <= ld_addr; m3_din <= ld_data; end
        end
        reg ready67 = 1'b0;
        always @(posedge clk67) begin
            if (!rst_n67) ready67 <= 1'b0;
            else if (!ps_busy) ready67 <= 1'b1;
        end
        assign sdr_ready67 = ready67;
        assign s_ok = 1'b1;
    psram_if #(.SEQ(1'b0), .STREAM(1'b1)) ram (.s_go(s_go), .s_addr(s_addr_w), .s_len(s_len), .s_take(s_take), .s_seq(s_seq), .s_data(s_data), .s_idle(s_idle), .clk(clk67), .rst_n(rst_n67), .clk_c(clk), .req(ram_req), .we(ram_we), .isbyte(ram_byte), .addr(ram_addr), .wdata(ram_wdata),
                      .ack(ram_ack), .rdata(ram_rdata), .m0_req(m0_req), .m0_we(m0_we), .m0_byte(m0_byte), .m0_addr(m0_addr), .m0_wdata(m0_wdata),
                      .m0_ack(m0_ack), .m0_rdata(m0_rdata));
        wire        ps_wide;
        wire [31:0] ps_din32, ps_dout32;
        wire [3:0]  ps_be;
        ysd_sdram_arb arb (
            .clk(clk67), .rst(!rst_n67), .c_rd(ps_rd), .c_wr(ps_wr), .c_addr(ps_addr), .c_din(ps_din), .c_bw(ps_bw), .c_wide(ps_wide), .c_din32(ps_din32), .c_be(ps_be),
            .c_dout(ps_dout), .c_dout32(ps_dout32), .c_busy(ps_busy),
            .g_req(g_req), .g_we(g_we), .g_addr(g_addr), .g_din(g_din), .g_be(g_be), .g_ack(g_ack), .g_rdata(g_rdata), .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata),
            .m0_req(m0_req), .m0_we(m0_we), .m0_byte(m0_byte), .m0_addr(m0_addr), .m0_wdata(m0_wdata), .m0_ack(m0_ack), .m0_rdata(m0_rdata),
            .m1_req(x1_req), .m1_addr(x1_addr), .m1_ack(x1_ack), .m1_rdata(x1_rdata),
            .m2_req(x2_req), .m2_addr(x2_addr), .m2_ack(x2_ack), .m2_rdata(x2_rdata),
            .m3_req(m3_req), .m3_addr(m3_addr), .m3_din(m3_din), .m3_ack(m3_ack));
`ifndef SDRAM_OPEN
 `define SDRAM_OPEN 1'b1
`endif
        sdram_ctl #(.OPEN(`SDRAM_OPEN), .INIT_CLKS(FAST ? 13500 : 14400)) ctl (.clk(clk67), .rst_n(rst_n67), .rd(ps_rd), .wr(ps_wr), .addr(ps_addr), .din(ps_din), .bw(ps_bw), .wide(ps_wide), .din32(ps_din32), .be(ps_be), .dout(ps_dout), .dout32(ps_dout32), .busy(ps_busy),
                       .sd_cke(sd_cke), .sd_cs_n(sd_cs_n), .sd_ras_n(sd_ras_n), .sd_cas_n(sd_cas_n), .sd_we_n(sd_we_n), .sd_dqm(sd_dqm), .sd_a(sd_a), .sd_ba(sd_ba),
                       .dq_o(dq_o), .dq_oe(dq_oe), .dq_i(IO_sdram_dq));
`ifdef TN20K_KJ
        // the kanji image is copied from the SPI flash to the SDRAM once the SDRAM is initialised (it is read by the screen only: the CPU cannot address it)
        reg ld_start = 1'b0, ld_started = 1'b0;
        always @(posedge clk67) begin
            ld_start <= 1'b0;
            if (!rst_n67) ld_started <= 1'b0;
            else if (ready67 && !ld_started) begin ld_start <= 1'b1; ld_started <= 1'b1; end
        end
        localparam [18:0] KJ_SIZE_W = `KJ_SIZE;
        wire fl_cs, fl_clk, fl_mosi;
        reg  fl_cs_r = 1'b1, fl_clk_r = 1'b0, fl_mosi_r = 1'b1;       // the pins are driven from registers of their own
        always @(posedge clk67) begin fl_cs_r <= fl_cs; fl_clk_r <= fl_clk; fl_mosi_r <= fl_mosi; end
        assign flash_csb = fl_cs_r;  assign flash_clk = fl_clk_r;  assign flash_mosi = fl_mosi_r;
        ysd8005_loader loader (
            .clk(clk67), .rst(!rst_n67), .start(ld_start), .j_flash(`KJ_FLASH), .j_psram(`KJ_PSRAM), .j_size(KJ_SIZE_W), .j_magic(1'b1),
            .done(ld_done), .ok(kanji_ok), .fl_cs(fl_cs), .fl_clk(fl_clk), .fl_mosi(fl_mosi), .fl_miso(flash_miso),
            .wr(ld_wr), .wr_addr(ld_addr), .wr_data(ld_data), .busy(m3_req), .dbg());
`else                                               // no screen: no kanji image
        assign ld_wr = 1'b0; assign ld_addr = 22'd0; assign ld_data = 8'd0; assign ld_done = 1'b0; assign kanji_ok = 1'b0;
`endif
`ifdef TN20K_HDMI
        // YSD8005: the pixel clock (25.2 MHz) from its own PLL
        reg  [3:0] rpx = 4'hf;
        always @(posedge clk_pix or negedge hlocked) begin
            if (!hlocked) rpx <= 4'hf;
            else          rpx <= {rpx[2:0], 1'b0};
        end
        assign rst_pix = rpx[3];
        ysd8005_phy #(.TLVDS(1'b1), .CALIB(1'b1), .DEVICE("GW2AR-18C")) phy (       // (as on a board that shows a picture: matenro's hdmi_phy20.v)
            .clkin(sys_clk), .clk_pix(clk_pix), .locked(hlocked), .rst_pix(rst_pix),
            .tmds_b(tmds_b), .tmds_g(tmds_g), .tmds_r(tmds_r),
            .tmds_clk_p(tmds_clk_p), .tmds_clk_n(tmds_clk_n), .tmds_d_p(tmds_d_p), .tmds_d_n(tmds_d_n));
`else                                               // the SPI panel: no pixel clock, no TMDS
        assign clk_pix = 1'b0; assign hlocked = 1'b0; assign rst_pix = 1'b1;
`endif
`else                                                 // stage 1: the SoC's RAM port straight on the SDRAM, no screen
        assign s_ok = 1'b0; assign s_seq = 1'b0; assign s_data = 16'd0; assign s_idle = 1'b0;
        wire rdy;
        sdram_if #(.INIT_CLKS(FAST ? 13500 : 14400)) ram (.clk(clk67), .rst_n(rst_n67), .clk_c(clk), .req(ram_req), .we(ram_we), .isbyte(ram_byte), .addr(ram_addr), .wdata(ram_wdata),
                      .ack(ram_ack), .rdata(ram_rdata), .ready(rdy), .sd_cke(sd_cke), .sd_cs_n(sd_cs_n), .sd_ras_n(sd_ras_n), .sd_cas_n(sd_cas_n),
                      .sd_we_n(sd_we_n), .sd_dqm(sd_dqm), .sd_a(sd_a), .sd_ba(sd_ba), .dq_o(dq_o), .dq_oe(dq_oe), .dq_i(IO_sdram_dq));
        assign sdr_ready67 = rdy;
        assign x1_req = 1'b0; assign x1_addr = 22'd0; assign x2_req = 1'b0; assign x2_addr = 22'd0; assign kanji_ok = 1'b0;
        assign g_ack = 1'b0; assign g_rdata = 32'd0; assign s_ack = 1'b0; assign s_rdata = 32'd0;
        assign clk_pix = 1'b0; assign hlocked = 1'b0; assign rst_pix = 1'b1;
`endif
    assign IO_sdram_dq   = dq_oe ? dq_o : 32'bz;
    assign O_sdram_clk   = clk_p;
    assign O_sdram_cke   = sd_cke;
    assign O_sdram_cs_n  = sd_cs_n;
    assign O_sdram_cas_n = sd_cas_n;
    assign O_sdram_ras_n = sd_ras_n;
    assign O_sdram_wen_n = sd_we_n;
    assign O_sdram_dqm   = sd_dqm;
    assign O_sdram_addr  = sd_a;
    assign O_sdram_ba    = sd_ba;

    wire       l_cs, l_rst, l_dc, l_sck, l_mosi;
    wire       halted, done;
    wire [7:0] exit_code;
    wire [4:0] dbg;
    wire       os_run;
    wire       soc_txd;
    wire [15:0] dbg_pc;
    wire        dbg_bd;
    ysd_soc #(.ROM_FILE("bootrom.mem"), .BAUD_RST(FAST ? 16'd3515 : 16'd416), .PERIOD_RST(FAST ? 32'd337500 : 32'd40000), .FONT_FILE("ysd8005_font.hex"), .SD_WRITE_EN(`SD_WRITE_EN),
                .SD_SLOW_DIV(FAST ? 8'd41 : 8'd4), .SD_FAST_DIV(FAST ? 8'd1 : 8'd0), .CLK_HZ(CPU_HZ), .CPU_MERGE(!FAST), .RAM_POST(1'b0), .CPU_PREFETCH(1'b1), .HDMI(HDMI), .LCD(LCD), .LCD_CLK_HZ(FAST ? 32'd67_500_000 : 32'd72_000_000), .LCD_SPI_HALF(3), .LCD_MADCTL(`LCD_MADCTL), .GPU(1'b1), .NPU(1'b1)) soc (
        .clk(clk), .rst_n(rst_n), .ram_req(ram_req), .ram_we(ram_we), .ram_byte(ram_byte), .ram_addr(ram_addr), .ram_wdata(ram_wdata),
        .ram_ack(ram_ack), .ram_rdata(ram_rdata), .ram_s_go(s_go), .ram_s_addr(s_addr_w), .ram_s_len(s_len), .ram_s_take(s_take), .ram_s_ok(s_ok), .ram_s_seq(s_seq), .ram_s_data(s_data), .ram_s_idle(s_idle), .uart_txd(soc_txd), .uart_rxd(uart_rx), .sd_cs(sd_cs), .sd_clk(sd_clk),
        .sd_mosi(sd_mosi), .sd_miso(sd_miso), .clk_pix(clk_pix), .rst_pix(rst_pix), .pix_locked(hlocked),
        .clk_ps(clk67), .rst_ps(!rst_n67), .kanji_ok(kanji_ok),
        .x1_req(x1_req), .x1_addr(x1_addr), .x1_ack(x1_ack), .x1_rdata(x1_rdata), .x2_req(x2_req), .x2_addr(x2_addr), .x2_ack(x2_ack), .x2_rdata(x2_rdata),
        .g_req(g_req), .g_we(g_we), .g_addr(g_addr), .g_din(g_din), .g_be(g_be), .g_ack(g_ack), .g_rdata(g_rdata), .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata),
        .tmds_b(tmds_b), .tmds_g(tmds_g), .tmds_r(tmds_r), .halted(halted), .done(done), .exit_code(exit_code), .dbg_state(dbg), .os_run(os_run),
        .dbg_pc(dbg_pc), .dbg_boundary(dbg_bd),
        .lcd_cs(l_cs), .lcd_rst(l_rst), .lcd_dc(l_dc), .lcd_sck(l_sck), .lcd_mosi(l_mosi));
`ifdef TN20K_LCD
    assign lcd_cs = l_cs;  assign lcd_rst = l_rst;  assign lcd_dc = l_dc;  assign lcd_sck = l_sck;  assign lcd_mosi = l_mosi;
`endif
`ifdef TN20K_DBG                                       // a debug build: the UART line shows the PC and the state of the CPU (ysd_dbgtx.v) instead of the console
    ysd_dbgtx #(.DIV(FAST ? 3516 : 417), .TICK(FAST ? 8437500 : 1000000)) dbgtx (.clk(clk), .v(dbg_pc), .f({halted, done, os_run, dbg[4:0], sys_ready, 3'd0, sdr_ready_s[1], dbg_bd}), .tx(uart_tx));
`else
    assign uart_tx = soc_txd;
`endif

    reg [24:0] hb;
    always @(posedge clk) hb <= hb + 25'd1;
    assign led = ~{halted | done, os_run, dbg[2], dbg[4] ? hb[FAST ? 22 : 19] : dbg[3], sys_ready, hb[FAST ? 24 : 21]};
endmodule
