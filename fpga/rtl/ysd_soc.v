// ============================================================
// YSD9000_poc  fpga/rtl/ysd_soc.v
// Version : 0.6.0
// Date    : 2026-12-27
// History :
//   0.6.0  2026-12-27  FFF08 (read): the display of the build (0 none, 1 HDMI, 2 SPI LCD); the boot ROM shows it in its title line.
//   0.5.2  2026-12-13  LCD builds: the kanji of the text screen (the decoder's look-ups on SDRAM master 1, the glyph lines on master 2, kanji_ok from the loader of the top module).
//   0.5.1  2026-12-13  LCD builds: the text screen of the panel (ysd8009_txt.v, 40 x 15 characters) follows the UART's bytes while the GPU is off; its busy flag is the UART's hold.
//   0.5.0  2026-12-08  Parameter LCD (with HDMI = 0): the GPU picture goes to an SPI panel (ysd8009_lcd.v, docs/YSD8009.md) instead of the HDMI screen: no text screen, the GPU and its picture read are there (the panel is master s).  Pins lcd_*.
//   0.4.0  2026-11-28  Parameter GPU: the YSD8008 GPU (ysd8008.v) at FFD40-FFD7F, with its two SDRAM masters (g_*: the engine, s_*: the picture read, in the clk_ps domain) and the picture on the HDMI screen (ysd8005 t_* / m_*).
//   0.3.4  2026-11-28  Parameter NPU: the YSD8007 NPU (ysd8007.v) at FFD00-FFD2B.
//   0.3.3  2026-10-25  The boot RAM is a single-port RAM (one address for the read and the write: a_m): the two address buses of 0.3.2 made the tool build a dual-port RAM, and single bits were stored wrongly on the board.
//   0.3.2  2026-10-25  The boot RAM is not read at the address it is being written to (the cycle B_BRAMW): a read and a write of the same word in the same clock of the block RAM flipped single bits on the board (found with the BRAM test of the SORA; the simulator does not show it).
//   0.1.0  2026-10-12  Initial release.
//   0.2.0  2026-10-21  Faster bus handshake (docs/PIPELINE.md, option C): the acknowledge and the read data come from the state of the bus FSM in the same clock (no registered b_ack, no B_ROM / B_GAP states); the boot ROM / boot RAM are read with the CPU's address at once.
//   0.3.1  2026-10-24  Parameter HDMI (0: the screen is not built: a faster model for the tests that do not look at it).
//   0.3.0  2026-10-23  Posted RAM write (RAM_POST): the bus FSM acknowledges a write to the RAM in the next clock; the next RAM access waits until the PSRAM has taken it.
//   0.2.2  2026-10-22  Parameter CPU_PREFETCH (the prefetch of one word in the CPU, option A of docs/PIPELINE.md).
//   0.2.1  2026-10-22  Parameter CPU_MERGE (passed to the CPU as FETCH_MERGE): 1 for the 4 MHz build, 0 for the 33.75 MHz build.
//   0.1.0  2026-10-19  YSD8005 kanji: clk_ps / rst_ps, kanji_ok and two PSRAM word-read masters (x1, x2) of the HDMI screen.
// ============================================================
// The YSD9000_poc machine: CPU + boot ROM / boot RAM (block RAM) + RAM (external, e.g. the PSRAM) + YSD8001 UART, YSD8002 timer,
// YSD8003 SD controller, YSD8004 interrupt controller, YSD8005 HDMI text display and the YSD8F00 exit / debug port.
//   00000-AFFFF RAM   F0000-F7FFF boot ROM (read only)   F8000-FBFFF boot RAM   FFC80.. I/O   anything else: bus error
// (the program ROM at B0000-EFFFF of the reference machine is not present: DOS mode only)
module ysd_soc #(
    parameter ROM_FILE   = "bootrom.mem",
    parameter [15:0] BAUD_RST = 16'd585,
    parameter [31:0] PERIOD_RST = 32'd675000,
    parameter        FONT_FILE   = "ysd8005_font.hex",
    parameter        CHARSET     = 1,         // YSD8005: the character set of the console bytes after the reset (0 raw, 1 UTF-8, 2 EUC-JP, 3 Shift_JIS)
    parameter        ROM_FOLD    = 1'b1,      // 1: the boot ROM is 8 KB (pages 0 and 7 of the 32 KB: the reset vector and the loader) -- the board has no BSRAM to spare; 0: all 32 KB
    parameter        SD_WRITE_EN = 1'b1,      // 1: YSD8003A (block write), 0: YSD8003 (read only)
    parameter        SD_WORD_PORT = 1'b1,     // the YSD8003A word port SD_DATAW (the Tang Nano 9K is built without it: its logic is 93% full without)
    parameter [7:0]  SD_SLOW_DIV = 8'd83,
    parameter [7:0]  SD_FAST_DIV = 8'd2,
    parameter [31:0] CLK_HZ      = 32'd33750000,   // the clock of the SoC (time-outs of the SD controller)
    parameter        CPU_MERGE   = 1'b1,           // 1: the CPU starts the instruction fetch in its boundary state (the 4 MHz build); 0: the 33.75 MHz build
    parameter        CPU_PREFETCH = 1'b1,          // 1: the CPU prefetches one word (needs CPU_MERGE)
    parameter        HDMI        = 1'b1,           // 0: no HDMI screen (it is not instantiated; its outputs are 0): a faster Verilator model for the tests that do not look at the screen (fpga/sim, soc_nh)
    parameter        LCD         = 1'b0,           // 1 (needs HDMI = 0, GPU = 1): the picture of the GPU on an SPI panel (ILI9341, ysd8009_lcd.v) in place of the HDMI screen; 0: no panel
    parameter [31:0] LCD_CLK_HZ  = 32'd72000000,   // the SDRAM clock (clk_ps) of the panel's timing
    parameter        LCD_SPI_HALF = 3,             // clk_ps clocks per half period of the panel's SCK (72 MHz / 6 = 12 MHz)
    parameter [7:0]  LCD_MADCTL  = 8'h28,          // the orientation of the panel (ILI9341 register 0x36; 0x28 = landscape, 0xE8 = turned by 180 degrees)
    parameter        GPU         = 1'b0,           // 1: the YSD8008 GPU at FFD40-FFD7F (with the HDMI screen: HDMI = 1; Tang Nano 20K); 0: absent (bus error)
    parameter        NPU         = 1'b0,           // 1: the YSD8007 NPU at FFD00-FFD2B (16 block RAMs: not for the Tang Nano 9K, which has none to spare); 0: absent (bus error)
    parameter        RAM_POST    = 1'b1            // 1: a write to the RAM is acknowledged when the bus FSM has taken it over (it goes on to the PSRAM behind the CPU)
) (
    input  wire        clk,
    input  wire        rst_n,
    // external RAM (word access with byte write)
    output wire        ram_req,
    output wire        ram_we,
    output wire        ram_byte,
    output wire [19:0] ram_addr,
    output wire [15:0] ram_wdata,
    input  wire        ram_ack,
    input  wire [15:0] ram_rdata,
    // the stream port of the NPU's DMA_IN (psram_if with STREAM; ram_s_ok = 0 where the RAM port has none: the NPU uses the word by word port)
    output wire        ram_s_go,
    output wire [19:0] ram_s_addr,
    output wire [15:0] ram_s_len,
    output wire        ram_s_take,
    input  wire        ram_s_ok,
    input  wire        ram_s_seq,
    input  wire [15:0] ram_s_data,
    input  wire        ram_s_idle,
    // pins
    output wire        uart_txd,
    input  wire        uart_rxd,
    output wire        sd_cs,
    output wire        sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    // YSD8005 HDMI text display: the pixel clock domain and the TMDS symbols (serialised in the top module)
    input  wire        clk_pix,
    input  wire        rst_pix,
    input  wire        pix_locked,
    output wire [9:0]  tmds_b,
    output wire [9:0]  tmds_g,
    output wire [9:0]  tmds_r,
    input  wire        clk_ps,         // the PSRAM clock domain of the HDMI screen: the kanji image look-ups
    input  wire        rst_ps,
    input  wire        kanji_ok,
    output wire        x1_req,
    output wire [21:0] x1_addr,
    input  wire        x1_ack,
    input  wire [15:0] x1_rdata,
    output wire        x2_req,
    output wire [21:0] x2_addr,
    input  wire        x2_ack,
    input  wire [15:0] x2_rdata,
    // YSD8008 GPU: two wide SDRAM masters (clk_ps domain; ysd_sdram_arb.v)
    output wire        g_req,
    output wire        g_we,
    output wire [21:0] g_addr,
    output wire [31:0] g_din,
    output wire [3:0]  g_be,
    input  wire        g_ack,
    input  wire [31:0] g_rdata,
    output wire        s_req,
    output wire [21:0] s_addr,
    input  wire        s_ack,
    input  wire [31:0] s_rdata,
    // status
    output wire        halted,
    output wire        done,           // the exit port was written
    output wire [7:0]  exit_code,
    output wire [4:0]  dbg_state,      // {sd init failed, sd init ok, sd busy, irq1, irq0}
    output reg         os_run,         // the boot loader has started the OS (it wrote A4 to FFF04); cleared by the reset and by the exit port (LED4)
    output wire [15:0] dbg_pc,
    output wire        dbg_boundary,
    // the SPI panel (LCD = 1; the SDRAM clock domain)
    output wire        lcd_cs,
    output wire        lcd_rst,
    output wire        lcd_dc,
    output wire        lcd_sck,
    output wire        lcd_mosi
);
    // ---------------------------------------------------------------- the CPU
    wire        b_req, b_we, b_byte;
    wire [19:0] b_addr;
    wire [15:0] b_wdata;
    wire        b_ack, b_err;
    wire [15:0] b_rdata;
    reg  [15:0] b_rdata_r;
    wire        irq0_ack, dfault;
    reg  [31:0] cyc;
    wire        t_irq, i_irq1;
    // ---- the system reset that YSD8F00 RESET (FFF06, value A5) asks for: it comes when the UART has sent what it holds (so that the last message
    //      of the system is not cut), lasts a few clocks, and resets the CPU and all peripherals like rst_n does.  RAM, PSRAM, the clocks are untouched.
    reg         rst_req, soft_rst;
    reg  [2:0]  soft_cnt;
    wire        rst_n_i = rst_n & ~soft_rst;                 // the reset of everything below
    reg         reset_wr;                                    // FFF06 <- A5 (one clock, from the bus FSM)
    always @(posedge clk) begin
        if (!rst_n) begin rst_req <= 1'b0; soft_rst <= 1'b0; soft_cnt <= 3'd0; end
        else begin
            if (reset_wr) rst_req <= 1'b1;
            if (soft_rst) begin
                if (soft_cnt == 3'd0) soft_rst <= 1'b0; else soft_cnt <= soft_cnt - 3'd1;
            end else if (rst_req && tx_idle) begin rst_req <= 1'b0; soft_rst <= 1'b1; soft_cnt <= 3'd4; end
        end
    end
    always @(posedge clk) cyc <= rst_n_i ? cyc + 32'd1 : 32'd0;
    ysd9000_cpu #(.FETCH_MERGE(CPU_MERGE), .PREFETCH(CPU_MERGE && CPU_PREFETCH)) cpu (.clk(clk), .rst_n(rst_n_i), .bus_req(b_req), .bus_we(b_we), .bus_byte(b_byte), .bus_addr(b_addr),
                     .bus_wdata(b_wdata), .bus_ack(b_ack), .bus_rdata(b_rdata), .bus_err(b_err), .irq0(t_irq), .irq1(i_irq1),
                     .irq0_ack(irq0_ack), .cyc(cyc), .halted(halted), .dfault(dfault), .dbg_pc(dbg_pc), .dbg_psw(), .dbg_boundary(dbg_boundary));

    // ---------------------------------------------------------------- address decode
    // ---------------------------------------------------------------- the RAM port: the CPU (cr_*) and the NPU's DMA (dm_*)
    // The owner changes only while no access is on (no request, no acknowledge).  The CPU wins a tie (a posted write of the CPU goes first), the DMA takes the gaps.
    reg        cr_req, cr_we, cr_byte;
    reg [19:0] cr_addr;
    reg [15:0] cr_wdata;
    wire       dm_req, dm_we;
    wire [19:0] dm_addr;
    wire [15:0] dm_wdata;
    reg        own_dma;
    assign ram_req   = own_dma ? dm_req   : cr_req;
    assign ram_we    = own_dma ? dm_we    : cr_we;
    assign ram_byte  = own_dma ? 1'b0     : cr_byte;
    assign ram_addr  = own_dma ? dm_addr  : cr_addr;
    assign ram_wdata = own_dma ? dm_wdata : cr_wdata;
    wire       cr_ack = ram_ack && !own_dma;
    wire       dm_ack = ram_ack && own_dma;
    always @(posedge clk) begin
        if (!rst_n_i) own_dma <= 1'b0;
        else if (!ram_req && !ram_ack) own_dma <= (dm_req && !cr_req);
    end

    wire is_ram = (b_addr[19:16] < 4'hB);                    // 00000-AFFFF (704 KB)
    wire is_rom = (b_addr[19:15] == 5'b11110);              // F0000-F7FFF
    wire is_bram = (b_addr[19:14] == 6'b111110);            // F8000-FBFFF
    wire is_io  = (b_addr[19:7] == 13'h1FF9);               // FFC80-FFCFF  (bits [19:7] of FFC80 = 1FF9)
    wire is_sim = (b_addr[19:4] == 16'hFFF0);               // FFF00-FFF0F
    wire is_npu = NPU && (b_addr[19:6] == 14'h3FF4 || b_addr[19:6] == 14'h3FB4) && (b_addr[5:0] < 6'h38);   // FFD00-FFD37 (YSD8007), and the same registers at FED00-FED37 (the page that SORA maps for F_NPU)
    wire is_gpu = GPU && (HDMI || LCD) && (b_addr[19:6] == 14'h3FF5 || b_addr[19:6] == 14'h3FB5);   // FFD40-FFD7F (YSD8008), and the same registers at FED40-FED7F (the page that SORA maps for a program with F_GPU)

    // the states of the bus FSM (below)
    localparam B_IDLE = 4'd0, B_ROM2 = 4'd2, B_RAM = 4'd3, B_IO_S = 4'd4, B_IO_T = 4'd5, B_ACK = 4'd6, B_BRAMW = 4'd7, B_RAMW = 4'd8;
    reg [3:0]  bst;
    // ---------------------------------------------------------------- block RAMs
    reg [15:0] rom [0:(ROM_FOLD ? 4095 : 16383)];
    reg [8*200-1:0] rom_name;
    initial begin
`ifdef VERILATOR
        if ($value$plusargs("rom=%s", rom_name)) $readmemh(rom_name, rom); else
`endif
        $readmemh(ROM_FILE, rom);
    end
    reg [7:0]  bram_lo [0:8191];
    reg [7:0]  bram_hi [0:8191];
    reg [15:0] rom_q;
    reg [7:0]  bram_q_lo, bram_q_hi;
    reg [13:0] a_r;                       // registered word address
    reg        bram_we_lo, bram_we_hi;
    reg [7:0]  bram_d_lo, bram_d_hi;
    wire [13:0] a_m = (bst == B_IDLE) ? b_addr[14:1] : a_r;        // (the CPU's address while the request is taken, the registered one after it: a write comes a clock later; the same address for the read and the write: a single-port RAM)        // (the CPU's address while the request is taken, the registered one after it: a write comes a clock later)
    always @(posedge clk) begin
        rom_q <= ROM_FOLD ? rom[{a_m[13:11] == 3'b111, a_m[10:0]}] : rom[a_m[13:0]];
        if (bram_we_lo) bram_lo[a_m[12:0]] <= bram_d_lo;
        if (bram_we_hi) bram_hi[a_m[12:0]] <= bram_d_hi;
        bram_q_lo <= bram_lo[a_m[12:0]];
        bram_q_hi <= bram_hi[a_m[12:0]];
    end

    // ---------------------------------------------------------------- I/O devices
    reg         d_rd, d_wr;
    reg  [11:0] d_a;                       // low 12 bits of the physical byte address
    reg  [7:0]  d_wd;
    wire [7:0]  u_rd, t_rd, s_rd, c_rd, h_rd;
    reg  [7:0]  d_rdata;
    reg         d_err;
    wire        sel_uart = (d_a >= 12'hC80 && d_a <= 12'hC87);
    wire        sel_tmr  = (d_a >= 12'hC90 && d_a <= 12'hC9F);
    wire        sel_sd   = (d_a >= 12'hCA0 && d_a <= 12'hCB1) || (d_a >= 12'hCB6 && d_a <= 12'hCB7);   // + the word port of the YSD8003A (SD_DATAW)
    wire        sel_hdmi = (d_a >= 12'hCC0 && d_a <= 12'hCC7);
    wire        sel_intc = (d_a >= 12'hCB2 && d_a <= 12'hCB5);
    wire        sel_sim  = (d_a[11:4] == 8'hF0);
    wire        sel_npu  = NPU && (d_a[11:6] == 6'b110100) && (d_a[5:0] < 6'h38);
    wire        sel_gpu  = GPU && (HDMI || LCD) && (d_a[11:6] == 6'b110101);
    wire [7:0]  p_rd;
    wire [7:0]  n_rd;
    wire        sd_ready;
    reg         x_exit;
    reg  [7:0]  x_code;
    reg         dbg_wr;
    reg  [7:0]  dbg_data;
    wire        sd_pulse;
    wire        rx_level, tx_ready, tx_idle, hdmi_hold, tx_stb;
    wire [7:0]  tx_byte;
    assign done = x_exit;
    assign exit_code = x_code;

    ysd8001 #(.BAUD_RST(BAUD_RST)) uart (.clk(clk), .rst_n(rst_n_i), .rd(d_rd && sel_uart), .wr(d_wr && sel_uart), .a(d_a[2:0]),
        .wdata(d_wd), .rdata(u_rd), .tx_hold(hdmi_hold), .tx_stb(tx_stb), .tx_byte(tx_byte), .dbg_wr(dbg_wr), .dbg_data(dbg_data), .rx_level(rx_level), .tx_ready(tx_ready), .tx_idle(tx_idle),
        .txd(uart_txd), .rxd(uart_rxd));
    ysd8002 #(.PERIOD_RST(PERIOD_RST)) timer (.clk(clk), .rst_n(rst_n_i), .wr(d_wr && sel_tmr), .rd(d_rd && sel_tmr), .a(d_a[3:0]),
        .wdata(d_wd), .rdata(t_rd), .cyc(cyc), .irq_req(t_irq), .irq_ack(irq0_ack));
    ysd8004 intc (.clk(clk), .rst_n(rst_n_i), .wr(d_wr && sel_intc), .a(d_a[1:0] - 2'd2),
        .wdata(d_wd), .rdata(c_rd), .src({tx_ready, sd_pulse, rx_level}), .irq1(i_irq1));
    wire [2:0] sd_dbg;
    ysd8003 #(.CLK_HZ(CLK_HZ), .WRITE_EN(SD_WRITE_EN), .WORD_PORT(SD_WORD_PORT), .SLOW_DIV(SD_SLOW_DIV), .FAST_DIV(SD_FAST_DIV)) sd (.clk(clk), .rst_n(rst_n_i), .rd(d_rd && sel_sd), .wr(d_wr && sel_sd),
        .a(d_a[4:0]), .wdata(d_wd), .rdata(s_rd), .ready(sd_ready), .irq_pulse(sd_pulse), .sd_cs(sd_cs), .sd_clk(sd_clk),
        .sd_mosi(sd_mosi), .sd_miso(sd_miso), .wp(1'b0), .dbg(sd_dbg));
    wire        lcd_hold;                               // the text screen of the SPI panel is busy (LCD builds)
    wire [23:0] hd_t_rgb, hd_m_rgb;
    wire        hd_t_de, hd_t_hs, hd_t_vs, hd_m_de, hd_m_hs, hd_m_vs;
    generate if (HDMI) begin : gh
        assign lcd_cs = 1'b1; assign lcd_rst = 1'b1; assign lcd_dc = 1'b0; assign lcd_sck = 1'b0; assign lcd_mosi = 1'b0;      // (no panel)
        ysd8005 #(.FONT_FILE(FONT_FILE), .CHARSET(CHARSET)) hdmi (.clk(clk), .rst_n(rst_n_i), .rd(d_rd && sel_hdmi), .wr(d_wr && sel_hdmi), .a(d_a[2:0]),
            .wdata(d_wd), .rdata(h_rd), .tap_stb(tx_stb), .tap_data(tx_byte), .hold(hdmi_hold),
            .clk_pix(clk_pix), .rst_pix(rst_pix), .locked(pix_locked), .clk_ps(clk_ps), .rst_ps(rst_ps), .kanji_ok(kanji_ok),
            .x1_req(x1_req), .x1_addr(x1_addr), .x1_ack(x1_ack), .x1_rdata(x1_rdata), .x2_req(x2_req), .x2_addr(x2_addr), .x2_ack(x2_ack), .x2_rdata(x2_rdata),
            .t_rgb(hd_t_rgb), .t_de(hd_t_de), .t_hs(hd_t_hs), .t_vs(hd_t_vs), .m_rgb(hd_m_rgb), .m_de(hd_m_de), .m_hs(hd_m_hs), .m_vs(hd_m_vs),
            .tmds_b(tmds_b), .tmds_g(tmds_g), .tmds_r(tmds_r));
        if (GPU) begin : ggpu
            ysd8008 gpu (.clk(clk), .rst_n(rst_n_i), .rd(d_rd && sel_gpu), .wr(d_wr && sel_gpu), .a(d_a[5:0]), .wdata(d_wd), .rdata(p_rd),
                .clk_ps(clk_ps), .rst_ps(rst_ps), .g_req(g_req), .g_we(g_we), .g_addr(g_addr), .g_din(g_din), .g_be(g_be), .g_ack(g_ack), .g_rdata(g_rdata),
                .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata),
                .clk_pix(clk_pix), .rst_pix(rst_pix), .t_de(hd_t_de), .t_hs(hd_t_hs), .t_vs(hd_t_vs), .t_rgb(hd_t_rgb),
                .o_de(hd_m_de), .o_hs(hd_m_hs), .o_vs(hd_m_vs), .o_rgb(hd_m_rgb),
                .lcd_on(), .lcd_show(), .lcd_pal_we(), .lcd_pal_idx(), .lcd_pal_rgb(), .lcd_frame_tog(1'b0), .lcd_vbl(1'b0));
        end else begin : gnogpu
            assign p_rd = 8'h00;
            assign g_req = 1'b0; assign g_we = 1'b0; assign g_addr = 22'd0; assign g_din = 32'd0; assign g_be = 4'd0; assign s_req = 1'b0; assign s_addr = 22'd0;
            assign hd_m_rgb = hd_t_rgb; assign hd_m_de = hd_t_de; assign hd_m_hs = hd_t_hs; assign hd_m_vs = hd_t_vs;
        end
    end else begin : gn                                 // no screen: it is seen as absent (no hold, no PSRAM reads, registers read 0)
        assign h_rd = 8'h00;
        assign hdmi_hold = lcd_hold;
        if (LCD && GPU) begin : glcd                    // the SPI panel: the GPU with the picture read of ysd8009_lcd.v (master s) in place of the scan of the HDMI screen
            wire        l_on, l_show, l_pal_we, l_ftog, l_vbl, gs_req;
            wire [7:0]  l_pal_idx;
            wire [23:0] l_pal_rgb;
            wire [21:0] gs_addr;
            wire        o_de_u, o_hs_u, o_vs_u;
            wire [23:0] o_rgb_u;
            ysd8008 #(.LCD(1'b1)) gpu (.clk(clk), .rst_n(rst_n_i), .rd(d_rd && sel_gpu), .wr(d_wr && sel_gpu), .a(d_a[5:0]), .wdata(d_wd), .rdata(p_rd),
                .clk_ps(clk_ps), .rst_ps(rst_ps), .g_req(g_req), .g_we(g_we), .g_addr(g_addr), .g_din(g_din), .g_be(g_be), .g_ack(g_ack), .g_rdata(g_rdata),
                .s_req(gs_req), .s_addr(gs_addr), .s_ack(s_ack), .s_rdata(s_rdata),
                .clk_pix(1'b0), .rst_pix(1'b1), .t_de(1'b0), .t_hs(1'b0), .t_vs(1'b0), .t_rgb(24'd0), .o_de(o_de_u), .o_hs(o_hs_u), .o_vs(o_vs_u), .o_rgb(o_rgb_u),
                .lcd_on(l_on), .lcd_show(l_show), .lcd_pal_we(l_pal_we), .lcd_pal_idx(l_pal_idx), .lcd_pal_rgb(l_pal_rgb), .lcd_frame_tog(l_ftog), .lcd_vbl(l_vbl));
            wire [8:0]  l_cx;
            wire [7:0]  l_cy;
            wire [15:0] l_tq;
            wire        l_blink;
            wire        l_busy;
            ysd8009_txt #(.FONT_FILE(FONT_FILE), .CHARSET(CHARSET)) txt (.clk(clk_ps), .rst(rst_ps), .clk_c(clk), .tap_stb(tx_stb), .tap_data(tx_byte), .hold(lcd_hold),
                .blink(l_blink), .kanji_ok(kanji_ok), .cx(l_cx), .cy(l_cy), .tq(l_tq), .busy(l_busy),
                .x1_req(x1_req), .x1_addr(x1_addr), .x1_ack(x1_ack), .x1_rdata(x1_rdata), .x2_req(x2_req), .x2_addr(x2_addr), .x2_ack(x2_ack), .x2_rdata(x2_rdata));
            ysd8009_lcd #(.CLK_HZ(LCD_CLK_HZ), .SPI_HALF(LCD_SPI_HALF), .MADCTL(LCD_MADCTL), .TEXT(1)) lcd (.clk(clk_ps), .rst(rst_ps), .clk_c(clk), .on(l_on), .show(l_show),
                .pal_we(l_pal_we), .pal_idx(l_pal_idx), .pal_rgb(l_pal_rgb), .s_req(s_req), .s_addr(s_addr), .s_ack(s_ack), .s_rdata(s_rdata), .frame_tog(l_ftog), .vbl(l_vbl),
                .txt_cx(l_cx), .txt_cy(l_cy), .txt_tq(l_tq), .txt_busy(l_busy), .txt_blink(l_blink),
                .lcd_cs(lcd_cs), .lcd_rst(lcd_rst), .lcd_dc(lcd_dc), .lcd_sck(lcd_sck), .lcd_mosi(lcd_mosi));
        end else begin : gnolcd
            assign lcd_hold = 1'b0;
            assign x1_req = 1'b0; assign x1_addr = 22'd0; assign x2_req = 1'b0; assign x2_addr = 22'd0;
            assign p_rd = 8'h00;
            assign g_req = 1'b0; assign g_we = 1'b0; assign g_addr = 22'd0; assign g_din = 32'd0; assign g_be = 4'd0; assign s_req = 1'b0; assign s_addr = 22'd0;
            assign lcd_cs = 1'b1; assign lcd_rst = 1'b1; assign lcd_dc = 1'b0; assign lcd_sck = 1'b0; assign lcd_mosi = 1'b0;
        end
        assign hd_t_rgb = 24'd0; assign hd_t_de = 1'b0; assign hd_t_hs = 1'b0; assign hd_t_vs = 1'b0; assign hd_m_rgb = 24'd0; assign hd_m_de = 1'b0; assign hd_m_hs = 1'b0; assign hd_m_vs = 1'b0;
        assign tmds_b = 10'd0;
        assign tmds_g = 10'd0;
        assign tmds_r = 10'd0;
    end endgenerate
    generate if (NPU) begin : gnpu
        ysd8007 npu (.clk(clk), .rst_n(rst_n_i), .rd(d_rd && sel_npu), .wr(d_wr && sel_npu), .a(d_a[5:0]), .wdata(d_wd), .rdata(n_rd),
                      .m_req(dm_req), .m_we(dm_we), .m_addr(dm_addr), .m_wdata(dm_wdata), .m_ack(dm_ack), .m_rdata(ram_rdata),
                      .s_go(ram_s_go), .s_addr(ram_s_addr), .s_len(ram_s_len), .s_take(ram_s_take), .s_ok(ram_s_ok), .s_seq(ram_s_seq), .s_data(ram_s_data), .s_idle(ram_s_idle));
    end else begin : gnn
        assign n_rd = 8'h00;
        assign dm_req = 1'b0; assign dm_we = 1'b0; assign dm_addr = 20'd0; assign dm_wdata = 16'd0;
        assign ram_s_go = 1'b0; assign ram_s_addr = 20'd0; assign ram_s_len = 16'd0; assign ram_s_take = 1'b0;
    end endgenerate
    assign dbg_state = {sd_dbg, i_irq1, t_irq};

    always @* begin
        d_err = 1'b0;
        if (sel_uart) d_rdata = u_rd;
        else if (sel_tmr) d_rdata = t_rd;
        else if (sel_sd) d_rdata = s_rd;
        else if (sel_intc) d_rdata = c_rd;
        else if (sel_hdmi) d_rdata = h_rd;
        else if (sel_npu) d_rdata = n_rd;
        else if (sel_gpu) d_rdata = p_rd;
        else if (sel_sim) d_rdata = (d_a[3:0] == 4'd8) ? (LCD ? 8'd2 : HDMI ? 8'd1 : 8'd0) : 8'd0;   // FFF08: the display of the build
        else begin d_rdata = 8'd0; d_err = 1'b1; end
    end

    // ---------------------------------------------------------------- bus FSM
    // IDLE -> (RAM | ROM/BRAM | I/O bytes | error) -> an acknowledge state: b_ack and b_rdata come from the state itself in the same clock (the CPU drops its
    // request at the end of that clock and the FSM is idle again).  The boot ROM / boot RAM are read with the CPU's address in IDLE (the data is there in B_ROM2).
    // An I/O word access is two byte accesses (even byte first); every byte takes: IO_S (set the address, pulse the strobe) -> IO_T (the devices see the strobe;
    // the read data is valid; a held SD STAT read repeats the strobe).
    reg [15:0] wd_r;
    reg [19:0] ad_r;
    reg        we_r, by_r, rg_rom, hi_byte, err_r;
    reg [7:0]  lo_r;
    assign b_ack   = (bst == B_ROM2) || (bst == B_ACK) || (bst == B_BRAMW) || (bst == B_RAMW) || (bst == B_RAM && cr_ack);
    assign b_err   = (bst == B_ACK) && err_r;
    assign b_rdata = (bst == B_ROM2) ? (rg_rom ? rom_q : {bram_q_hi, bram_q_lo}) : (bst == B_RAM) ? ram_rdata : b_rdata_r;
    always @(posedge clk) begin
        dbg_wr <= 1'b0; bram_we_lo <= 1'b0; bram_we_hi <= 1'b0; d_rd <= 1'b0; d_wr <= 1'b0; reset_wr <= 1'b0;
        if (cr_req && cr_ack && bst != B_RAM) cr_req <= 1'b0;                 // the posted write has reached the PSRAM
        if (!rst_n_i) begin
            bst <= B_IDLE; cr_req <= 1'b0; x_exit <= 1'b0; os_run <= 1'b0; x_code <= 8'd0; b_rdata_r <= 16'd0; err_r <= 1'b0; hi_byte <= 1'b0;
            a_r <= 14'd0; d_a <= 12'd0; d_wd <= 8'd0; cr_we <= 1'b0; cr_byte <= 1'b0; cr_addr <= 20'd0; cr_wdata <= 16'd0;
        end else case (bst)
            B_IDLE: if (b_req && !x_exit && !(is_ram && (cr_ack || cr_req))) begin
                ad_r <= b_addr; wd_r <= b_wdata; we_r <= b_we; by_r <= b_byte; err_r <= 1'b0; hi_byte <= 1'b0; rg_rom <= is_rom;
                if (is_ram) begin
                    cr_req <= 1'b1; cr_we <= b_we; cr_byte <= b_byte; cr_addr <= b_addr[19:0]; cr_wdata <= b_wdata;
                    bst <= (RAM_POST && b_we) ? B_RAMW : B_RAM;                // a posted write: acknowledged in the next clock, cr_req goes down when the PSRAM has it
                end else if (is_rom) begin
                    if (b_we) begin err_r <= 1'b1; bst <= B_ACK; end
                    else begin a_r <= b_addr[14:1]; bst <= B_ROM2; end
                end else if (is_bram) begin
                    a_r <= {1'b0, b_addr[13:1]};
                    if (b_we) begin
                        if (b_byte) begin
                            bram_we_lo <= ~b_addr[0]; bram_we_hi <= b_addr[0]; bram_d_lo <= b_wdata[7:0]; bram_d_hi <= b_wdata[7:0];
                        end else begin
                            bram_we_lo <= 1'b1; bram_we_hi <= 1'b1; bram_d_lo <= b_wdata[7:0]; bram_d_hi <= b_wdata[15:8];
                        end
                        bst <= B_BRAMW;
                    end else bst <= B_ROM2;
                end else if (is_io || is_sim || is_npu || is_gpu) begin
                    d_a <= b_addr[11:0]; d_wd <= b_wdata[7:0]; bst <= B_IO_S;
                end else begin err_r <= 1'b1; bst <= B_ACK; end
            end
            B_BRAMW: bst <= B_IDLE;                                         // (the write enables were set in IDLE: the byte is written at the end of this clock)
            B_ROM2: bst <= B_IDLE;
            B_RAMW: bst <= B_IDLE;
            B_RAM: if (cr_ack) begin cr_req <= 1'b0; bst <= B_IDLE; end
            B_IO_S: begin
                if (we_r) d_wr <= 1'b1; else d_rd <= 1'b1;
                bst <= B_IO_T;
            end
            B_IO_T: begin
                if (!we_r && !sd_ready) d_rd <= 1'b1;                      // the SD STAT read waits for the pended EXEC
                else begin
                    if (d_err) err_r <= 1'b1;
                    if (we_r && sel_sim) begin
                        if (d_a[3:0] == 4'd0) begin x_exit <= 1'b1; x_code <= d_wd; end
                        if (d_a[3:0] == 4'd2) begin dbg_wr <= 1'b1; dbg_data <= d_wd; end
                        if (d_a[3:0] == 4'd4 && d_wd == 8'hA4) os_run <= 1'b1;               // the loader hands over to the OS
                        if (d_a[3:0] == 4'd0) os_run <= 1'b0;                                 // exit
                        if (d_a[3:0] == 4'd6 && d_wd == 8'hA5) reset_wr <= 1'b1;             // RESET
                    end
                    if (!by_r && !hi_byte) begin                           // word access: now the odd byte
                        lo_r <= d_rdata; hi_byte <= 1'b1; d_a <= d_a + 12'd1; d_wd <= wd_r[15:8]; bst <= B_IO_S;
                    end else begin
                        b_rdata_r <= by_r ? {d_rdata, d_rdata} : {d_rdata, lo_r};
                        bst <= B_ACK;
                    end
                end
            end
            B_ACK: bst <= B_IDLE;
            default: bst <= B_IDLE;
        endcase
    end
endmodule
