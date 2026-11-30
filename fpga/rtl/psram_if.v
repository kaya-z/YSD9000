// ============================================================
// YSD9000_poc  fpga/rtl/psram_if.v
// Version : 0.3.0
// Date    : 2026-12-01
// History :
//   0.3.0  2026-12-01  Parameter STREAM: the stream port of the NPU's DMA_IN (s_*): after s_go the words from s_addr are read one after the other (s_len of them, the CPU goes first between two words) and
//                      handed to the CPU clock side by a toggle (s_seq); the other side takes a word with s_take <= s_seq.  No request / acknowledge round trip per word (docs/NPU_LLM.md 5.3).
//   0.1.0  2026-10-12  Initial release.
//   0.2.0  2026-10-22  Parameter SEQ: the acknowledge goes through one flip-flop (the two clocks come from the same PLL: the path is timed) instead of two, and the word after a read is read too
//                      (one word, tagged with its address; a write or a read of another word drops it), so the next sequential read is answered without a PSRAM access.
//   0.1.0  2026-10-19  Master 0 of the PSRAM arbiter (the HDMI screen reads the kanji image from the PSRAM too).
// ============================================================
// The SoC's RAM port (word read / word write / byte write) as master 0 of the PSRAM arbiter (ysd_psram_arb.v), which shares the PSRAM controller
// of vendor/psram with the HDMI screen.
// The SoC runs on clk_c (4 MHz, or 33.75 MHz in the fast build), the arbiter on clk (72 MHz or 67.5 MHz, the same PLL, an integer ratio of 18 or 2).  The request is a level held
// until the acknowledge: req / addr / wdata / we / isbyte are stable while req is high; `ack` is a level that falls after req fell.
module psram_if #(
    parameter SEQ = 1'b1,               // 1: one flip-flop for the acknowledge and the read-ahead word; 0: as in version 0.1.0
    parameter STREAM = 1'b0             // 1: the stream port s_* works; 0: it does nothing (s_idle = 1, s_seq = 0)
) (
    input  wire        clk,             // 72 MHz (67.5 MHz in the fast build)
    input  wire        rst_n,
    input  wire        clk_c,           // 4 MHz (33.75 MHz in the fast build)
    input  wire        req,
    input  wire        we,
    input  wire        isbyte,
    input  wire [19:0] addr,
    input  wire [15:0] wdata,
    output wire        ack,
    output reg  [15:0] rdata,
    // the stream port (clk_c side: s_go, s_addr, s_len, s_take; the words come back with s_seq / s_data)
    input  wire        s_go,
    input  wire [19:0] s_addr,
    input  wire [15:0] s_len,
    input  wire        s_take,
    output reg         s_seq,
    output reg  [15:0] s_data,
    output reg         s_idle,
    // master 0 of the arbiter
    output reg         m0_req,
    output reg         m0_we,
    output reg         m0_byte,
    output reg  [21:0] m0_addr,
    output reg  [15:0] m0_wdata,
    input  wire        m0_ack,
    input  wire [15:0] m0_rdata
);
    localparam S_IDLE = 3'd0, S_WAIT = 3'd1, S_DONE = 3'd2, S_PF = 3'd3, S_PFW = 3'd4, S_SRD = 3'd5;
    reg [2:0] st;
    reg       done;
    reg [1:0] req_s;
    reg       pre_v, rdop;                  // the read-ahead word is valid / the operation just done was a read
    reg [18:0] pre_a;                       // its word address
    reg [15:0] pre_d;
    reg [19:0] cur;
    reg        last;                        // cur is the last word of the RAM (nothing to read ahead)
    wire [18:0] nxt = cur[19:1] + 19'd1;
    wire       hit = SEQ && !we && pre_v && (pre_a == addr[19:1]);
    // ---- the stream (DMA_IN of the NPU)
    reg [1:0]  go_s, tk_s;
    reg        s_act;                       // the stream runs
    reg [19:0] s_a;                         // the next byte address
    reg [15:0] s_cnt;                       // words still to read
    wire       s_want = STREAM && s_act && (s_cnt != 16'd0) && (s_seq == tk_s[1]);   // the last word was taken: the next one may be read
    always @(posedge clk) begin
        req_s <= {req_s[0], req};
        go_s <= {go_s[0], s_go}; tk_s <= {tk_s[0], s_take};
        s_idle <= !(STREAM && (s_act || go_s[1] || st == S_SRD));
        if (!rst_n) begin s_act <= 1'b0; s_seq <= 1'b0; go_s <= 2'b00; tk_s <= 2'b00; end
        else if (STREAM) begin
            if (!go_s[1]) s_act <= 1'b0;
            else if (!s_act && st != S_SRD) begin s_act <= 1'b1; s_a <= s_addr; s_cnt <= s_len; end
        end
        if (!rst_n) begin st <= S_IDLE; done <= 1'b0; m0_req <= 1'b0; pre_v <= 1'b0; rdop <= 1'b0; end
        else case (st)
            S_IDLE: if (!req_s[1] && s_want) begin                    // (the CPU goes first)
                m0_addr <= {2'b0, s_a}; m0_byte <= 1'b0; m0_we <= 1'b0; m0_wdata <= 16'd0; m0_req <= 1'b1; st <= S_SRD;
            end else if (req_s[1]) begin
                cur <= addr; last <= (addr[19:1] == 19'h57FFF);
                if (hit) begin rdata <= pre_d; pre_v <= 1'b0; rdop <= 1'b1; done <= 1'b1; st <= S_DONE; end
                else begin
                    m0_addr <= {2'b0, addr}; m0_wdata <= wdata; m0_byte <= isbyte; m0_we <= we; m0_req <= 1'b1; st <= S_WAIT;
                    pre_v <= 1'b0; rdop <= !we;
                end
            end
            S_WAIT: if (m0_ack) begin m0_req <= 1'b0; rdata <= m0_rdata; done <= 1'b1; st <= S_DONE; end
            S_DONE: if (!req_s[1]) begin
                done <= 1'b0;
                st <= (SEQ && rdop && !last) ? S_PF : S_IDLE;
            end
            S_SRD: if (m0_ack) begin                                  // a word of the stream (dropped when the stream was stopped meanwhile)
                m0_req <= 1'b0; st <= S_IDLE;
                if (go_s[1] && s_act) begin s_data <= m0_rdata; s_seq <= ~s_seq; s_a <= s_a + 20'd2; s_cnt <= s_cnt - 16'd1; end
            end
            S_PF: begin                                              // the word after the one just read
                m0_addr <= {2'b0, nxt, 1'b0}; m0_byte <= 1'b0; m0_we <= 1'b0; m0_req <= 1'b1;
                pre_a <= nxt; st <= S_PFW;
            end
            S_PFW: if (m0_ack) begin m0_req <= 1'b0; pre_d <= m0_rdata; pre_v <= 1'b1; st <= S_IDLE; end
            default: st <= S_IDLE;
        endcase
    end
    reg [1:0] ack_s;
    reg       ack_r;
    always @(posedge clk_c) begin ack_s <= {ack_s[0], done}; ack_r <= done; end
    assign ack = SEQ ? ack_r : ack_s[1];
endmodule
