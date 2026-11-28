// ============================================================
// YSD9000_poc  fpga/rtl/ysd_dbgtx.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// Debug transmitter: prints "PC=XXXX F=XXXX\r\n" 4 times a second on the UART pin (9600 8N1; DIV clocks per bit), v = the CPU's PC, f = flags / counters of the caller.
// Used instead of the CPU's UART by `TN20K_DBG (build20k.sh DBG=1) to see what the CPU of a build on the board does.
module ysd_dbgtx #(parameter DIV = 3516, TICK = 8437500) (
    input  wire        clk,
    input  wire [15:0] v,
    input  wire [15:0] f,
    output reg         tx
);
    function [7:0] hx(input [3:0] n); hx = (n < 4'd10) ? (8'h30 + {4'd0, n}) : (8'h37 + {4'd0, n}); endfunction
    reg [15:0] sv = 16'd0, sf = 16'd0;
    wire [8*16-1:0] msg = {"PC=", hx(sv[15:12]), hx(sv[11:8]), hx(sv[7:4]), hx(sv[3:0]), " F=", hx(sf[15:12]), hx(sf[11:8]), hx(sf[7:4]), hx(sf[3:0]), "\r\n"};
    reg [23:0] tcnt = 24'd0;
    reg        sending = 1'b0;
    reg [15:0] c = 16'd0;
    reg [3:0]  bi = 4'd0;
    reg [4:0]  ci = 5'd0;
    reg [9:0]  sh = 10'h3FF;
    initial tx = 1'b1;
    always @(posedge clk) begin
        tx <= sh[0];
        if (!sending) begin
            sh <= 10'h3FF;
            if (tcnt == TICK - 1) begin tcnt <= 24'd0; sending <= 1'b1; sv <= v; sf <= f; ci <= 5'd0; bi <= 4'd0; c <= 16'd0; sh <= {1'b1, "P", 1'b0}; end
            else tcnt <= tcnt + 24'd1;
        end else if (c == DIV - 1) begin
            c <= 16'd0;
            sh <= {1'b1, sh[9:1]};
            if (bi == 4'd9) begin
                bi <= 4'd0;
                if (ci == 5'd15) sending <= 1'b0;
                else begin ci <= ci + 5'd1; sh <= {1'b1, msg[8*16-1 - 8*(ci + 5'd1) -: 8], 1'b0}; end
            end else bi <= bi + 4'd1;
        end else c <= c + 16'd1;
    end
endmodule
