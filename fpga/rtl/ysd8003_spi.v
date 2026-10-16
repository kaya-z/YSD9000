// ============================================================
// YSD9000_poc  fpga/rtl/ysd8003_spi.v
// Version : 0.1.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
// ============================================================
// SPI master, mode 0, one byte per `start` pulse; SCK half period = div + 1 clocks.
module ysd8003_spi (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       start,
    input  wire [7:0] tx,
    input  wire [7:0] div,
    output reg  [7:0] rx,
    output wire       busy,
    output reg        sclk,
    output wire       mosi,
    input  wire       miso
);
    reg [3:0] bits;                 // 0 = idle; 16 half-periods per byte
    reg [7:0] sh, cnt;
    reg       phase;
    assign busy = (bits != 4'd0) || start;
    assign mosi = sh[7];
    always @(posedge clk) begin
        if (!rst_n) begin bits <= 4'd0; sclk <= 1'b0; sh <= 8'hFF; cnt <= 8'd0; phase <= 1'b0; rx <= 8'hFF; end
        else if (start) begin sh <= tx; bits <= 4'd8; cnt <= div; phase <= 1'b0; sclk <= 1'b0; end
        else if (bits != 4'd0) begin
            if (cnt != 8'd0) cnt <= cnt - 8'd1;
            else begin
                cnt <= div;
                if (!phase) begin sclk <= 1'b1; rx <= {rx[6:0], miso}; phase <= 1'b1; end         // rising edge: sample
                else begin
                    sclk <= 1'b0; phase <= 1'b0; sh <= {sh[6:0], 1'b1}; bits <= bits - 4'd1;
                end
            end
        end
    end
endmodule
