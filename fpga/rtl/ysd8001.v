// ============================================================
// YSD9000_poc  fpga/rtl/ysd8001.v
// Version : 0.2.0
// Date    : 2026-10-12
// History :
//   0.1.0  2026-10-12  Initial release.
//   0.1.1  2026-10-17  the receiver latches UART_BAUD at the start bit (design doc 3.4)
//   0.2.0  2026-10-17  tx_hold / tx_stb / tx_byte: the YSD8005 screen shows what is transmitted and holds the transmitter while it is busy
// ============================================================
// YSD8001 UART with 16-stage RX/TX FIFOs (ref/ysd8001_uart_design_v1_4_1.md section 15; behaviour of src/sim/sim.c).
//   +0 TX (W)  +2 RX (R)  +4 STAT (R: bit0 TX_READY = TX FIFO not full, bit1 RX_READY = RX FIFO not empty;
//   W2C of bit1 = pop)  +6/+7 BAUD (one bit = BAUD+1 clocks).  `rx_level` = the RX FIFO is not empty (IRQ source).
module ysd8001 #(parameter [15:0] BAUD_RST = 16'd585) (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       rd,
    input  wire       wr,
    input  wire [2:0] a,
    input  wire [7:0] wdata,
    output reg  [7:0] rdata,
    input  wire       tx_hold,          // do not start the next character (the YSD8005 screen is busy)
    output wire       tx_stb,           // a character starts to be transmitted (copied to the YSD8005 screen) ...
    output wire [7:0] tx_byte,          // ... this one
    input  wire       dbg_wr,           // a character written to the debug port goes out through the TX FIFO
    input  wire [7:0] dbg_data,
    output wire       rx_level,
    output wire       tx_ready,
    output wire       tx_idle,          // the transmit FIFO is empty and the last character has been sent (the system reset waits for it)
    output reg        txd,
    input  wire       rxd
);
    reg [7:0] txf [0:15];
    reg [7:0] rxf [0:15];
    reg [4:0] tx_n, rx_n;
    reg [3:0] tx_wr, tx_rd, rx_wr, rx_rd;
    reg [7:0] rx_last;
    reg [15:0] baud;
    assign rx_level = (rx_n != 5'd0);
    assign tx_ready = (tx_n != 5'd16);
    assign tx_idle  = (tx_n == 5'd0) && (tx_bits == 4'd0);

    // ---- transmitter ----
    reg [9:0]  tx_sh;
    reg [3:0]  tx_bits;
    reg [15:0] tx_div, tx_cnt;
    wire       tx_busy = (tx_bits != 4'd0);
    wire       tx_push = (wr && a == 3'd0) || dbg_wr;
    wire [7:0] tx_pdat = dbg_wr ? dbg_data : wdata;
    wire       tx_pop  = !tx_busy && (tx_n != 5'd0) && !tx_hold;
    assign     tx_stb  = tx_pop;
    assign     tx_byte = txf[tx_rd];
    always @(posedge clk) begin
        if (!rst_n) begin
            tx_n <= 5'd0; tx_wr <= 4'd0; tx_rd <= 4'd0; tx_bits <= 4'd0; txd <= 1'b1; tx_cnt <= 16'd0; tx_div <= 16'd0;
        end else begin
            if (tx_push && tx_n != 5'd16) begin txf[tx_wr] <= tx_pdat; tx_wr <= tx_wr + 4'd1; end
            tx_n <= tx_n + ((tx_push && tx_n != 5'd16) ? 5'd1 : 5'd0) - (tx_pop ? 5'd1 : 5'd0);
            if (tx_pop) begin
                tx_sh <= {1'b1, txf[tx_rd], 1'b0}; tx_rd <= tx_rd + 4'd1; tx_bits <= 4'd10; tx_div <= baud; tx_cnt <= baud;
                txd <= 1'b0;                                    // start bit
            end else if (tx_busy) begin
                if (tx_cnt == 16'd0) begin
                    tx_cnt <= tx_div;
                    tx_sh <= {1'b1, tx_sh[9:1]};
                    txd <= tx_sh[1];
                    tx_bits <= tx_bits - 4'd1;
                    if (tx_bits == 4'd1) txd <= 1'b1;
                end else tx_cnt <= tx_cnt - 16'd1;
            end
        end
    end

    // ---- receiver ----
    reg        rx_s0, rx_s1;
    reg [3:0]  rb_n;                    // bits received (0 = idle)
    reg [15:0] rb_cnt;
    reg [15:0] rx_div;                  // UART_BAUD latched at the start bit: a change of UART_BAUD takes effect at the next byte (design doc 3.4)
    reg [7:0]  rb_sh;
    wire       rx_push_ok = (rx_n != 5'd16);
    reg        rx_push;
    reg [7:0]  rx_pdat;
    wire       rx_pop = wr && a == 3'd4 && wdata[1] && (rx_n != 5'd0);
    always @(posedge clk) begin
        rx_s0 <= rxd; rx_s1 <= rx_s0;
        rx_push <= 1'b0;
        if (!rst_n) begin
            rb_n <= 4'd0; rb_cnt <= 16'd0; rx_n <= 5'd0; rx_wr <= 4'd0; rx_rd <= 4'd0; rx_last <= 8'd0; rx_s0 <= 1'b1; rx_s1 <= 1'b1;
        end else begin
            if (rb_n == 4'd0) begin
                if (!rx_s1) begin rb_n <= 4'd1; rb_cnt <= {1'b0, baud[15:1]}; rx_div <= baud; end         // start edge: sample the middle of the start bit
            end else if (rb_cnt != 16'd0) rb_cnt <= rb_cnt - 16'd1;
            else begin
                rb_cnt <= rx_div;
                if (rb_n == 4'd1) begin
                    if (rx_s1) rb_n <= 4'd0;                                             // false start
                    else rb_n <= 4'd2;
                end else if (rb_n <= 4'd9) begin rb_sh <= {rx_s1, rb_sh[7:1]}; rb_n <= rb_n + 4'd1; end
                else begin                                                               // stop bit
                    rb_n <= 4'd0;
                    if (rx_s1) begin rx_push <= 1'b1; rx_pdat <= rb_sh; end
                end
            end
            if (rx_push && rx_push_ok) begin rxf[rx_wr] <= rx_pdat; rx_wr <= rx_wr + 4'd1; rx_last <= rx_pdat; end
            if (rx_pop) rx_rd <= rx_rd + 4'd1;
            rx_n <= rx_n + ((rx_push && rx_push_ok) ? 5'd1 : 5'd0) - (rx_pop ? 5'd1 : 5'd0);
        end
    end

    // ---- registers ----
    always @(posedge clk) begin
        if (!rst_n) baud <= BAUD_RST;
        else if (wr) begin
            if (a == 3'd6) baud[7:0] <= wdata;
            if (a == 3'd7) baud[15:8] <= wdata;
        end
    end
    always @* begin
        case (a)
            3'd2: rdata = rx_level ? rxf[rx_rd] : rx_last;
            3'd4: rdata = {6'b0, rx_level, tx_ready};
            3'd6: rdata = baud[7:0];
            3'd7: rdata = baud[15:8];
            default: rdata = 8'd0;
        endcase
    end
endmodule
