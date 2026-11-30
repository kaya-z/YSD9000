// ============================================================
// YSD9000_poc  fpga/sim/soc_ps.v
// Version : 0.1.0
// Date    : 2026-10-22
// History :
//   0.1.0  2026-10-20  Initial release.
//   0.1.0  2026-10-22  Parameter RAM_SEQ (psram_if SEQ).
//   0.1.0  2026-10-22  Parameter CPU_PREFETCH (the CPU prefetch of one word; 0 gives the numbers that tn9k.tim describes exactly).
// ============================================================
// ysd_soc with the RAM path of the board: psram_if (CPU clock -> PSRAM clock), the arbiter (CPU, HDMI decoder, HDMI glyph engine) and a model of the PSRAM
// controller (psram_model.v), the PSRAM clock 18 times the CPU clock as on the board (72 / 4 MHz).  Used to measure the memory timing of the board
// (docs/MEMTIMING.md); the testbench (tb_soc.cpp, -DPS_MODEL) drives clk and clk_ps.
module ysd_soc_ps #(
    parameter ROM_FILE = "bootrom.mem",
    parameter [15:0] BAUD_RST = 16'd416,
    parameter [31:0] PERIOD_RST = 32'd40000,
    parameter FONT_FILE = "ysd8005_font.hex",
    parameter ROM_FOLD = 1'b1,
    parameter SD_WRITE_EN = 1'b1,
    parameter [7:0] SD_SLOW_DIV = 8'd4,
    parameter [7:0] SD_FAST_DIV = 8'd0,
    parameter [31:0] CLK_HZ = 32'd4000000,
    parameter CPU_PREFETCH = 1'b1,
    parameter RAM_SEQ = 1'b1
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
    wire        ram_req, ram_we, ram_byte, ram_ack;
    wire [19:0] ram_addr;
    wire [15:0] ram_wdata, ram_rdata;
    wire        x1_req, x1_ack, x2_req, x2_ack;
    wire [21:0] x1_addr, x2_addr;
    wire [15:0] x1_rdata, x2_rdata;
    reg [1:0] rs = 2'b00;
    always @(posedge clk_ps) rs <= {rs[0], rst_n};
    wire rst_ps_n = rs[1];
    ysd_soc #(.ROM_FILE(ROM_FILE), .BAUD_RST(BAUD_RST), .PERIOD_RST(PERIOD_RST), .FONT_FILE(FONT_FILE), .ROM_FOLD(ROM_FOLD), .SD_WRITE_EN(SD_WRITE_EN),
              .SD_SLOW_DIV(SD_SLOW_DIV), .SD_FAST_DIV(SD_FAST_DIV), .CLK_HZ(CLK_HZ), .CPU_PREFETCH(CPU_PREFETCH), .RAM_POST(RAM_SEQ)) soc (
        .clk(clk), .rst_n(rst_n), .ram_req(ram_req), .ram_we(ram_we), .ram_byte(ram_byte), .ram_addr(ram_addr), .ram_wdata(ram_wdata),
        .ram_ack(ram_ack), .ram_rdata(ram_rdata), .ram_s_ok(1'b0), .ram_s_seq(1'b0), .ram_s_data(16'd0), .ram_s_idle(1'b0), .uart_txd(uart_txd), .uart_rxd(uart_rxd), .sd_cs(sd_cs), .sd_clk(sd_clk), .sd_mosi(sd_mosi),
        .sd_miso(sd_miso), .clk_pix(clk_pix), .rst_pix(rst_pix), .pix_locked(pix_locked), .clk_ps(clk_ps), .rst_ps(!rst_ps_n), .kanji_ok(1'b0),
        .x1_req(x1_req), .x1_addr(x1_addr), .x1_ack(x1_ack), .x1_rdata(x1_rdata), .x2_req(x2_req), .x2_addr(x2_addr), .x2_ack(x2_ack), .x2_rdata(x2_rdata), .g_ack(1'b0), .g_rdata(32'd0), .s_ack(1'b0), .s_rdata(32'd0),
        .tmds_b(tmds_b), .tmds_g(tmds_g), .tmds_r(tmds_r), .halted(halted), .done(done), .exit_code(exit_code), .dbg_state(dbg_state), .os_run(os_run),
        .dbg_pc(dbg_pc), .dbg_boundary(dbg_boundary));
    wire        m0_req, m0_we, m0_byte, m0_ack;
    wire [21:0] m0_addr;
    wire [15:0] m0_wdata, m0_rdata;
    wire        ps_rd, ps_wr, ps_bw, ps_busy;
    wire [21:0] ps_addr;
    wire [15:0] ps_din, ps_dout;
    psram_if #(.SEQ(RAM_SEQ)) ram (.clk(clk_ps), .rst_n(rst_ps_n), .clk_c(clk), .req(ram_req), .we(ram_we), .isbyte(ram_byte), .addr(ram_addr), .wdata(ram_wdata),
                  .ack(ram_ack), .rdata(ram_rdata), .m0_req(m0_req), .m0_we(m0_we), .m0_byte(m0_byte), .m0_addr(m0_addr), .m0_wdata(m0_wdata),
                  .m0_ack(m0_ack), .m0_rdata(m0_rdata));
    ysd_psram_arb arb (
        .clk(clk_ps), .rst(!rst_ps_n), .c_rd(ps_rd), .c_wr(ps_wr), .c_addr(ps_addr), .c_din(ps_din), .c_bw(ps_bw), .c_dout(ps_dout), .c_busy(ps_busy),
        .m0_req(m0_req), .m0_we(m0_we), .m0_byte(m0_byte), .m0_addr(m0_addr), .m0_wdata(m0_wdata), .m0_ack(m0_ack), .m0_rdata(m0_rdata),
        .m1_req(x1_req), .m1_addr(x1_addr), .m1_ack(x1_ack), .m1_rdata(x1_rdata),
        .m2_req(x2_req), .m2_addr(x2_addr), .m2_ack(x2_ack), .m2_rdata(x2_rdata),
        .m3_req(1'b0), .m3_addr(22'd0), .m3_din(8'd0), .m3_ack());
    PsramController psram (.clk(clk_ps), .clk_p(clk_ps), .resetn(rst_ps_n), .read(ps_rd), .write(ps_wr), .addr(ps_addr), .din(ps_din), .byte_write(ps_bw),
                           .dout(ps_dout), .busy(ps_busy), .O_psram_ck(), .IO_psram_rwds(), .IO_psram_dq(), .O_psram_cs_n());
endmodule
