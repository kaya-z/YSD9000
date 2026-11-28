// ============================================================
// YSD9000_poc  fpga/sim/sdram_model.v
// Version : 0.1.0
// Date    : 2026-11-28
// History :
//   0.1.0  2026-11-28  Initial release.
//   0.2.0  2026-11-28  Explicit PRECHARGE (open rows): tRAS 3 clocks (ACTIVATE to PRECHARGE), tWR 2 clocks (WRITE to PRECHARGE), tRP 2 clocks (PRECHARGE to ACTIVATE / refresh).
// ============================================================
// A behavioural model of the 32 bit SDR SDRAM of the Tang Nano 20K for the Verilator tests of sdram_if.v: 4 banks, the burst length 1 / CAS latency 2 of
// the mode register (anything else is reported), the data of a read comes CL clocks after the command.  It checks the protocol and prints SDRAM ERROR
// lines for: a command before the initialisation is over, READ / WRITE to a bank that is not active or within 2 clocks of the ACTIVATE, an ACTIVATE of
// an active bank or within 5 clocks of the last one, a refresh while a bank is active, an access within 5 clocks of a refresh, no refresh for 4000 clocks.
// (The memory is 2^20 words = 4 MB: bank, 10 row bits, 8 column bits.)
module sdram_model (
    input  wire        clk,
    input  wire        cs_n, ras_n, cas_n, we_n,
    input  wire [3:0]  dqm,
    input  wire [10:0] a,
    input  wire [1:0]  ba,
    input  wire [31:0] dq_i,
    output reg  [31:0] dq_o,
    output reg         dq_oe,
    output reg  [31:0] errors
);
    reg [31:0] mem [0:1048575];
    reg [10:0] row [0:3];
    reg        act [0:3];
    integer    t_act [0:3];
    integer    t_rw [0:3];
    integer    t_wr [0:3];
    integer    t_pre [0:3];
    integer    now, t_ref, t_lastref, t_mrs;
    reg [31:0] p0, p1;
    reg        v0, v1;
    reg        inited, mrs_done;
    reg [2:0]  cl;
    reg [2:0]  nref;
    wire [3:0] cmd = {cs_n, ras_n, cas_n, we_n};
    integer    i;
    initial begin errors = 0; now = 0; t_ref = -100; t_lastref = 0; t_mrs = -100; v0 = 0; v1 = 0; dq_oe = 0; dq_o = 0; mrs_done = 0; nref = 0; cl = 2;
        for (i = 0; i < 4; i = i + 1) begin act[i] = 0; t_act[i] = -100; t_rw[i] = -100; t_wr[i] = -100; t_pre[i] = -100; row[i] = 0; end end
    task err(input [255:0] msg); begin errors = errors + 1; $display("SDRAM ERROR at %0d: %0s", now, msg); end endtask
    always @(posedge clk) begin
        now <= now + 1;
        // the read pipeline: CL = 2: p0 at the command edge, p1 one edge later, the output one edge after that
        dq_oe <= v1; dq_o <= v1 ? p1 : 32'hxxxxxxxx;
        v1 <= v0; p1 <= p0; v0 <= 1'b0;
        if (mrs_done && now - t_lastref > 4000) begin err("no refresh for 4000 clocks"); t_lastref = now; end
        case (now < 4 ? 4'b0111 : cmd)                              // (the first clocks are the power-up of the controller)
            4'b0011: begin                                          // ACTIVATE
                if (!mrs_done) err("ACTIVATE before the mode register is set");
                if (act[ba]) err("ACTIVATE of an active bank");
                if (now - t_act[ba] < 5) err("ACTIVATE within 5 clocks of the last one (tRC)");
                if (now - t_ref < 5) err("ACTIVATE within 5 clocks of a refresh (tRFC)");
                if (now - t_rw[ba] < 4) err("ACTIVATE within 4 clocks of a READ / WRITE with auto precharge (tWR + tRP)");
                if (now - t_pre[ba] < 2) err("ACTIVATE within 2 clocks of a PRECHARGE (tRP)");
                act[ba] <= 1'b1; row[ba] <= a; t_act[ba] = now;
            end
            4'b0101, 4'b0100: begin                                 // READ / WRITE
                if (!act[ba]) err("READ / WRITE to a bank that is not active");
                if (now - t_act[ba] < 2) err("READ / WRITE within 2 clocks of the ACTIVATE (tRCD)");
                if (cmd == 4'b0101) begin
                    p0 <= mem[{ba, row[ba][9:0], a[7:0]}]; v0 <= 1'b1;
                end else begin
                    if (!dqm[0]) mem[{ba, row[ba][9:0], a[7:0]}][7:0]   <= dq_i[7:0];
                    if (!dqm[1]) mem[{ba, row[ba][9:0], a[7:0]}][15:8]  <= dq_i[15:8];
                    if (!dqm[2]) mem[{ba, row[ba][9:0], a[7:0]}][23:16] <= dq_i[23:16];
                    if (!dqm[3]) mem[{ba, row[ba][9:0], a[7:0]}][31:24] <= dq_i[31:24];
                end
                t_rw[ba] = now; if (cmd == 4'b0100) t_wr[ba] = now;
                if (a[10]) act[ba] <= 1'b0;                          // auto precharge
            end
            4'b0010: begin                                          // PRECHARGE
                for (i = 0; i < 4; i = i + 1) if (act[i] && (a[10] || i == ba)) begin
                    if (now - t_act[i] < 3) err("PRECHARGE within 3 clocks of the ACTIVATE (tRAS)");
                    if (now - t_wr[i] < 2) err("PRECHARGE within 2 clocks of a WRITE (tWR)");
                end
                if (a[10]) begin act[0] <= 0; act[1] <= 0; act[2] <= 0; act[3] <= 0; t_pre[0] = now; t_pre[1] = now; t_pre[2] = now; t_pre[3] = now; end
                else begin act[ba] <= 1'b0; t_pre[ba] = now; end
            end
            4'b0001: begin                                          // AUTO REFRESH
                if (act[0] | act[1] | act[2] | act[3]) err("AUTO REFRESH with an active bank");
                if (now - t_ref < 5) err("AUTO REFRESH within 5 clocks of the last one (tRFC)");
                if (now - t_pre[0] < 2 || now - t_pre[1] < 2 || now - t_pre[2] < 2 || now - t_pre[3] < 2) err("AUTO REFRESH within 2 clocks of a PRECHARGE (tRP)");
                t_ref = now; t_lastref = now;
                if (nref != 3'd7) nref <= nref + 3'd1;
            end
            4'b0000: begin                                          // MODE REGISTER SET
                if (nref < 2) err("MODE REGISTER SET before two refreshes");
                if (a[2:0] != 3'b000 || a[6:4] != 3'b010 || a[9]) err("mode register is not BL 1 / CL 2 / programmed burst");
                mrs_done <= 1'b1; t_lastref = now; t_mrs = now;
            end
            default: ;
        endcase
    end
endmodule
