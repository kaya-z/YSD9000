// ============================================================
// YSD9000_poc  fpga/rtl/ysd_timer.v
// Version : 0.1.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
// ============================================================
// YSD8002 timer (behaviour of src/sim/sim.c): TCR bit0 EN, bit1 IRQ_EN, bit2 SW_START, bit3 SW_STOP, bit5 ACK (re-arm).
// PERIOD (32 bit) is counted in clk cycles; the reset value gives 100 Hz.  CYCLE is the free-running counter.
module ysd_timer #(parameter [31:0] PERIOD_RST = 32'd675000) (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        wr,
    input  wire        rd,
    input  wire [3:0]  a,
    input  wire [7:0]  wdata,
    output reg  [7:0]  rdata,
    input  wire [31:0] cyc,
    output reg         irq_req,
    input  wire        irq_ack
);
    reg        timer_en, irq_en, armed, sw_busy;
    reg [31:0] period, cnt, score, sw_start;
    reg [15:0] sw_runs, cyc_hi_lat, score_hi_lat;
    wire       due = ($signed(cyc - cnt) >= 0);
    always @(posedge clk) begin
        if (!rst_n) begin
            timer_en <= 1'b1; irq_en <= 1'b1; armed <= 1'b1; irq_req <= 1'b0; sw_busy <= 1'b0;
            period <= PERIOD_RST; cnt <= PERIOD_RST; score <= 32'd0; sw_start <= 32'd0; sw_runs <= 16'd0;
            cyc_hi_lat <= 16'd0; score_hi_lat <= 16'd0;
        end else begin
            if (irq_ack) irq_req <= 1'b0;
            if (armed && timer_en && irq_en && due) begin armed <= 1'b0; irq_req <= 1'b1; end
            if (rd && a == 4'd6) cyc_hi_lat <= cyc[31:16];
            if (rd && a == 4'd12) score_hi_lat <= score[31:16];
            if (wr) case (a)
                4'd0: begin
                    timer_en <= wdata[0]; irq_en <= wdata[1];
                    if (wdata[5]) begin cnt <= cyc + period; armed <= 1'b1; irq_req <= 1'b0; end
                    if (wdata[2]) begin sw_start <= cyc; sw_busy <= 1'b1; end
                    if (wdata[3] && sw_busy) begin score <= cyc - sw_start; sw_busy <= 1'b0; end
                end
                4'd2: period[23:16] <= wdata;
                4'd3: period[31:24] <= wdata;
                4'd4: period[7:0] <= wdata;
                4'd5: period[15:8] <= wdata;
                4'd10: sw_runs[7:0] <= wdata;
                4'd11: sw_runs[15:8] <= wdata;
                default: ;
            endcase
        end
    end
    always @* begin
        case (a)
            4'd0:  rdata = {3'b0, sw_busy, 2'b0, irq_en, timer_en};
            4'd2:  rdata = period[23:16];
            4'd3:  rdata = period[31:24];
            4'd4:  rdata = period[7:0];
            4'd5:  rdata = period[15:8];
            4'd6:  rdata = cyc[7:0];
            4'd7:  rdata = cyc[15:8];
            4'd8:  rdata = cyc_hi_lat[7:0];
            4'd9:  rdata = cyc_hi_lat[15:8];
            4'd10: rdata = sw_runs[7:0];
            4'd11: rdata = sw_runs[15:8];
            4'd12: rdata = score[7:0];
            4'd13: rdata = score[15:8];
            4'd14: rdata = score_hi_lat[7:0];
            4'd15: rdata = score_hi_lat[15:8];
            default: rdata = 8'd0;
        endcase
    end
endmodule
