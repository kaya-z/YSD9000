// ============================================================
// YSD9000_poc  fpga/rtl/ysd_intc.v
// Version : 0.1.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
// ============================================================
// YSD8004 interrupt controller: IRQ_STAT latches the sources not masked (W2C by writing 1), IRQ_MASK resets to 04.
// A source that is still active re-sets its bit at once ("OR after clear"); the output is IRQ1.
module ysd_intc (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       wr,
    input  wire [1:0] a,
    input  wire [7:0] wdata,
    output reg  [7:0] rdata,
    input  wire [2:0] src,              // bit0 UART RX level, bit1 SD pulse, bit2 UART TX_READY level
    output wire       irq1
);
    reg [7:0] stat, mask;
    assign irq1 = (stat != 8'd0);
    always @(posedge clk) begin
        if (!rst_n) begin stat <= 8'd0; mask <= 8'h04; end
        else begin
            if (wr && a == 2'd2) mask <= wdata;
            stat <= ((wr && a == 2'd0) ? (stat & ~wdata) : stat) | ({5'b0, src} & ~mask);
        end
    end
    always @* begin
        case (a)
            2'd0: rdata = stat;
            2'd2: rdata = mask;
            default: rdata = 8'd0;
        endcase
    end
endmodule
