// ============================================================
// YSD9000_poc  fpga/rtl/psram_if.v
// Version : 0.1.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
// ============================================================
// The SoC's RAM port (word read / word write / byte write) on the PSRAM controller of vendor/psram.
// The SoC runs on clk_c (4 MHz, or 33.75 MHz in the fast build), the controller on clk (72 MHz or 67.5 MHz, the same PLL, an integer ratio of 18 or 2).  The request is a level held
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
    output reg         ps_rd,
    output reg         ps_wr,
    output reg  [21:0] ps_addr,
    output reg  [15:0] ps_din,
    output reg         ps_bw,
    input  wire [15:0] ps_dout,
    input  wire        ps_busy
);
    localparam S_IDLE = 3'd0, S_ISSUE = 3'd1, S_W1 = 3'd2, S_WAIT = 3'd3, S_DONE = 3'd4;
    reg [2:0] st;
    reg       w, done;
    reg [1:0] req_s;
    always @(posedge clk) begin
        req_s <= {req_s[0], req};
        ps_rd <= 1'b0; ps_wr <= 1'b0;
        if (!rst_n) begin st <= S_IDLE; done <= 1'b0; end
        else case (st)
            S_IDLE: if (req_s[1] && !ps_busy) begin
                ps_addr <= {3'b0, addr}; ps_din <= wdata; ps_bw <= isbyte; w <= we; st <= S_ISSUE;
            end
            S_ISSUE: begin ps_rd <= !w; ps_wr <= w; st <= S_W1; end
            S_W1: st <= S_WAIT;                       // the controller has seen the request
            S_WAIT: if (!ps_busy) begin rdata <= ps_dout; done <= 1'b1; st <= S_DONE; end   // busy rose, and falls when the access is done
            S_DONE: if (!req_s[1]) begin done <= 1'b0; st <= S_IDLE; end
            default: st <= S_IDLE;
        endcase
    end
    reg [1:0] ack_s;
    always @(posedge clk_c) ack_s <= {ack_s[0], done};
    assign ack = ack_s[1];
endmodule
