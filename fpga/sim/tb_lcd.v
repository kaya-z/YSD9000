// ============================================================
// YSD9000_poc  fpga/sim/tb_lcd.v
// Version : 0.1.0
// Date    : 2026-12-08
// History :
//   0.1.0  2026-12-08  Initial release: a unit test of ysd8009_lcd.v with a model of the ILI9341 (SPI mode 0, DC), a model of the SDRAM master s and a palette.
// ============================================================
// Three frames: surface 0, then SHOW flips to surface 1 a few clocks after frame_tog (as the GPU does), then `on` = 0 (black).  Checks: the commands (reset, init, window, memory write),
// the SPI timing (mode 0, DC steady in a byte, CS), every pixel of every frame against the surface and the palette, the surface switch, the first read after the guard time, vbl / frame_tog.
// Run:  make -C fpga/sim lcd      (build/fpga/lcd/Vtb_lcd; prints "tb_lcd PASS" or "tb_lcd FAIL ...")
`timescale 1ns/1ps
module tb_lcd;
    localparam CLK_HZ = 2_000_000;                      // a slow "clock" keeps the milliseconds short in the simulation
    localparam HALF = 3;
    reg clk = 0, rst = 1;
    always #5 clk = ~clk;
    reg on = 1, show = 0;
    reg        pal_we = 0;
    reg [7:0]  pal_idx = 0;
    reg [23:0] pal_rgb = 0;
    wire        s_req;
    wire [21:0] s_addr;
    reg         s_ack = 0;
    reg  [31:0] s_rdata = 0;
    wire        frame_tog, vbl, lcd_cs, lcd_rst, lcd_dc, lcd_sck, lcd_mosi;
    ysd8009_lcd #(.CLK_HZ(CLK_HZ), .SPI_HALF(HALF), .MADCTL(8'h28), .GAP_US(1000)) dut (
        .clk(clk), .rst(rst), .clk_c(clk), .on(on), .show(show), .pal_we(pal_we), .pal_idx(pal_idx), .pal_rgb(pal_rgb),
        .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata), .frame_tog(frame_tog), .vbl(vbl),
        .lcd_cs(lcd_cs), .lcd_rst(lcd_rst), .lcd_dc(lcd_dc), .lcd_sck(lcd_sck), .lcd_mosi(lcd_mosi));

    integer errors = 0;
    task fail(input [255:0] msg);
        begin errors = errors + 1; if (errors < 20) $display("tb_lcd FAIL: %0s at %0t", msg, $time); end
    endtask

    // ------------------------------------------------ the palette that the test writes: R = i, G = 255 - i, B = i ^ 8'h55
    function [15:0] pal565(input [7:0] i);
        reg [7:0] r, g, b;
        begin r = i; g = 8'd255 - i; b = i ^ 8'h55; pal565 = {r[7:3], g[7:2], b[7:3]}; end
    endfunction
    function [7:0] pix(input integer surf, input integer p);        // the 8 bit index of a pixel
        pix = (p * 7 + surf * 13 + (p >> 8)) & 255;
    endfunction
    integer i;
    initial begin
        for (i = 0; i < 256; i = i + 1) begin
            @(posedge clk); pal_we <= 1; pal_idx <= i[7:0]; pal_rgb <= {i[7:0], 8'd255 - i[7:0], i[7:0] ^ 8'h55};
        end
        @(posedge clk); pal_we <= 0;
        #1 rst = 0;
    end
    initial begin #1; repeat (5) @(posedge clk); end

    // ------------------------------------------------ the SDRAM master s: an ack 3 .. 9 clocks after the request, once
    integer lat, seed = 1;
    integer first_read_t = 0, tog_t = 0;
    reg     got_first = 0;
    always @(posedge clk) begin
        s_ack <= 0;
        if (s_req && !s_ack) begin
            lat = 3 + ($urandom(seed) % 7);
            repeat (lat) @(posedge clk);
            if (s_req) begin
                if (!got_first) begin got_first = 1; first_read_t = $time; if ($time - tog_t < 4000) fail("the first read comes before the guard time (400 clocks)"); end
                begin : rd
                    integer surf, wd, k; reg [31:0] w;
                    surf = (s_addr >= 22'h350000) ? 1 : 0;
                    wd = (s_addr - (surf ? 22'h350000 : 22'h300000)) >> 2;
                    if (s_addr[1:0] != 0) fail("unaligned address");
                    for (k = 0; k < 4; k = k + 1) w[8*k +: 8] = pix(surf, wd * 4 + k);
                    s_rdata <= w;
                end
                s_ack <= 1;
            end
        end
    end

    // ------------------------------------------------ the ILI9341: bytes with the DC level, at the rising edge of SCK
    reg [7:0]  shreg = 0;
    integer    nb = 0;
    reg        dcb = 0, dc_ok = 1;
    integer    bytes_in_cs = 0;
    integer    nbytes = 0;
    reg [7:0]  cmdlog [0:255];
    integer    ncmd = 0;
    always @(posedge lcd_sck) begin
        if (lcd_cs) fail("SCK while CS is high");
        if (nb == 0) dcb = lcd_dc; else if (lcd_dc !== dcb) fail("DC changed inside a byte");
        shreg = {shreg[6:0], lcd_mosi};
        nb = nb + 1;
        if (nb == 8) begin nb = 0; nbytes = nbytes + 1; handle(dcb, shreg); end
    end
    // SPI clock period (mode 0 timing): the rising edges of SCK are 2 * HALF clocks apart at least
    time last_rise = 0;
    always @(posedge lcd_sck) begin
        if (last_rise != 0 && ($time - last_rise) < 10 * 2 * HALF - 1) begin
            if (nb != 1) fail("SCK period too short");        // (inside a byte; between bytes it is longer)
        end
        last_rise = $time;
    end

    // the stream of the pixels
    integer frame = 0;                                    // 1 .. 3 once the memory write of a frame has begun
    integer pxb = 0;                                      // the bytes of the pixels received in the frame
    reg     in_pix = 0;
    integer hdr_i = 0;                                    // position in the window commands
    reg [7:0] hdr [0:10];
    reg [7:0] hbyte;
    integer surf_of [1:3];
    integer on_of [1:3];
    reg [7:0] hi_b;
    integer px_bad = 0;
    initial begin
        hdr[0] = 8'h2A; hdr[1] = 0; hdr[2] = 0; hdr[3] = 1; hdr[4] = 8'h3F;
        hdr[5] = 8'h2B; hdr[6] = 0; hdr[7] = 0; hdr[8] = 0; hdr[9] = 8'hEF; hdr[10] = 8'h2C;
        surf_of[1] = 0; surf_of[2] = 1; surf_of[3] = 0;
        on_of[1] = 1;   on_of[2] = 1;   on_of[3] = 0;
    end
    reg seen_init_end = 0;
    reg [7:0] last_cmd = 0;
    integer   pcount = 0;
    task handle(input d, input [7:0] b);
        integer p; reg [15:0] exp;
        begin
            if (!seen_init_end) begin
                if (!d) begin cmdlog[ncmd] = b; ncmd = ncmd + 1; last_cmd = b; end
                if (!d && b == 8'h29) seen_init_end = 1;                        // display on: the frames follow
                if (d && last_cmd == 8'h36 && b != 8'h28) fail("MADCTL parameter");
                if (d && last_cmd == 8'h3A && b != 8'h55) fail("pixel format");
            end else if (!in_pix) begin
                if (hdr_i == 0) frame = frame + 1;
                if (b !== hdr[hdr_i] || d !== (hdr_i != 0 && hdr_i != 5 && hdr_i != 10)) fail("window command");
                hdr_i = hdr_i + 1;
                if (hdr_i == 11) begin hdr_i = 0; in_pix = 1; pxb = 0; end
            end else begin
                p = pxb >> 1;
                if (!d) fail("DC low in the pixel data");
                if (frame <= 3) begin
                    exp = on_of[frame] ? pal565(pix(surf_of[frame], p)) : 16'h0000;
                    if (!pxb[0]) hi_b = b;
                    else if ({hi_b, b} !== exp) begin px_bad = px_bad + 1; if (px_bad < 5) $display("pixel %0d frame %0d: got %h expected %h", p, frame, {hi_b, b}, exp); end
                end
                pxb = pxb + 1;
                if (pxb == 153600) in_pix = 0;
            end
        end
    endtask

    // ------------------------------------------------ frame_tog / vbl / SHOW (a few clocks after frame_tog, as the GPU does) / the guard time
    reg ft_q = 0;
    integer ftn = 0;
    always @(posedge clk) begin
        ft_q <= frame_tog;
        if (frame_tog != ft_q && !rst) begin
            ftn = ftn + 1;
            tog_t = $time;
            got_first = 0;
            if (vbl) fail("vbl high at the start of a frame");
            if (ftn == 2) begin repeat (8) @(posedge clk); show <= 1; repeat (40) @(posedge clk); on <= 0; end      // (`on` is taken at the start of a frame: it is for frame 3)
        end
    end

    // ------------------------------------------------ the reset time
    time rst_fall = 0, rst_rise = 0;
    always @(negedge lcd_rst) rst_fall = $time;
    always @(posedge lcd_rst) rst_rise = $time;

    // ------------------------------------------------ the end
    integer ends = 0;
    always @(posedge lcd_cs) if (seen_init_end) begin
        ends = ends + 1;
        if (!vbl) fail("vbl low in the pause");
        if (ends == 3) begin
            #1000;
            if (ncmd != 23) fail("the number of init commands");
            if (cmdlog[0] !== 8'h01) fail("the first command is not the software reset");
            if (cmdlog[ncmd-1] !== 8'h29) fail("the last init command is not display on");
            if (px_bad != 0) fail("wrong pixels");
            if (ftn != 3) fail("frame_tog count");
            if (rst_rise - rst_fall < 396000 || rst_rise - rst_fall > 404000) fail("the RESET pulse is not 20 ms");
            if (errors == 0) $display("tb_lcd PASS (init commands %0d, 3 frames of 76800 pixels, SPI bytes %0d)", ncmd, nbytes);
            else $display("tb_lcd FAIL (%0d errors)", errors);
            $finish;
        end
    end
    initial begin repeat (2000) #1_000_000; $display("tb_lcd FAIL: timeout (frame %0d, bytes %0d, st %0d)", frame, nbytes, dut.st); $finish; end   // (the delay is cut to 32 bits of ps: chunks of 1 ms)
endmodule
