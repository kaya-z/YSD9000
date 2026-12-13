// ============================================================
// YSD9000_poc  fpga/rtl/ysd8009_lcd.v
// Version : 0.3.0
// Date    : 2026-12-13
// History :
//   0.3.0  2026-12-13  txt_busy: the text pixel is taken when the text screen says its colour is ready (a kanji glyph may have to be read from the SDRAM first).
//   0.1.0  2026-12-08  Initial release: the picture of the YSD8008 GPU on a 320 x 240 SPI TFT module with an ILI9341 (Akizuki AA317 = MSP2807, docs/YSD8009.md).
//   0.2.0  2026-12-13  TEXT = 1: while the GPU is off (on = 0) the frames carry the text screen (ysd8009_txt.v) instead of black: the pixel coordinates go out (txt_cx / txt_cy), the colour comes back (txt_tq), the cursor blinks (txt_blink).
// ============================================================
// The LCD output of the Tang Nano 20K (the other choice to the HDMI screen: the build selects one of them).  The GPU surface (320 x 240, 8 bit indexes, SDRAM 0x300000 / 0x350000)
// is exactly the size of the panel in landscape, so it is sent as it is:  SDRAM (master s of ysd_sdram_arb.v, one 32 bit word = 4 pixels) -> the palette (RGB565) -> 4 wire SPI (mode 0)
// -> the ILI9341, which keeps the picture in its own GRAM and refreshes the glass itself.  A frame is sent again and again (about 10 per second at 12 MHz of SCK).
//
// For the GPU (ysd8008.v with LCD = 1) this module takes the place of ysd8008_scan.v: a frame is one transfer of the whole picture.
//   frame_tog  toggles at the start of every frame (the GPU's SHOW flips there), vbl is high between two frames (the pause below).  The surface of a frame is taken after the window
//              commands of the frame (>= 400 clocks = 5.5 us after the start, as in ysd8008_scan.v 0.1.2: SHOW is changed in the CPU clock a little after frame_tog).
//   on = 0 (MODE bit 0 of the GPU): the text screen when TEXT = 1 (ysd8009_txt.v: what the UART sends, 40 x 15 characters), otherwise a black frame.
// All of it runs in the clk (SDRAM clock) domain except the palette write (clk_c, the CPU clock) and on / show (CPU clock, synchronised here).
// The SPI clock is clk / (2 * SPI_HALF): 72 MHz / 6 = 12 MHz by default (the ILI9341 writes at 10 MHz by the data sheet; modules are often run at 20 MHz and more: SPI_HALF = 2 gives 18 MHz).
// The pins (3.3 V logic): CS, RESET (both low active), DC (low = command, high = data: the usual ILI9341; the table of the module says the opposite, which is a misprint of the vendor),
// SCK, MOSI.  SDO (MISO) and the touch pins are not used.  LED (the backlight) is wired to 3.3 V on the module's side.
module ysd8009_lcd #(
    parameter CLK_HZ   = 72_000_000,    // clk (SDRAM clock) in Hz: the time of the reset and the delays
    parameter SPI_HALF = 3,             // clocks of clk per half period of SCK
    parameter [7:0] MADCTL = 8'h28,     // memory access control (0x36): MV | BGR = landscape, as Adafruit's rotation 1;  0xE8 = turned by 180 degrees;  0x68 / 0xA8 mirrored.  Bit 3 = BGR colour order
    parameter GAP_US   = 1000,          // the pause between two frames (vbl = 1)
    parameter TEXT     = 0              // 1: the text screen is shown while `on` = 0
) (
    input  wire        clk,             // SDRAM clock
    input  wire        rst,             // active high
    // the GPU registers (CPU clock domain)
    input  wire        clk_c,
    input  wire        on,
    input  wire        show,            // the surface that is shown
    input  wire        pal_we,
    input  wire [7:0]  pal_idx,
    input  wire [23:0] pal_rgb,         // {R, G, B}
    // the SDRAM, master s of the arbiter (wide read)
    output reg         s_req,
    output reg  [21:0] s_addr,
    input  wire        s_ack,
    input  wire [31:0] s_rdata,
    // to the GPU
    output reg         frame_tog,
    output reg         vbl,
    // the text screen (TEXT = 1): the pixel that is sent next, its colour 6 clocks later
    output reg  [8:0]  txt_cx,
    output reg  [7:0]  txt_cy,
    input  wire [15:0] txt_tq,
    input  wire        txt_busy,                 // the colour is not ready
    output wire        txt_blink,
    // the panel
    output reg         lcd_cs,
    output reg         lcd_rst,
    output reg         lcd_dc,
    output reg         lcd_sck,
    output reg         lcd_mosi
);
    // ---------------------------------------------------------------- the palette (RGB565; written in the CPU clock, read in the SDRAM clock)
    reg [15:0] pal [0:255];
    integer pi;
    initial for (pi = 0; pi < 256; pi = pi + 1)           // after the configuration: the byte is rrrgggbb (3-3-2), as in ysd8008_scan.v
        pal[pi] = {pi[7:5], pi[7:6], pi[4:2], pi[4:2], pi[1:0], pi[1:0], pi[1]};
    always @(posedge clk_c) if (pal_we) pal[pal_idx] <= {pal_rgb[23:19], pal_rgb[15:10], pal_rgb[7:3]};
    reg  [7:0]  pa;
    reg  [15:0] pq;
    always @(posedge clk) pq <= pal[pa];

    reg [2:0] on_s, show_s;
    always @(posedge clk) begin on_s <= {on_s[1:0], on}; show_s <= {show_s[1:0], show}; end

    // ---------------------------------------------------------------- the SPI byte engine (mode 0: MOSI changes while SCK is low, the panel takes it at the rising edge)
    reg        tx_busy;
    reg [3:0]  bitc;
    reg [7:0]  sh;
    reg [7:0]  div;
    wire       tx_start;
    wire [7:0] tx_data;
    wire       tx_dc;
    always @(posedge clk) begin
        if (rst) begin tx_busy <= 1'b0; lcd_sck <= 1'b0; lcd_mosi <= 1'b0; lcd_dc <= 1'b0; div <= 8'd0; bitc <= 4'd0; sh <= 8'd0; end
        else if (!tx_busy) begin
            if (tx_start) begin tx_busy <= 1'b1; sh <= tx_data; lcd_mosi <= tx_data[7]; lcd_dc <= tx_dc; bitc <= 4'd7; div <= 8'd0; lcd_sck <= 1'b0; end
        end else if (div == SPI_HALF - 1) begin
            div <= 8'd0;
            if (!lcd_sck) lcd_sck <= 1'b1;
            else begin
                lcd_sck <= 1'b0;
                if (bitc == 4'd0) tx_busy <= 1'b0;
                else begin bitc <= bitc - 4'd1; sh <= {sh[6:0], 1'b0}; lcd_mosi <= sh[6]; end
            end
        end else div <= div + 8'd1;
    end

    // ---------------------------------------------------------------- the command lists.  An entry is {type, data}: 0 command (DC = 0), 1 data (DC = 1), 2 wait data milliseconds, 3 end of the list
    function [9:0] init_rom(input [7:0] i);
        case (i)
        8'd0:  init_rom = {2'd0, 8'h01};                                    // software reset
        8'd1:  init_rom = {2'd2, 8'd120};
        8'd2:  init_rom = {2'd0, 8'h28};                                    // display off
        8'd3:  init_rom = {2'd0, 8'hEF};  8'd4:  init_rom = {2'd1, 8'h03};  8'd5:  init_rom = {2'd1, 8'h80};  8'd6:  init_rom = {2'd1, 8'h02};
        8'd7:  init_rom = {2'd0, 8'hCF};  8'd8:  init_rom = {2'd1, 8'h00};  8'd9:  init_rom = {2'd1, 8'hC1};  8'd10: init_rom = {2'd1, 8'h30};
        8'd11: init_rom = {2'd0, 8'hED};  8'd12: init_rom = {2'd1, 8'h64};  8'd13: init_rom = {2'd1, 8'h03};  8'd14: init_rom = {2'd1, 8'h12};  8'd15: init_rom = {2'd1, 8'h81};
        8'd16: init_rom = {2'd0, 8'hE8};  8'd17: init_rom = {2'd1, 8'h85};  8'd18: init_rom = {2'd1, 8'h00};  8'd19: init_rom = {2'd1, 8'h78};
        8'd20: init_rom = {2'd0, 8'hCB};  8'd21: init_rom = {2'd1, 8'h39};  8'd22: init_rom = {2'd1, 8'h2C};  8'd23: init_rom = {2'd1, 8'h00};  8'd24: init_rom = {2'd1, 8'h34};  8'd25: init_rom = {2'd1, 8'h02};
        8'd26: init_rom = {2'd0, 8'hF7};  8'd27: init_rom = {2'd1, 8'h20};
        8'd28: init_rom = {2'd0, 8'hEA};  8'd29: init_rom = {2'd1, 8'h00};  8'd30: init_rom = {2'd1, 8'h00};
        8'd31: init_rom = {2'd0, 8'hC0};  8'd32: init_rom = {2'd1, 8'h23};                                  // power control 1
        8'd33: init_rom = {2'd0, 8'hC1};  8'd34: init_rom = {2'd1, 8'h10};                                  // power control 2
        8'd35: init_rom = {2'd0, 8'hC5};  8'd36: init_rom = {2'd1, 8'h3E};  8'd37: init_rom = {2'd1, 8'h28};  // VCOM control 1
        8'd38: init_rom = {2'd0, 8'hC7};  8'd39: init_rom = {2'd1, 8'h86};                                  // VCOM control 2
        8'd40: init_rom = {2'd0, 8'h36};  8'd41: init_rom = {2'd1, MADCTL};                                 // memory access control: the orientation
        8'd42: init_rom = {2'd0, 8'h3A};  8'd43: init_rom = {2'd1, 8'h55};                                  // 16 bits per pixel (RGB565)
        8'd44: init_rom = {2'd0, 8'hB1};  8'd45: init_rom = {2'd1, 8'h00};  8'd46: init_rom = {2'd1, 8'h18};  // frame rate 79 Hz
        8'd47: init_rom = {2'd0, 8'hB6};  8'd48: init_rom = {2'd1, 8'h08};  8'd49: init_rom = {2'd1, 8'h82};  8'd50: init_rom = {2'd1, 8'h27};  // display function control
        8'd51: init_rom = {2'd0, 8'hF2};  8'd52: init_rom = {2'd1, 8'h00};                                  // 3 gamma off
        8'd53: init_rom = {2'd0, 8'h26};  8'd54: init_rom = {2'd1, 8'h01};                                  // gamma curve 1
        8'd55: init_rom = {2'd0, 8'hE0};                                                                    // positive gamma
        8'd56: init_rom = {2'd1, 8'h0F};  8'd57: init_rom = {2'd1, 8'h31};  8'd58: init_rom = {2'd1, 8'h2B};  8'd59: init_rom = {2'd1, 8'h0C};  8'd60: init_rom = {2'd1, 8'h0E};
        8'd61: init_rom = {2'd1, 8'h08};  8'd62: init_rom = {2'd1, 8'h4E};  8'd63: init_rom = {2'd1, 8'hF1};  8'd64: init_rom = {2'd1, 8'h37};  8'd65: init_rom = {2'd1, 8'h07};
        8'd66: init_rom = {2'd1, 8'h10};  8'd67: init_rom = {2'd1, 8'h03};  8'd68: init_rom = {2'd1, 8'h0E};  8'd69: init_rom = {2'd1, 8'h09};  8'd70: init_rom = {2'd1, 8'h00};
        8'd71: init_rom = {2'd0, 8'hE1};                                                                    // negative gamma
        8'd72: init_rom = {2'd1, 8'h00};  8'd73: init_rom = {2'd1, 8'h0E};  8'd74: init_rom = {2'd1, 8'h14};  8'd75: init_rom = {2'd1, 8'h03};  8'd76: init_rom = {2'd1, 8'h11};
        8'd77: init_rom = {2'd1, 8'h07};  8'd78: init_rom = {2'd1, 8'h31};  8'd79: init_rom = {2'd1, 8'hC1};  8'd80: init_rom = {2'd1, 8'h48};  8'd81: init_rom = {2'd1, 8'h08};
        8'd82: init_rom = {2'd1, 8'h0F};  8'd83: init_rom = {2'd1, 8'h0C};  8'd84: init_rom = {2'd1, 8'h31};  8'd85: init_rom = {2'd1, 8'h36};  8'd86: init_rom = {2'd1, 8'h0F};
        8'd87: init_rom = {2'd0, 8'h11};                                                                    // sleep out
        8'd88: init_rom = {2'd2, 8'd120};
        8'd89: init_rom = {2'd0, 8'h29};                                                                    // display on
        8'd90: init_rom = {2'd2, 8'd20};
        default: init_rom = {2'd3, 8'h00};
        endcase
    endfunction
    function [9:0] hdr_rom(input [3:0] i);                                                                  // the window of every frame: all of the panel, then the memory write
        case (i)
        4'd0: hdr_rom = {2'd0, 8'h2A};  4'd1: hdr_rom = {2'd1, 8'h00};  4'd2: hdr_rom = {2'd1, 8'h00};  4'd3: hdr_rom = {2'd1, 8'h01};  4'd4: hdr_rom = {2'd1, 8'h3F};      // columns 0 .. 319
        4'd5: hdr_rom = {2'd0, 8'h2B};  4'd6: hdr_rom = {2'd1, 8'h00};  4'd7: hdr_rom = {2'd1, 8'h00};  4'd8: hdr_rom = {2'd1, 8'h00};  4'd9: hdr_rom = {2'd1, 8'hEF};      // rows 0 .. 239
        4'd10: hdr_rom = {2'd0, 8'h2C};                                                                                                                                     // memory write: the pixels follow
        default: hdr_rom = {2'd3, 8'h00};
        endcase
    endfunction

    // ---------------------------------------------------------------- the sequence
    localparam [3:0] S_R0 = 4'd0, S_R1 = 4'd1, S_INIT = 4'd2, S_HDR = 4'd3, S_FETCH = 4'd4, S_FWAIT = 4'd5, S_LK = 4'd6, S_HI = 4'd7, S_LO = 4'd8, S_END = 4'd9, S_GAP = 4'd10, S_WAIT = 4'd11, S_TXT = 4'd12;
    localparam [31:0] MS_CLKS = CLK_HZ / 1000;
    localparam [31:0] GAP_CLKS = (CLK_HZ / 1000000) * GAP_US;
    reg [3:0]  st, st_nx;                       // st_nx: where S_WAIT goes on (a delay)
    reg [7:0]  ri;
    reg [31:0] dc;                              // the delay counter (clocks)
    reg [15:0] ms;                              // milliseconds still to wait
    reg [14:0] wi;                              // the word of the picture, 0 .. 19199
    reg [1:0]  lane;
    reg [31:0] word;
    reg [21:0] base;
    reg [8:0]  guard;                           // clocks since the start of the frame (the surface is taken when it has run out)
    reg        base_ok;                         // `base` has been taken in this frame
    reg        on_f;                            // `on` at the start of the frame
    reg [1:0]  lk;
    reg [2:0]  tk;                              // the clocks of the text pixel's pipeline
    reg [3:0]  fcnt;                            // frames (the cursor blinks with bit 2)
    assign txt_blink = fcnt[2];
    wire       txt_mode = TEXT && !on_f;
    reg        ss;                              // a command / data byte is being sent by the list (a start pulse is pending)
    reg [7:0]  s_byte;
    reg        s_dc;
    reg        s_go;
    assign tx_start = s_go;
    assign tx_data  = s_byte;
    assign tx_dc    = s_dc;
    wire [9:0] ie = init_rom(ri);
    wire [9:0] he = hdr_rom(ri[3:0]);
    wire [9:0] le = (st == S_INIT) ? ie : he;
    always @(posedge clk) begin
        s_go <= 1'b0;
        if (guard != 9'd0) guard <= guard - 9'd1;
        if (rst) begin
            st <= S_R0; st_nx <= S_R0; ri <= 8'd0; dc <= 32'd0; ms <= 16'd20; lcd_cs <= 1'b1; lcd_rst <= 1'b0; s_req <= 1'b0; s_addr <= 22'd0;
            frame_tog <= 1'b0; vbl <= 1'b1; wi <= 15'd0; lane <= 2'd0; word <= 32'd0; base <= 22'h300000; guard <= 9'd0; on_f <= 1'b0; base_ok <= 1'b0; lk <= 2'd0; pa <= 8'd0;
            tk <= 3'd0; fcnt <= 4'd0; txt_cx <= 9'd0; txt_cy <= 8'd0;
        end else begin
            case (st)
            S_R0: begin                                          // RESET low for 20 ms
                lcd_rst <= 1'b0; lcd_cs <= 1'b1;
                if (dc == MS_CLKS - 1) begin dc <= 32'd0; if (ms == 16'd1) begin ms <= 16'd120; lcd_rst <= 1'b1; st <= S_R1; end else ms <= ms - 16'd1; end
                else dc <= dc + 32'd1;
            end
            S_R1: begin                                          // then 120 ms with RESET high
                if (dc == MS_CLKS - 1) begin dc <= 32'd0; if (ms == 16'd1) begin lcd_cs <= 1'b0; ri <= 8'd0; st <= S_INIT; end else ms <= ms - 16'd1; end
                else dc <= dc + 32'd1;
            end
            S_INIT, S_HDR: begin                                 // the command lists
                if (!tx_busy && !s_go) begin
                    if (le[9:8] == 2'd3) begin
                        if (st == S_INIT) begin ri <= 8'd0; st <= S_HDR; frame_tog <= ~frame_tog; fcnt <= fcnt + 4'd1; vbl <= 1'b0; guard <= 9'd400; on_f <= on_s[2]; base_ok <= 1'b0; end   // the first frame
                        else begin st <= S_FETCH; wi <= 15'd0; lane <= 2'd0; txt_cx <= 9'd0; txt_cy <= 8'd0; end
                    end else if (le[9:8] == 2'd2) begin ms <= {8'd0, le[7:0]}; dc <= 32'd0; st_nx <= st; ri <= ri + 8'd1; st <= S_WAIT; end
                    else begin s_byte <= le[7:0]; s_dc <= le[8]; s_go <= 1'b1; ri <= ri + 8'd1; end
                end
            end
            S_WAIT: begin                                        // wait ms milliseconds, then go on with the list
                if (dc == MS_CLKS - 1) begin dc <= 32'd0; if (ms == 16'd1) st <= st_nx; else ms <= ms - 16'd1; end
                else dc <= dc + 32'd1;
            end
            S_FETCH: begin                                       // a word of the picture = 4 pixels (not for a black frame)
                if (wi == 15'd19200) st <= S_END;
                else if (guard == 9'd0) begin
                    if (!base_ok) begin base <= show_s[2] ? 22'h350000 : 22'h300000; base_ok <= 1'b1; end          // the surface of this frame
                    else if (txt_mode) begin tk <= 3'd0; st <= S_TXT; end                                                      // the text screen
                    else if (!on_f) begin word <= 32'd0; lane <= 2'd0; lk <= 2'd0; pa <= 8'd0; st <= S_LK; end
                    else begin s_addr <= base + {5'd0, wi, 2'b00}; s_req <= 1'b1; st <= S_FWAIT; end
                end
            end
            S_FWAIT: if (s_ack) begin                            // (the request goes down for one clock before the next: the other masters can come in)
                s_req <= 1'b0; word <= s_rdata; pa <= s_rdata[7:0]; lk <= 2'd0; lane <= 2'd0; st <= S_LK;
            end
            S_LK: begin                                          // the palette: the index is in pa, the colour is in pq two clocks later
                lk <= lk + 2'd1;
                if (lk == 2'd2) st <= S_HI;
            end
            S_TXT: begin                                         // the colour of the text pixel (txt_cx / txt_cy have been steady for 6 clocks)
                if (tk != 3'd5) tk <= tk + 3'd1;
                else if (!txt_busy) st <= S_HI;
            end
            S_HI: if (!tx_busy && !s_go) begin s_byte <= on_f ? pq[15:8] : txt_mode ? txt_tq[15:8] : 8'h00; s_dc <= 1'b1; s_go <= 1'b1; st <= S_LO; end
            S_LO: if (!tx_busy && !s_go) begin
                s_byte <= on_f ? pq[7:0] : txt_mode ? txt_tq[7:0] : 8'h00; s_dc <= 1'b1; s_go <= 1'b1;
                if (txt_mode) begin if (txt_cx == 9'd319) begin txt_cx <= 9'd0; txt_cy <= txt_cy + 8'd1; end else txt_cx <= txt_cx + 9'd1; end
                if (lane == 2'd3) begin wi <= wi + 15'd1; lane <= 2'd0; st <= S_FETCH; end
                else begin lane <= lane + 2'd1; word <= {8'd0, word[31:8]}; pa <= word[15:8]; lk <= 2'd0; tk <= 3'd0; st <= txt_mode ? S_TXT : S_LK; end
            end
            S_END: if (!tx_busy && !s_go) begin                  // the last byte has gone: CS high, and a pause (vbl)
                lcd_cs <= 1'b1; vbl <= 1'b1; dc <= 32'd0; st <= S_GAP;
            end
            S_GAP: begin
                if (dc >= GAP_CLKS) begin
                    lcd_cs <= 1'b0; ri <= 8'd0; st <= S_HDR; frame_tog <= ~frame_tog; fcnt <= fcnt + 4'd1; vbl <= 1'b0; guard <= 9'd400; on_f <= on_s[2]; base_ok <= 1'b0;
                end else dc <= dc + 32'd1;
            end
            default: st <= S_R0;
            endcase
        end
    end
endmodule
