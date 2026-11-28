// ============================================================
// YSD9000_poc  fpga/rtl/tn20k_top.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release: the machine of the Tang Nano 9K (33.75 MHz build) on the Tang Nano 20K, with the YSD8007 NPU; RAM in the SDRAM of the package; no HDMI screen yet.
// ============================================================
// Sipeed Tang Nano 20K (GW2AR-LV18QN88C8/I7): the YSD9000_poc machine.  27 MHz crystal -> 67.5 MHz (SDRAM controller) and 33.75 MHz (CPU, SoC).
// RAM 512 KB in the 32 bit SDR SDRAM of the package (sdram_if.v), boot ROM / boot RAM in block RAM, console = the USB serial port of the BL616 (9600 8N1),
// SD card in SPI mode, the YSD8007 NPU (16 block RAMs).  LEDs (on = 1, the board's LEDs are low-active):
//   0 alive (blinks)  1 SYSTEM READY (PLL locked, reset released, SDRAM initialised)  2 SD card ready (steady) / initialisation failed (blinking)  3 SD busy / init  4 OS started  5 stopped (exit port, HALT or double fault)
// Not here yet: the HDMI screen (YSD8005; the 20K has the connector and the 13 block RAMs it needs: the SoC parameter HDMI = 1 and a share of the SDRAM for its readers),
// a reset button (the polarity of the keys S1 / S2 is not checked).
`include "tn20k_cfg.vh"
module tn20k_top (
    input  wire        sys_clk,
    input  wire        uart_rx,
    output wire        uart_tx,
    output wire [5:0]  led,
    output wire        sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    output wire        sd_cs,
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
    localparam [31:0] CPU_HZ = 32'd33_750_000;
    wire clk67, clk_p, clk, locked;                 // clk67: SDRAM controller;  clk_p: SDRAM clock pin;  clk: CPU and SoC
    tn20k_pll #(.PSDA(`SDRAM_PSDA)) pll (.clkin(sys_clk), .clkout(clk67), .clkoutp(clk_p), .clkoutd(clk), .lock(locked));

    reg [15:0] por = 16'd0;
    always @(posedge clk) begin
        if (!locked) por <= 16'd0;
        else if (por != 16'hFFFF) por <= por + 16'd1;
    end
    reg rst_ok = 1'b0;
    always @(posedge clk) rst_ok <= (por == 16'hFFFF);
    reg [1:0] rst67 = 2'b00;                         // the reset of the SDRAM controller: released in the 67.5 MHz domain when the PLL is locked
    always @(posedge clk67) rst67 <= {rst67[0], locked};
    wire rst_n67 = rst67[1];

    wire        ram_req, ram_we, ram_byte, ram_ack;
    wire [18:0] ram_addr;
    wire [15:0] ram_wdata, ram_rdata;
    wire        sd_ready67;
    reg  [1:0]  sd_ready_s = 2'b00;                  // into the CPU clock domain
    always @(posedge clk) sd_ready_s <= {sd_ready_s[0], sd_ready67};
    wire sys_ready = rst_ok & sd_ready_s[1];         // the SoC is held in reset until the SDRAM has been initialised
    wire rst_n = sys_ready;

    wire        dq_oe;
    wire [31:0] dq_o;
    wire        sd_cke, sd_cs_n, sd_ras_n, sd_cas_n, sd_we_n;
    wire [3:0]  sd_dqm;
    wire [10:0] sd_a;
    wire [1:0]  sd_ba;
    sdram_if ram (.clk(clk67), .rst_n(rst_n67), .clk_c(clk), .req(ram_req), .we(ram_we), .isbyte(ram_byte), .addr(ram_addr), .wdata(ram_wdata),
                  .ack(ram_ack), .rdata(ram_rdata), .ready(sd_ready67), .sd_cke(sd_cke), .sd_cs_n(sd_cs_n), .sd_ras_n(sd_ras_n), .sd_cas_n(sd_cas_n),
                  .sd_we_n(sd_we_n), .sd_dqm(sd_dqm), .sd_a(sd_a), .sd_ba(sd_ba), .dq_o(dq_o), .dq_oe(dq_oe), .dq_i(IO_sdram_dq));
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

    wire       halted, done;
    wire [7:0] exit_code;
    wire [4:0] dbg;
    wire       os_run;
    ysd_soc #(.ROM_FILE("bootrom.mem"), .BAUD_RST(16'd3515), .PERIOD_RST(32'd337500), .FONT_FILE("ysd8005_font.hex"), .SD_WRITE_EN(`SD_WRITE_EN),
                .SD_SLOW_DIV(8'd41), .SD_FAST_DIV(8'd1), .CLK_HZ(CPU_HZ), .CPU_MERGE(1'b0), .RAM_POST(1'b0), .CPU_PREFETCH(1'b1), .HDMI(1'b0), .NPU(1'b1)) soc (
        .clk(clk), .rst_n(rst_n), .ram_req(ram_req), .ram_we(ram_we), .ram_byte(ram_byte), .ram_addr(ram_addr), .ram_wdata(ram_wdata),
        .ram_ack(ram_ack), .ram_rdata(ram_rdata), .uart_txd(uart_tx), .uart_rxd(uart_rx), .sd_cs(sd_cs), .sd_clk(sd_clk),
        .sd_mosi(sd_mosi), .sd_miso(sd_miso), .clk_pix(1'b0), .rst_pix(1'b1), .pix_locked(1'b0),
        .clk_ps(clk67), .rst_ps(!rst_n67), .kanji_ok(1'b0),
        .x1_req(), .x1_addr(), .x1_ack(1'b0), .x1_rdata(16'd0), .x2_req(), .x2_addr(), .x2_ack(1'b0), .x2_rdata(16'd0),
        .tmds_b(), .tmds_g(), .tmds_r(), .halted(halted), .done(done), .exit_code(exit_code), .dbg_state(dbg), .os_run(os_run),
        .dbg_pc(), .dbg_boundary());

    reg [24:0] hb;
    always @(posedge clk) hb <= hb + 25'd1;
    assign led = ~{halted | done, os_run, dbg[2], dbg[4] ? hb[22] : dbg[3], sys_ready, hb[24]};
endmodule
