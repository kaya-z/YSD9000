// ============================================================
// YSD9000_poc  fpga/sim/spiflash_model.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release.
// ============================================================
// A model of the SPI flash for the kanji loader (ysd8005_loader.v): the plain READ command (03h) with a 24 bit address, mode 0.  The flash holds the image
// from OFFSET on (the file is one hex byte per line: python3 -c "..." from fpga/data/kanji.bin); the rest reads as FF.
module spiflash_model #(
    parameter [23:0] OFFSET = 24'h100000,
    parameter FILE = "build/fpga/kanji.hex"
) (
    input  wire cs_n,
    input  wire sck,
    input  wire mosi,
    output reg  miso
);
    reg [7:0]  mem [0:262143];
    integer    i;
    initial begin
        for (i = 0; i < 262144; i = i + 1) mem[i] = 8'hFF;
        $readmemh(FILE, mem);
        miso = 1'b1;
    end
    reg [7:0]  cmd;
    reg [23:0] addr;
    reg [6:0]  nb;                                  // clocks seen since the select
    wire [23:0] pos = addr + {5'd0, (nb - 7'd32) >> 3} - OFFSET;
    always @(posedge sck or posedge cs_n) begin
        if (cs_n) begin nb <= 7'd0; cmd <= 8'd0; addr <= 24'd0; end
        else begin
            if (nb < 8) cmd <= {cmd[6:0], mosi};
            else if (nb < 32) addr <= {addr[22:0], mosi};
            if (nb != 7'd127) nb <= nb + 7'd1;
        end
    end
    // the data bits come on the falling edges after the 32nd clock; nb counts up to 127 only, so the address advances through a separate byte counter
    reg [31:0] nbit;
    always @(posedge sck or posedge cs_n) begin
        if (cs_n) nbit <= 32'd0;
        else nbit <= nbit + 32'd1;
    end
    always @(negedge sck) begin
        if (!cs_n && nbit >= 32 && cmd == 8'h03) begin
            if (addr + ((nbit - 32) >> 3) >= OFFSET && addr + ((nbit - 32) >> 3) - OFFSET < 262144)
                miso <= mem[addr + ((nbit - 32) >> 3) - OFFSET][7 - ((nbit - 32) & 7)];
            else miso <= 1'b1;
        end else miso <= 1'b1;
    end
endmodule
