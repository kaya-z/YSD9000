// ============================================================
// YSD9000_poc  fpga/rtl/ysd8003.v
// Version : 0.3.0
// Date    : 2026-12-02
// History :
//   0.3.0  2026-12-02  YSD8003A only: parameter WORD_PORT (1: the word port, 0: none and the single 512 byte buffer as before: the Tang Nano 9K, whose logic is 93% full, is built without it). The word port SD_DATAW (+16 low byte, +17 high byte: a 16 bit access reads / writes two buffer bytes, BUF_PTR += 2; the buffer is two banks of 256 bytes), SD_ID bit2 = 1.
//   0.2.4  2026-11-28  YSD8003A only (the YSD8003 is unchanged): the card size is read from the CSD (CMD9, after CMD58): SD_DISK (+E..+11) is a register, 0 until the initialisation succeeds, then (C_SIZE + 1) * 1024 (saturated at 0xFFFFFFFF); a SD_DISK read waits (`ready` low) while the initialisation runs (the OS reads it at boot);
//                      a write with LBA >= SD_DISK ends with SD_ERRCODE 2 (RANGE); a CSD that is not version 2.0 (CSD_STRUCTURE 1), or no answer to CMD9, is an INIT error.  (From the YSD8006 of the YSD8800, checked on the Tang Nano 9K.)
//   0.2.3  2026-11-26  c_ocr is reset in the command FSM only (it had two drivers: Gowin synthesis error EX2000, found on the board by the Tang Nano 9K check)
//   0.2.2  2026-11-26  YSD8003A only (WRITE_EN = 1; the YSD8003 is unchanged): (1) initialisation ends with CMD58: OCR bit 31 (power-up done) and bit 30 (CCS) must both be 1, else INIT error (a byte addressed SDSC v2 card would write
//                      another block); (2) EXEC takes WRITE_SETUP at once (exec_wr): a SD_CMD written while the EXEC is pended during the initialisation no longer changes it.
//   0.1.0  2026-10-12  Initial release.
//   0.2.1  2026-10-17  time-outs in clocks (INIT_TMO 2 s, EXEC_TMO 0.5 s, programming wait 250 ms; parameter CLK_HZ) instead of counts of bytes and tries
//   0.2.0  2026-10-17  YSD8003A: block write (WRITE_SETUP + EXEC = CMD24), SD_ERRCODE (+1), SD_ID (+D); WRITE_EN = 0 gives the YSD8003.
// ============================================================
// YSD8003A storage controller (docs/YSD8003A.md, ref/ysd8003_storage_design_v0_3.md, behaviour of src/sim/sim.c -sd 8003a): an SD card in SPI mode.
// WRITE_EN = 0: the read-only YSD8003 (WRITE_SETUP is only held, the registers +1 and +D read 0).
// 8-bit registers at +0 CMD, +2 STAT (bit1 ERROR, bit2 READY), +4..7 LBA, +8/9 BUF_PTR, +A DATA, +C IRQ_CTRL, +E..11 DISK size.
// After the reset the card is initialised by itself (CMD0, CMD8, ACMD41); an EXEC during that is pended.  EXEC reads one
// 512-byte block (CMD17) into the sector buffer; after WRITE_SETUP (used up by that EXEC) it writes the sector buffer to one block (CMD24).  `ready` is low while a STAT read must wait for a pended EXEC.
module ysd8003 #(parameter [31:0] DISK_SECTORS = 32'h00100000,
                parameter [31:0] CLK_HZ = 32'd33750000,   // the clock of this module (tn9k_top.v passes the real one) (the time-outs are in clocks: design doc 4.7)
                parameter        WRITE_EN = 1'b1,         // 1: YSD8003A (block write), 0: YSD8003
                parameter        WORD_PORT = 1'b1,        // YSD8003A: the word port SD_DATAW (two banks of 256 bytes); 0: none, one bank of 512 bytes (SD_ID bit2 = 0)
                parameter [7:0]  SLOW_DIV = 8'd83,        // SCK half period - 1 while initialising (400 kHz at 67.5 MHz)
                parameter [7:0]  FAST_DIV = 8'd2) (       // after it (about 11 MHz)
    input  wire       clk,
    input  wire       rst_n,
    input  wire       rd,
    input  wire       wr,
    input  wire [4:0] a,
    input  wire [7:0] wdata,
    output reg  [7:0] rdata,
    output wire       ready,          // 0: hold the STAT read (the CPU waits)
    output reg        irq_pulse,
    output reg        sd_cs,
    output wire       sd_clk,
    output wire       sd_mosi,
    input  wire       sd_miso,
    input  wire       wp,             // the card is write protected (SD_ID bit1)
    output wire [2:0] dbg              // {init failed, init_ok, busy}
);
    // ---- SPI byte engine (mode 0) ----
    reg        sp_start;
    reg  [7:0] sp_tx, sp_div;
    wire [7:0] sp_rx;
    wire       sp_busy;
    ysd8003_spi spi (.clk(clk), .rst_n(rst_n), .start(sp_start), .tx(sp_tx), .div(sp_div), .rx(sp_rx), .busy(sp_busy),
                 .sclk(sd_clk), .mosi(sd_mosi), .miso(sd_miso));

    // ---- registers ----
    reg [7:0]  cmd, irqctrl;
    reg [1:0]  stat_bits;                    // {READY, ERROR} = stat[2:1]
    reg [31:0] lba;
    reg [8:0]  bufptr;
    reg        busy_latch, init_active, init_ok, exec_pending, exec_active, in_flight;
    reg        want_exec;                        // an EXEC waits for the main FSM
    reg        wr_pend, op_write;                // WRITE_SETUP given / the transfer is a write
    reg        exec_wr;                          // the accepted EXEC is a write (WRITE_SETUP taken at the EXEC, not when it starts)
    reg  [1:0] c_ocr;                            // OCR bit 31 (power-up done) and 30 (CCS) of the last command with a 4 byte answer (CMD58)
    reg [3:0]  errcode;                          // SD_ERRCODE
    reg [31:0] disk_sec;                         // YSD8003A: the card size in blocks, from the CSD (0 until the initialisation succeeds)
    reg [1:0]  csd_struct;                       // CSD byte 0 [7:6]
    reg [21:0] csd_csize;                        // C_SIZE = {byte 7 [5:0], byte 8, byte 9}
    reg        csd_bad;                          // CMD9 failed (R1, token)
    wire [32:0] csd_total = {1'b0, csd_csize, 10'b0} + 33'd1024;   // (C_SIZE + 1) * 1024
    wire [31:0] disk_size = WRITE_EN ? disk_sec : DISK_SECTORS;
    localparam WP = WRITE_EN && WORD_PORT;
    wire [7:0] sbuf_rd, rd_e, rd_o;              // the byte at BUF_PTR (registered: one clock behind BUF_PTR); the pair of the word port
    wire [7:0] stat = {5'b0, stat_bits[1], stat_bits[0], 1'b0};
    wire       stat_idle = (stat[2:1] != 2'b00);
    // a SD_DISK read (YSD8003A) waits for the end of the initialisation: the size comes from the CSD, and the OS reads it at boot (a card that does not answer ends the wait in INIT_TMO)
    assign ready = !(rd && a == 5'h02 && exec_active && !stat_idle) && !(WRITE_EN && rd && a >= 5'h0E && a <= 5'h11 && init_active);
    assign dbg = {!init_active && !init_ok, init_ok, in_flight | init_active};

    // buffer port (CPU side)
    wire xfer_wr    = WRITE_EN && (in_flight || exec_pending || want_exec);       // a transfer (or a pended one): the buffer belongs to the card
    wire xfer_wr_op = WRITE_EN && in_flight && op_write;                          // a write is sending the buffer: BUF_PTR is its address
    wire buf_cpu_wr = wr && a == 5'h0A && !xfer_wr;
    wire wp_lo      = WP && wr && a == 5'h16 && !xfer_wr;                         // word port, low byte: the even byte of the pair at BUF_PTR
    wire wp_hi      = WP && wr && a == 5'h17 && !xfer_wr;                         // word port, high byte: the odd byte; BUF_PTR += 2
    reg  buf_eng_wr; reg [8:0] buf_eng_addr; reg [7:0] buf_eng_data;
    generate if (WP) begin : g_wp
        reg [7:0]  sbuf_e [0:255];                   // the sector buffer: two banks, the even and the odd bytes (the word port reads a pair in one access)
        reg [7:0]  sbuf_o [0:255];
        reg [7:0]  r_e, r_o;
        reg        ptr0_d;                           // bufptr[0] of the clock in which r_e / r_o were read
        wire [7:0] bw_a = buf_eng_wr ? buf_eng_addr[8:1] : bufptr[8:1];
        wire [7:0] bw_d = buf_eng_wr ? buf_eng_data : wdata;
        wire       bw_e = buf_eng_wr ? !buf_eng_addr[0] : ((buf_cpu_wr && !bufptr[0]) || wp_lo);
        wire       bw_o = buf_eng_wr ? buf_eng_addr[0]  : ((buf_cpu_wr && bufptr[0])  || wp_hi);
        always @(posedge clk) begin
            if (bw_e) sbuf_e[bw_a] <= bw_d;
            if (bw_o) sbuf_o[bw_a] <= bw_d;
            r_e <= sbuf_e[bufptr[8:1]];
            r_o <= sbuf_o[bufptr[8:1]];
            ptr0_d <= bufptr[0];
        end
        assign rd_e = r_e; assign rd_o = r_o;
        assign sbuf_rd = ptr0_d ? r_o : r_e;
    end else begin : g_sb
        reg [7:0]  sbuf [0:511];                     // one bank of 512 bytes
        reg [7:0]  r;
        always @(posedge clk) begin
            if (buf_eng_wr) sbuf[buf_eng_addr] <= buf_eng_data;
            else if (buf_cpu_wr) sbuf[bufptr] <= wdata;
            r <= sbuf[bufptr];
        end
        assign rd_e = 8'd0; assign rd_o = 8'd0;
        assign sbuf_rd = r;
    end endgenerate

    // ---- command FSM: [dummy FF] cmd arg(4) crc, then poll R1 (up to 16 bytes), optionally 4 more bytes (R7), optional CS release ----
    localparam C_IDLE = 4'd0, C_TX = 4'd1, C_TXW = 4'd2, C_R1 = 4'd3, C_R1W = 4'd4, C_R7 = 4'd5, C_R7W = 4'd6, C_TAIL = 4'd7,
               C_TAILW = 4'd8, C_END = 4'd9;
    reg [3:0]  cst;
    reg        c_go, c_r7, c_keep, c_done;
    reg [5:0]  c_num;
    reg [31:0] c_arg;
    reg [7:0]  c_crc, c_r1;
    reg [3:0]  c_idx, c_nb;
    wire [47:0] c_frame = {2'b01, c_num, c_arg, c_crc};
    wire       sp_free = !sp_busy && !sp_start;
    always @(posedge clk) begin
        c_done <= 1'b0; cs_start <= 1'b0;
        if (!rst_n) begin cst <= C_IDLE; c_idx <= 4'd0; c_nb <= 4'd0; c_r1 <= 8'hFF; c_cs_hi <= 1'b1; c_ocr <= 2'b00; end   // (c_ocr has this one driver)
        else case (cst)
            C_IDLE: if (c_go) begin c_cs_hi <= 1'b0; c_idx <= 4'd0; cst <= C_TX; end
            C_TX: if (sp_free) begin
                cs_tx <= (c_idx == 4'd0) ? 8'hFF : c_frame[47 - 8*(c_idx - 4'd1) -: 8]; cs_start <= 1'b1; cst <= C_TXW;
            end
            C_TXW: if (sp_free && !cs_start) begin
                c_idx <= c_idx + 4'd1;
                if (c_idx == 4'd6) begin c_nb <= 4'd0; cst <= C_R1; end else cst <= C_TX;
            end
            C_R1: if (sp_free) begin cs_tx <= 8'hFF; cs_start <= 1'b1; cst <= C_R1W; end
            C_R1W: if (sp_free && !cs_start) begin
                c_nb <= c_nb + 4'd1;
                if (sp_rx != 8'hFF) begin c_r1 <= sp_rx; c_nb <= 4'd0; cst <= c_r7 ? C_R7 : C_TAIL; end
                else if (c_nb == 4'd15) begin c_r1 <= 8'hFF; cst <= C_TAIL; end
                else cst <= C_R1;
            end
            C_R7: if (sp_free) begin cs_tx <= 8'hFF; cs_start <= 1'b1; cst <= C_R7W; end
            C_R7W: if (sp_free && !cs_start) begin
                c_nb <= c_nb + 4'd1;
                if (c_nb == 4'd0) c_ocr <= sp_rx[7:6];
                cst <= (c_nb == 4'd3) ? C_TAIL : C_R7;
            end
            C_TAIL: if (c_keep) cst <= C_END;
                    else if (sp_free) begin c_cs_hi <= 1'b1; cs_tx <= 8'hFF; cs_start <= 1'b1; cst <= C_TAILW; end
            C_TAILW: if (sp_free && !cs_start) cst <= C_END;
            C_END: begin c_done <= 1'b1; cst <= C_IDLE; end
            default: cst <= C_IDLE;
        endcase
    end
    reg        c_cs_hi, cs_start;
    reg        blk;                            // a block read is in progress: CS stays low
    reg  [7:0] cs_tx;
    // the shared SPI engine: the command FSM or the main FSM (m_start / m_tx) drive it
    reg        m_start;
    reg  [7:0] m_tx;
    always @* begin
        sp_start = cs_start | m_start;
        sp_tx = cs_start ? cs_tx : m_tx;
    end

    // ---- main FSM ----
    localparam M_POR = 5'd0, M_CLKS = 5'd1, M_CMD0 = 5'd2, M_CMD0R = 5'd3, M_CMD8 = 5'd4, M_CMD8R = 5'd5, M_APP = 5'd6,
               M_APPR = 5'd7, M_ACMD = 5'd8, M_ACMDR = 5'd9, M_IDLE = 5'd10, M_READ = 5'd11, M_READR = 5'd12, M_TOKEN = 5'd13,
               M_DATA = 5'd14, M_CRC = 5'd15,
               M_WRITE = 5'd16, M_WRITER = 5'd17, M_WGAP = 5'd18, M_WTOK = 5'd19, M_WDATA = 5'd20, M_WCRC = 5'd21,
               M_WRESP = 5'd22, M_WBUSY = 5'd23, M_CMD58 = 5'd24, M_CMD58R = 5'd25,
               M_CMD9 = 5'd26, M_CMD9R = 5'd27, M_CTOK = 5'd28, M_CDAT = 5'd29, M_CCRC = 5'd30, M_CFIN = 5'd31;   // YSD8003A: read the CSD (the card size)
    reg [4:0]  ms;
    reg [23:0] tmo;                              // the power-up wait
    reg [31:0] wd;                               // watchdog of the phase (init, a transfer, the programming wait of a write)
    localparam [31:0] INIT_LIM = {CLK_HZ[30:0], 1'b0};      // INIT_TMO  2 s   (the ACMD41_TMO of 1.5 s is covered by it)
    localparam [31:0] EXEC_LIM = {1'b0, CLK_HZ[31:1]};      // EXEC_TMO  0.5 s (a block read, and the transfer part of a write)
    localparam [31:0] WR_LIM   = {2'b0, CLK_HZ[31:2]};      // the card's programming time of a write: 250 ms
    reg [15:0] tries;
    reg [9:0]  nb;
    reg        wait_byte;
    always @(posedge clk) sd_cs <= !rst_n ? 1'b1 : ~(((cst != C_IDLE) && !c_cs_hi) || blk);

    task finish_exec(input ok, input [3:0] code);
        begin
            in_flight <= 1'b0; exec_active <= 1'b0; blk <= 1'b0;
            stat_bits <= ok ? 2'b10 : 2'b01; errcode <= ok ? 4'd0 : code;
            if (irqctrl[0]) irq_pulse <= 1'b1;
        end
    endtask

    always @(posedge clk) begin
        irq_pulse <= 1'b0; m_start <= 1'b0; buf_eng_wr <= 1'b0; c_go <= 1'b0;
        if (!rst_n) begin
            wr_pend <= 1'b0; op_write <= 1'b0; exec_wr <= 1'b0; errcode <= 4'd0;
            cmd <= 8'd0; irqctrl <= 8'd0; stat_bits <= 2'b10; lba <= 32'd0; bufptr <= 9'd0; busy_latch <= 1'b0;
            init_active <= 1'b1; init_ok <= 1'b0; exec_pending <= 1'b0; exec_active <= 1'b0; in_flight <= 1'b0;
            ms <= M_POR; sp_div <= SLOW_DIV; tmo <= 24'd0; wd <= 32'd0; tries <= 16'd0; want_exec <= 1'b0; m_tx <= 8'hFF; blk <= 1'b0;
            nb <= 10'd0; c_r7 <= 1'b0; c_keep <= 1'b0; disk_sec <= 32'd0; csd_struct <= 2'd0; csd_csize <= 22'd0; csd_bad <= 1'b0;
        end else begin
            // ---- register interface ----
            if (rd && a == 5'h02) busy_latch <= 1'b0;
            if (rd && a == 5'h0A && !xfer_wr_op) bufptr <= bufptr + 9'd1;
            if (buf_cpu_wr) bufptr <= bufptr + 9'd1;
            if (WP && rd && a == 5'h17 && !xfer_wr_op) bufptr <= bufptr + 9'd2;      // the word port: the pair at BUF_PTR (rounded down to even), then BUF_PTR += 2
            if (wp_hi) bufptr <= bufptr + 9'd2;
            if (wr) case (a)
                5'h00: begin
                    cmd <= wdata;
                    if (wdata == 8'd0) wr_pend <= 1'b0;                                          // READ_SETUP
                    if (wdata == 8'd1) wr_pend <= WRITE_EN;                                      // WRITE_SETUP
                    if (wdata == 8'd2 && !in_flight && !exec_pending && !want_exec) begin       // EXEC
                        busy_latch <= 1'b1; stat_bits <= 2'b00; bufptr <= 9'd0; errcode <= 4'd0;
                        exec_wr <= wr_pend && WRITE_EN; wr_pend <= 1'b0;                          // WRITE_SETUP is used up by this EXEC
                        if (init_active) begin exec_pending <= 1'b1; exec_active <= 1'b1; end
                        else begin exec_active <= 1'b0; want_exec <= 1'b1; end
                    end
                end
                5'h04: lba[7:0] <= wdata;
                5'h05: lba[15:8] <= wdata;
                5'h06: lba[23:16] <= wdata;
                5'h07: lba[31:24] <= wdata;
                5'h08: if (!xfer_wr_op) bufptr[7:0] <= wdata;
                5'h09: if (!xfer_wr_op) bufptr[8] <= wdata[0];
                5'h0C: irqctrl <= {6'b0, wdata[1:0]};
                default: ;
            endcase
            // ---- sequencing ----
            wd <= wd + 32'd1;                          // (a clear of wd below wins)
            case (ms)
            M_POR: begin tmo <= tmo + 24'd1; if (tmo[16]) begin tmo <= 24'd0; nb <= 10'd0; ms <= M_CLKS; end end
            M_CLKS: if (cst == C_IDLE && sp_free && !wait_byte) begin               // 10 bytes of clocks with CS high
                if (nb == 10'd10) begin ms <= M_CMD0; tries <= 16'd0; nb <= 10'd0; end
                else begin m_tx <= 8'hFF; m_start <= 1'b1; nb <= nb + 10'd1; end
            end
            M_CMD0: begin c_num <= 6'd0; c_arg <= 32'd0; c_crc <= 8'h95; c_r7 <= 1'b0; c_keep <= 1'b0; c_go <= 1'b1; ms <= M_CMD0R; end
            M_CMD0R: if (c_done) begin
                if (c_r1 == 8'h01) ms <= M_CMD8;
                else begin tries <= tries + 16'd1; ms <= (tries == 16'd20) ? M_IDLE : M_CMD0; if (tries == 16'd20) fail_init(); end
            end
            M_CMD8: begin c_num <= 6'd8; c_arg <= 32'h000001AA; c_crc <= 8'h87; c_r7 <= 1'b1; c_keep <= 1'b0; c_go <= 1'b1; ms <= M_CMD8R; end
            M_CMD8R: if (c_done) begin
                if (c_r1 == 8'h01) begin tries <= 16'd0; ms <= M_APP; end
                else begin ms <= M_IDLE; fail_init(); end                            // not an SDHC/SDXC (version 2) card
            end
            M_APP: begin c_num <= 6'd55; c_arg <= 32'd0; c_crc <= 8'h65; c_r7 <= 1'b0; c_keep <= 1'b0; c_go <= 1'b1; ms <= M_APPR; end
            M_APPR: if (c_done) ms <= M_ACMD;
            M_ACMD: begin c_num <= 6'd41; c_arg <= 32'h40000000; c_crc <= 8'h77; c_r7 <= 1'b0; c_keep <= 1'b0; c_go <= 1'b1; ms <= M_ACMDR; end
            M_ACMDR: if (c_done) begin
                if (c_r1 == 8'h00 && WRITE_EN) ms <= M_CMD58;                              // ready: (YSD8003A only) read the OCR
                else if (c_r1 == 8'h00) begin                                            // YSD8003: as before, no CMD58
                    init_active <= 1'b0; init_ok <= 1'b1; sp_div <= FAST_DIV; ms <= M_IDLE;
                    if (exec_pending) begin exec_pending <= 1'b0; want_exec <= 1'b1; end
                end
                else if (c_r1 == 8'h01) begin ms <= M_APP; end                           // until INIT_TMO
                else begin ms <= M_IDLE; fail_init(); end
            end
            M_CMD58: begin c_num <= 6'd58; c_arg <= 32'd0; c_crc <= 8'hFD; c_r7 <= 1'b1; c_keep <= 1'b0; c_go <= 1'b1; ms <= M_CMD58R; end
            M_CMD58R: if (c_done) begin
                if (c_r1 == 8'h00 && c_ocr == 2'b11) ms <= M_CMD9;                       // powered up and CCS = 1: block addressing (SDHC / SDXC); next the card size
                else begin ms <= M_IDLE; fail_init(); end                                // CMD58 refused, or a byte addressed SDSC card
            end
            // ---- CMD9 (YSD8003A): R1, token FE (up to 1000 bytes), the 16 bytes of the CSD, CRC 2 bytes; CS is released with one dummy byte, also on a failure ----
            M_CMD9: begin blk <= 1'b1; csd_bad <= 1'b0; c_num <= 6'd9; c_arg <= 32'd0; c_crc <= 8'hFF; c_r7 <= 1'b0; c_keep <= 1'b1; c_go <= 1'b1; ms <= M_CMD9R; end
            M_CMD9R: if (c_done) begin
                if (c_r1 != 8'h00) begin csd_bad <= 1'b1; blk <= 1'b0; wait_byte <= 1'b0; ms <= M_CFIN; end
                else begin nb <= 10'd0; wait_byte <= 1'b0; ms <= M_CTOK; end
            end
            M_CTOK: if (sp_free && !m_start) begin
                if (wait_byte) begin
                    wait_byte <= 1'b0; nb <= nb + 10'd1;
                    if (sp_rx == 8'hFE) begin nb <= 10'd0; ms <= M_CDAT; end
                    else if (nb == 10'd999) begin csd_bad <= 1'b1; blk <= 1'b0; ms <= M_CFIN; end
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_CDAT: if (sp_free && !m_start) begin
                if (wait_byte) begin
                    wait_byte <= 1'b0; nb <= nb + 10'd1;
                    if (nb == 10'd0) csd_struct <= sp_rx[7:6];
                    if (nb == 10'd7) csd_csize[21:16] <= sp_rx[5:0];                       // (bits 7:6 are reserved)
                    if (nb == 10'd8) csd_csize[15:8] <= sp_rx;
                    if (nb == 10'd9) csd_csize[7:0] <= sp_rx;
                    if (nb == 10'd15) begin nb <= 10'd0; ms <= M_CCRC; end
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_CCRC: if (sp_free && !m_start) begin                                       // the value is not checked
                if (wait_byte) begin
                    wait_byte <= 1'b0; nb <= nb + 10'd1;
                    if (nb == 10'd1) begin blk <= 1'b0; ms <= M_CFIN; end
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_CFIN: if (sp_free && !m_start) begin                                       // CS is high: one dummy byte, then the result
                if (wait_byte) begin
                    wait_byte <= 1'b0; ms <= M_IDLE;
                    if (!csd_bad && csd_struct == 2'd1) begin                             // CSD version 2.0 (SDHC / SDXC): C_SIZE gives the size
                        disk_sec <= csd_total[32] ? 32'hFFFFFFFF : csd_total[31:0];
                        init_active <= 1'b0; init_ok <= 1'b1; sp_div <= FAST_DIV;
                        if (exec_pending) begin exec_pending <= 1'b0; want_exec <= 1'b1; end
                    end else fail_init();                                                // no answer to CMD9, or another CSD version: DISK stays 0
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_IDLE: if (want_exec) begin
                want_exec <= 1'b0;
                op_write <= exec_wr;
                if (!init_ok) begin stat_bits <= 2'b01; errcode <= 4'd1; exec_active <= 1'b0; if (irqctrl[0]) irq_pulse <= 1'b1; end
                else if (WRITE_EN && exec_wr && wp) begin stat_bits <= 2'b01; errcode <= 4'd8; exec_active <= 1'b0; if (irqctrl[0]) irq_pulse <= 1'b1; end
                else if (WRITE_EN && exec_wr && lba >= disk_sec) begin stat_bits <= 2'b01; errcode <= 4'd2; exec_active <= 1'b0; if (irqctrl[0]) irq_pulse <= 1'b1; end   // RANGE (a write only)
                else begin in_flight <= 1'b1; wd <= 32'd0; ms <= exec_wr ? M_WRITE : M_READ; end
            end
            M_READ: begin blk <= 1'b1; c_num <= 6'd17; c_arg <= lba; c_crc <= 8'hFF; c_r7 <= 1'b0; c_keep <= 1'b1; c_go <= 1'b1; ms <= M_READR; end
            M_READR: if (c_done) begin
                if (c_r1 != 8'h00) begin finish_exec(1'b0, 4'd3); ms <= M_IDLE; end
                else begin nb <= 10'd0; wait_byte <= 1'b0; ms <= M_TOKEN; end
            end
            M_TOKEN: if (sp_free && !m_start) begin
                if (wait_byte) begin
                    wait_byte <= 1'b0;
                    if (sp_rx == 8'hFE) begin nb <= 10'd0; ms <= M_DATA; end
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_DATA: if (sp_free && !m_start) begin
                if (wait_byte) begin
                    wait_byte <= 1'b0;
                    buf_eng_wr <= 1'b1; buf_eng_addr <= nb[8:0]; buf_eng_data <= sp_rx;
                    nb <= nb + 10'd1;
                    if (nb == 10'd511) begin nb <= 10'd0; ms <= M_CRC; end
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_CRC: if (sp_free && !m_start) begin
                if (wait_byte) begin
                    wait_byte <= 1'b0; nb <= nb + 10'd1;
                    if (nb == 10'd1) begin finish_exec(1'b1, 4'd0); ms <= M_IDLE; end
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            // ---- block write: CMD24, R1, gap, token FE, 512 bytes from the sector buffer (BUF_PTR is the address), CRC FF FF, data response, busy ----
            M_WRITE: begin blk <= 1'b1; c_num <= 6'd24; c_arg <= lba; c_crc <= 8'hFF; c_r7 <= 1'b0; c_keep <= 1'b1; c_go <= 1'b1; ms <= M_WRITER; end
            M_WRITER: if (c_done) begin
                if (c_r1 != 8'h00) begin finish_exec(1'b0, 4'd3); ms <= M_IDLE; end
                else begin bufptr <= 9'd0; wait_byte <= 1'b0; ms <= M_WGAP; end
            end
            M_WGAP: if (sp_free && !m_start) begin
                if (wait_byte) begin wait_byte <= 1'b0; ms <= M_WTOK; end
                else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_WTOK: if (sp_free && !m_start) begin
                if (wait_byte) begin wait_byte <= 1'b0; nb <= 10'd0; ms <= M_WDATA; end
                else begin m_tx <= 8'hFE; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_WDATA: if (sp_free && !m_start) begin
                if (wait_byte) begin
                    wait_byte <= 1'b0; nb <= nb + 10'd1;
                    if (nb == 10'd511) begin nb <= 10'd0; ms <= M_WCRC; end
                end else begin m_tx <= sbuf_rd; m_start <= 1'b1; wait_byte <= 1'b1; bufptr <= bufptr + 9'd1; end   // (the next byte is read while this one is sent; 512 steps wrap BUF_PTR to 0)
            end
            M_WCRC: if (sp_free && !m_start) begin
                if (wait_byte) begin
                    wait_byte <= 1'b0; nb <= nb + 10'd1;
                    if (nb == 10'd1) begin nb <= 10'd0; ms <= M_WRESP; end
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_WRESP: if (sp_free && !m_start) begin
                if (wait_byte) begin
                    wait_byte <= 1'b0;
                    if (sp_rx[4:0] == 5'h05) begin wd <= 32'd0; ms <= M_WBUSY; end                      // accepted
                    else begin finish_exec(1'b0, (sp_rx[4:0] == 5'h0B) ? 4'd5 : 4'd6); ms <= M_IDLE; end   // CRC error / write error / anything else
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            M_WBUSY: if (sp_free && !m_start) begin                                                      // the card holds DO low while it programs
                if (wait_byte) begin
                    wait_byte <= 1'b0;
                    if (sp_rx == 8'hFF) begin finish_exec(1'b1, 4'd0); ms <= M_IDLE; end
                end else begin m_tx <= 8'hFF; m_start <= 1'b1; wait_byte <= 1'b1; end
            end
            default: ms <= M_IDLE;
            endcase
            // ---- time-outs (design doc 4.7): they end the phase with an error so that the CPU never waits for ever
            if (init_active && wd >= INIT_LIM) begin fail_init(); blk <= 1'b0; ms <= M_IDLE; end
            else if (in_flight && (ms == M_WBUSY ? wd >= WR_LIM : wd >= EXEC_LIM)) begin
                finish_exec(1'b0, (ms == M_WBUSY) ? 4'd7 : (ms >= M_WRITE) ? 4'd6 : 4'd4); ms <= M_IDLE;
            end
        end
    end
    task fail_init;
        begin
            init_active <= 1'b0; init_ok <= 1'b0; stat_bits <= 2'b01; exec_pending <= 1'b0; exec_active <= 1'b0; errcode <= 4'd1; wr_pend <= 1'b0;
            if (irqctrl[0]) irq_pulse <= 1'b1;
        end
    endtask

    // ---- reads ----
    always @* begin
        case (a)
            5'h00: rdata = cmd;
            5'h01: rdata = WRITE_EN ? {4'b0, errcode} : 8'd0;
            5'h02: rdata = busy_latch ? 8'd1 : stat;
            5'h04: rdata = lba[7:0];
            5'h05: rdata = lba[15:8];
            5'h06: rdata = lba[23:16];
            5'h07: rdata = lba[31:24];
            5'h08: rdata = bufptr[7:0];
            5'h09: rdata = {7'b0, bufptr[8]};
            5'h0A: rdata = sbuf_rd;
            5'h0C: rdata = irqctrl;
            5'h0D: rdata = WRITE_EN ? {5'b0, WORD_PORT ? 1'b1 : 1'b0, wp, 1'b1} : 8'd0;                  // SD_ID: bit0 writes, bit1 write protected, bit2 the word port
            5'h16: rdata = rd_e;                                       // SD_DATAW low byte (no side effect)
            5'h17: rdata = rd_o;                                       // SD_DATAW high byte (BUF_PTR += 2)
            5'h0E: rdata = disk_size[7:0];
            5'h0F: rdata = disk_size[15:8];
            5'h10: rdata = disk_size[23:16];
            5'h11: rdata = disk_size[31:24];
            default: rdata = 8'd0;
        endcase
    end
endmodule
