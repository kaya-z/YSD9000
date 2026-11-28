// ============================================================
// YSD9000_poc  fpga/rtl/ysd_sdram_arb.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release (Tang Nano 20K): ysd_psram_arb.v (0.1.0) with two wide masters, the GPU (g) and the picture read (s), for the 32 bit sdram_ctl.v (0.3.0).
// ============================================================
// Six masters share the SDRAM controller (sdram_ctl.v), which does one access at a time.  A master raises its request (with the address and, for the writers, the data)
// and holds it until the arbiter pulses ack; with the ack, rdata is valid and stays until the next ack.  ysd_psram_arb.v is shared with the Tang Nano 9K and is not
// changed: this is its copy for the 20K, with the wide accesses (a whole 32 bit word, byte enables).
//
//   master s   wide reads: the picture (YSD8008) of the next screen line pair                  highest: it has a deadline
//   master 2   word reads: the HDMI glyph engine (the glyph lines of the next scan line)
//   master 1   word reads: the HDMI decoder (UTF-8 table look-ups)
//   master 3   byte writes: the kanji loader (flash -> SDRAM, after the reset)
//   master 0   the CPU (psram_if): word read, word write, byte write                           lowest, taking turns with
//   master g   the GPU YSD8008: wide read, wide write with byte enables                        (the one that was not served last goes first)
module ysd_sdram_arb (
    input  wire        clk,
    input  wire        rst,
    // the controller
    output reg         c_rd,
    output reg         c_wr,
    output reg  [21:0] c_addr,
    output reg  [15:0] c_din,
    output reg         c_bw,
    output reg         c_wide,
    output reg  [31:0] c_din32,
    output reg  [3:0]  c_be,
    input  wire [15:0] c_dout,
    input  wire [31:0] c_dout32,
    input  wire        c_busy,
    // master 0 (the CPU)
    input  wire        m0_req,
    input  wire        m0_we,
    input  wire        m0_byte,
    input  wire [21:0] m0_addr,
    input  wire [15:0] m0_wdata,
    output reg         m0_ack,
    output reg  [15:0] m0_rdata,
    // master 1
    input  wire        m1_req,
    input  wire [21:0] m1_addr,
    output reg         m1_ack,
    output reg  [15:0] m1_rdata,
    // master 2
    input  wire        m2_req,
    input  wire [21:0] m2_addr,
    output reg         m2_ack,
    output reg  [15:0] m2_rdata,
    // master 3
    input  wire        m3_req,
    input  wire [21:0] m3_addr,
    input  wire [7:0]  m3_din,
    output reg         m3_ack,
    // master g (the GPU)
    input  wire        g_req,
    input  wire        g_we,
    input  wire [21:0] g_addr,          // a byte address (the word is addr[21:2])
    input  wire [31:0] g_din,
    input  wire [3:0]  g_be,
    output reg         g_ack,
    output reg  [31:0] g_rdata,
    // master s (the picture read)
    input  wire        s_req,
    input  wire [21:0] s_addr,
    output reg         s_ack,
    output reg  [31:0] s_rdata
);
    localparam [2:0] S_IDLE = 3'd0, S_ISSUE = 3'd1, S_W1 = 3'd2, S_WAIT = 3'd3, S_ACK = 3'd4, S_GAP = 3'd5;
    localparam [2:0] M0 = 3'd0, M1 = 3'd1, M2 = 3'd2, M3 = 3'd3, MG = 3'd4, MS = 3'd5;
    reg [2:0] st;
    reg [2:0] sel;
    reg       wr;
    reg       last_g;                              // the last of the two lowest masters that was served was the GPU
    wire      pick_g = g_req && (!m0_req || !last_g);
    always @(posedge clk) begin
        c_rd   <= 1'b0;
        c_wr   <= 1'b0;
        m0_ack <= 1'b0;
        m1_ack <= 1'b0;
        m2_ack <= 1'b0;
        m3_ack <= 1'b0;
        g_ack  <= 1'b0;
        s_ack  <= 1'b0;
        if (rst) begin
            st <= S_IDLE; last_g <= 1'b0;
        end else case (st)
        S_IDLE: if (!c_busy) begin
            c_wide <= 1'b0; c_din32 <= 32'd0; c_be <= 4'd0;
            if (s_req)       begin sel <= MS; c_addr <= s_addr; c_din <= 16'd0; c_bw <= 1'b0; c_wide <= 1'b1; wr <= 1'b0; st <= S_ISSUE; end
            else if (m2_req) begin sel <= M2; c_addr <= m2_addr; c_din <= 16'd0; c_bw <= 1'b0; wr <= 1'b0; st <= S_ISSUE; end
            else if (m1_req) begin sel <= M1; c_addr <= m1_addr; c_din <= 16'd0; c_bw <= 1'b0; wr <= 1'b0; st <= S_ISSUE; end
            else if (m3_req) begin sel <= M3; c_addr <= m3_addr; c_din <= {m3_din, m3_din}; c_bw <= 1'b1; wr <= 1'b1; st <= S_ISSUE; end
            else if (pick_g) begin sel <= MG; c_addr <= g_addr; c_din <= 16'd0; c_bw <= 1'b0; c_wide <= 1'b1; c_din32 <= g_din; c_be <= g_be; wr <= g_we; last_g <= 1'b1; st <= S_ISSUE; end
            else if (m0_req) begin sel <= M0; c_addr <= m0_addr; c_din <= m0_wdata; c_bw <= m0_byte; wr <= m0_we; last_g <= 1'b0; st <= S_ISSUE; end
        end
        S_ISSUE: begin
            c_rd <= !wr;
            c_wr <= wr;
            st   <= S_W1;
        end
        S_W1:   st <= S_WAIT;                       // the request is visible to the controller
        S_WAIT: if (!c_busy) st <= S_ACK;           // busy has risen by now, and falls when the access is done
        S_ACK: begin
            case (sel)
                M0: begin m0_rdata <= c_dout; m0_ack <= 1'b1; end
                M1: begin m1_rdata <= c_dout; m1_ack <= 1'b1; end
                M2: begin m2_rdata <= c_dout; m2_ack <= 1'b1; end
                M3: m3_ack <= 1'b1;
                MG: begin g_rdata <= c_dout32; g_ack <= 1'b1; end
                default: begin s_rdata <= c_dout32; s_ack <= 1'b1; end
            endcase
            st <= S_GAP;
        end
        S_GAP: st <= S_IDLE;                        // the master takes its request down
        default: st <= S_IDLE;
        endcase
    end
endmodule
