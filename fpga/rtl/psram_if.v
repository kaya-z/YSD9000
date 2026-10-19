// ============================================================
// YSD9000_poc  fpga/rtl/psram_if.v
// Version : 0.1.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
//   0.1.0  2026-10-19  Master 0 of the PSRAM arbiter (the HDMI screen reads the kanji image from the PSRAM too).
// ============================================================
// The SoC's RAM port (word read / word write / byte write) as master 0 of the PSRAM arbiter (ysd_psram_arb.v), which shares the PSRAM controller
// of vendor/psram with the HDMI screen.
// The SoC runs on clk_c (4 MHz, or 33.75 MHz in the fast build), the arbiter on clk (72 MHz or 67.5 MHz, the same PLL, an integer ratio of 18 or 2).  The request is a level held
// until the acknowledge: req / addr / wdata / we / isbyte are stable while req is high; `ack` is a level that falls after req fell.
module psram_if (
    input  wire        clk,             // 72 MHz (67.5 MHz in the fast build)
    input  wire        rst_n,
    input  wire        clk_c,           // 4 MHz (33.75 MHz in the fast build)
    input  wire        req,
    input  wire        we,
    input  wire        isbyte,
    input  wire [18:0] addr,
    input  wire [15:0] wdata,
    output wire        ack,
    output reg  [15:0] rdata,
    // master 0 of the arbiter
    output reg         m0_req,
    output reg         m0_we,
    output reg         m0_byte,
    output reg  [21:0] m0_addr,
    output reg  [15:0] m0_wdata,
    input  wire        m0_ack,
    input  wire [15:0] m0_rdata
);
    localparam S_IDLE = 2'd0, S_WAIT = 2'd1, S_DONE = 2'd2;
    reg [1:0] st;
    reg       done;
    reg [1:0] req_s;
    always @(posedge clk) begin
        req_s <= {req_s[0], req};
        if (!rst_n) begin st <= S_IDLE; done <= 1'b0; m0_req <= 1'b0; end
        else case (st)
            S_IDLE: if (req_s[1]) begin
                m0_addr <= {3'b0, addr}; m0_wdata <= wdata; m0_byte <= isbyte; m0_we <= we; m0_req <= 1'b1; st <= S_WAIT;
            end
            S_WAIT: if (m0_ack) begin m0_req <= 1'b0; rdata <= m0_rdata; done <= 1'b1; st <= S_DONE; end
            S_DONE: if (!req_s[1]) begin done <= 1'b0; st <= S_IDLE; end
            default: st <= S_IDLE;
        endcase
    end
    reg [1:0] ack_s;
    always @(posedge clk_c) ack_s <= {ack_s[0], done};
    assign ack = ack_s[1];
endmodule
