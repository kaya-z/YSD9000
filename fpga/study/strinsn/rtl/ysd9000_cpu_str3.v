// ============================================================
// YSD9000_poc  fpga/rtl/ysd9000_cpu.v
// Version : 0.3.1
// Date    : 2026-10-24
// History :
//   0.1.0  2026-10-12  Initial release.
//   0.2.0  2026-10-21  Merged states (docs/PIPELINE.md, option B): the operands are read in S_DECODE / S_DECODE2 (no S_OPS) and a register / immediate ALU instruction goes straight to S_ALU;
//                      the instruction fetch is started in S_BOUND (no S_MEM0); S_MEM1 does the work of S_ST1 (S_OPRD, S_JMP1, S_RET1 and S_CALL2 stay: merging them costs LUTs and the timing of the PSRAM data path for a few % of the speed); PUSHM / POPM skip a register not in the list in one clock.
//                      The architectural behaviour is unchanged (the instruction trace is the same); an instruction takes 3 clocks less for the usual ALU case.
//   STUDY  2026-11-06  a copy for docs/STRINSN.md: OP5=27 is the string instruction (X=0 SCPY, 1 SCMP, 2 SLEN); not in the real CPU.
//   0.3.1  2026-10-24  TSTZ (UNARY B=11, docs/ISA.md 0.3.0): Z = a byte of rd is zero.
//   0.3.0  2026-10-22  Prefetch of one word (docs/PIPELINE.md, option A; parameter PREFETCH): after an ALU instruction with register / immediate operands, after one with a memory operand and after a store the
//                      bus is idle for the last clocks of the instruction, and the next sequential word is read into pf_w; S_BOUND takes it (or the word that arrives in that clock) instead of fetching.
//                      A prefetch that would fault, or that falls in the I/O page, is dropped (the real fetch faults); any bus access of the instruction flow waits for a prefetch under way and clears the word.
// ============================================================
// YSD9000_poc CPU core: 16-bit data, 4 KB x 16 MMU (KMAP/UMAP) -> 20-bit physical addresses.
// The specification is docs/ISA.md; the C simulator (src/sim/sim.c) is the golden model (the trace of every
// instruction is compared in fpga/sim).  A multi-cycle FSM: every instruction commits its register / flag / PC
// updates in its last state, so a fault leaves the architectural state unchanged and the instruction restarts.
//
// Bus (one master, a request is held until `bus_ack`):
//   bus_req / bus_we / bus_byte / bus_addr[19:0] / bus_wdata[15:0] -> bus_ack (1 clock) / bus_rdata[15:0] / bus_err
//   Word accesses are even-aligned; a byte access uses bus_addr[0] (a byte write repeats the byte in both lanes).
module ysd9000_cpu #(
    parameter PREFETCH = 1'b1,      // 1: one word of the next instruction is read in the clocks in which the bus is idle (docs/PIPELINE.md, option A; needs FETCH_MERGE)
    parameter FETCH_MERGE = 1'b1    // 1: the instruction fetch is started in S_BOUND (one clock less per instruction; the 4 MHz build); 0: through S_MEM0 (the 33.75 MHz build: shorter paths)
) (
    input  wire        clk,
    input  wire        rst_n,
    output reg         bus_req,
    output reg         bus_we,
    output reg         bus_byte,
    output reg  [19:0] bus_addr,
    output reg  [15:0] bus_wdata,
    input  wire        bus_ack,
    input  wire [15:0] bus_rdata,
    input  wire        bus_err,
    input  wire        irq0,
    input  wire        irq1,
    output reg         irq0_ack,
    input  wire [31:0] cyc,            // free-running clock counter (CYCLO / CYCHI)
    output reg         halted,
    output reg         dfault,         // halted by a double fault
    output wire [15:0] dbg_pc,
    output wire [15:0] dbg_psw,
    output wire        dbg_boundary    // 1 for one clock at every instruction boundary (trace)
);
    // ---- exception vectors -----------------------------------------------------------------------------------------
    localparam V_ILLEGAL = 6'd1, V_PRIV = 6'd2, V_ADDR = 6'd3, V_PFAULT = 6'd4, V_PROT = 6'd5, V_DIV0 = 6'd6,
               V_BUS = 6'd7, V_BRK = 6'd8, V_TRAP0 = 6'd16, V_IRQ0 = 6'd32, V_IRQ1 = 6'd33;
    // ---- opcodes ---------------------------------------------------------------------------------------------------
    localparam OP_SYS = 5'd0, OP_MOV = 5'd1, OP_ADD = 5'd2, OP_ADC = 5'd3, OP_SUB = 5'd4, OP_SBC = 5'd5, OP_AND = 5'd6,
               OP_OR = 5'd7, OP_XOR = 5'd8, OP_CMP = 5'd9, OP_TST = 5'd10, OP_SHL = 5'd11, OP_SHR = 5'd12, OP_SAR = 5'd13,
               OP_MULDIV = 5'd14, OP_UNARY = 5'd15, OP_LDB = 5'd16, OP_LDBS = 5'd17, OP_ST = 5'd18, OP_STB = 5'd19,
               OP_JMP = 5'd20, OP_CALL = 5'd21, OP_LEA = 5'd22, OP_XCHG = 5'd23, OP_SCC = 5'd24, OP_PUSHM = 5'd25,
               OP_POPM = 5'd26, OP_STR = 5'd27;
    localparam M_REG = 3'd0, M_IMM16 = 3'd1, M_IND = 3'd2, M_IDX = 3'd3, M_POSTINC = 3'd4, M_PREDEC = 3'd5, M_IMM4 = 3'd6,
               M_ABS = 3'd7;
    // ---- states ----------------------------------------------------------------------------------------------------
    localparam S_RST0 = 6'd0, S_RST1 = 6'd1, S_BOUND = 6'd2, S_DECODE = 6'd3, S_DECODE2 = 6'd4, S_EXEC = 6'd5, S_MEM0 = 6'd6,
               S_MEM1 = 6'd7, S_ALU = 6'd8, S_FIN = 6'd9, S_EXC0 = 6'd10, S_EXC1 = 6'd11, S_EXC2 = 6'd12, S_EXC3 = 6'd13,
               S_HALT = 6'd14, S_OPRD = 6'd15, S_MUL = 6'd16, S_MUL2 = 6'd17, S_DIV = 6'd18, S_DIVF = 6'd19, S_LDU1 = 6'd20,
               S_STU1 = 6'd21, S_RET1 = 6'd22, S_RETI1 = 6'd23, S_RETI2 = 6'd24, S_RETI3 = 6'd25, S_JMP1 = 6'd26,
               S_JMP2 = 6'd27, S_XCH1 = 6'd28, S_XCH2 = 6'd29, S_PM = 6'd30, S_PM2 = 6'd31, S_ST1 = 6'd32, S_FAULT = 6'd33, S_DIVW = 6'd34, S_CALL2 = 6'd35, S_OPS = 6'd36,
               S_SRD = 6'd37, S_SRD2 = 6'd38, S_SWR2 = 6'd39, S_SEND = 6'd40, S_CRD2 = 6'd41, S_CRD3 = 6'd42, S_LRD2 = 6'd43;   // STUDY: the string instructions

    // ---- architectural state ---------------------------------------------------------------------------------------
    reg [15:0] rf [0:14];
    reg [15:0] sp_k, sp_u, pc, vbr, faddr, fcause, cychi_lat;
    reg        f_c, f_v, f_z, f_n, f_ie, f_u;
    reg        mmu_en;
    reg [1:0]  irqmask;
    reg [10:0] kmap [0:15];
    reg [10:0] umap [0:15];
    wire [15:0] psw = {7'b0, f_u, 3'b0, f_ie, f_n, f_z, f_v, f_c};
    assign dbg_pc = pc;
    assign dbg_psw = psw;
    assign dbg_boundary = (state == S_BOUND) && (!waiting) && !(w_en | w2_en) && !pf_go;      // (registers only: the trace counts its rising edge)

    // ---- sequencing state ------------------------------------------------------------------------------------------
    reg [5:0]  state, ret_st;
    reg [15:0] insn_pc, pcn, iw, ext;
    reg        waiting, in_exc;
    reg [5:0]  exc_vec;
    reg [15:0] exc_pc;
    // memory micro-operation
    reg [15:0] m_la, m_wd, m_rd;
    reg        m_byte, m_we, m_fu;
    reg [1:0]  m_acc;                  // 0 read, 1 write, 2 fetch
    // operand / result staging
    reg [15:0] opa, opb, tmp, tgt, ea;
    reg        upd_en;
    reg [3:0]  upd_reg;
    reg [15:0] upd_val;
    // multiply / divide
    reg signed [33:0] prod;
    reg [15:0] d_num, d_den, d_quo, d_rem;
    reg [4:0]  d_cnt;
    reg        d_sneg_q, d_sneg_r;
    // PUSHM / POPM
    reg [15:0] pm_sp;
    reg [3:0]  pm_i;
    reg        pm_pass;
    // STUDY: string instructions (variant 2: two incrementers shared by every state, the length of SLEN counted in ea)
    reg        str_byte, str_lastz;
    wire       str_irq = f_ie && ((irqmask[0] && irq0) || (irqmask[1] && irq1));
    wire [1:0] str_inc = str_byte ? 2'd1 : 2'd2;
    wire       str_zl  = (m_rd[7:0] == 8'd0);
    wire       str_zw  = str_byte ? str_zl : (str_zl || (m_rd[15:8] == 8'd0));
    // SCMP: which byte decides
    wire       c_lo  = (tmp[7:0] != m_rd[7:0]) || (tmp[7:0] == 8'd0);
    wire       c_hi  = !str_byte && ((tmp[15:8] != m_rd[15:8]) || (tmp[15:8] == 8'd0));
    // the offset that the pointers move: a whole step to go on, 1 to the high byte, 0 to stay
    reg  [1:0] soff;
    always @* begin
        case (state)
            S_SEND: soff = str_lastz ? 2'd1 : 2'd0;
            S_SRD2: soff = (xm == 3'd2 && str_zw) ? ((!str_byte && !str_zl) ? 2'd1 : 2'd0) : str_inc;
            S_CRD3: soff = c_lo ? 2'd0 : c_hi ? 2'd1 : str_inc;
            default: soff = str_inc;
        endcase
    end
    wire [15:0] ea_n  = ea + {14'd0, soff};
    wire [15:0] tgt_n = tgt + {14'd0, soff};

    wire [4:0] op = iw[15:11];
    wire [3:0] ra = iw[10:7];
    wire [3:0] rb = iw[6:3];
    wire [2:0] xm = iw[2:0];

    // ---- register file access --------------------------------------------------------------------------------------
    wire [15:0] sp = f_u ? sp_u : sp_k;
    function [15:0] rrd(input [3:0] i);
        rrd = (i == 4'd15) ? sp : rf[i[3:0]];
    endfunction
    reg  [15:0] ra_v, rb_v;                  // operands, read in the decode state (keeps the register-file mux out of the execute paths)
    wire [15:0] va = ra_v;
    wire [15:0] vb = rb_v;

    // Writes go through ONE write port (a 2-entry queue: an instruction that writes two registers uses both slots; the
    // sequencer always waits for the queue to drain at an instruction boundary).  This keeps the register-file multiplexers small.
    reg        w_en, w2_en;
    reg [3:0]  w_idx, w2_idx;
    reg [15:0] w_val, w2_val;
    reg        wcnt;                        // blocking: how many wr_reg calls in this clock
    wire       wbusy = w_en | w2_en;
    task wr_reg(input [3:0] i, input [15:0] v);
        begin
            if (!wcnt) begin w_en <= 1'b1; w_idx <= i; w_val <= v; wcnt = 1'b1; end
            else begin w2_en <= 1'b1; w2_idx <= i; w2_val <= v; end
        end
    endtask

    // ---- condition codes -------------------------------------------------------------------------------------------
    function cond(input [3:0] cc);
        case (cc)
            4'd0:  cond = 1'b1;
            4'd1:  cond = f_z;
            4'd2:  cond = ~f_z;
            4'd3:  cond = f_c;
            4'd4:  cond = ~f_c;
            4'd5:  cond = f_n;
            4'd6:  cond = ~f_n;
            4'd7:  cond = f_v;
            4'd8:  cond = ~f_v;
            4'd9:  cond = f_c & ~f_z;
            4'd10: cond = ~f_c | f_z;
            4'd11: cond = (f_n == f_v);
            4'd12: cond = (f_n != f_v);
            4'd13: cond = ~f_z & (f_n == f_v);
            4'd14: cond = f_z | (f_n != f_v);
            default: cond = 1'b0;
        endcase
    endfunction

    // ---- instruction length ----------------------------------------------------------------------------------------
    function [0:0] two_words(input [15:0] w);
        reg [4:0] o; reg [2:0] x;
        begin
            o = w[15:11]; x = w[2:0];
            if (w[15:13] == 3'b111) two_words = 1'b0;
            else case (o)
                OP_MOV, OP_ADD, OP_ADC, OP_SUB, OP_SBC, OP_AND, OP_OR, OP_XOR, OP_CMP, OP_TST, OP_SHL, OP_SHR, OP_SAR,
                OP_LDB, OP_LDBS, OP_ST, OP_STB, OP_XCHG:
                    two_words = (x == M_IMM16 || x == M_IDX || x == M_ABS);
                OP_JMP, OP_CALL, OP_LEA:
                    two_words = (x == M_IMM16 || x == M_IDX || x == M_ABS || x == 3'd6);
                OP_PUSHM, OP_POPM: two_words = 1'b1;
                default: two_words = 1'b0;
            endcase
        end
    endfunction

    // ---- MMU -------------------------------------------------------------------------------------------------------
    // the prefetch of one word: pf_go (one clock after a state in which no more bus access is needed), pf_busy (the bus request is out), pf_v (the word is in pf_w)
    reg         pf_go, pf_busy, pf_v;
    reg  [15:0] pf_a, pf_w;
    wire        at_bound = FETCH_MERGE && (state == S_BOUND);                    // the instruction fetch is started in S_BOUND: the same translation, for the PC
    wire        fetching = at_bound | pf_go;
    wire [15:0] la_m = pf_go ? pf_a : at_bound ? pc : m_la;
    wire [10:0] pe   = ((m_fu & ~fetching) | f_u) ? umap[la_m[15:12]] : kmap[la_m[15:12]];
    wire [19:0] pa   = mmu_en ? {pe[7:0], la_m[11:0]} : {4'hF, la_m};
    wire        x_odd = m_la[0] & ~m_byte;
    wire        pf_ok  = !pf_a[0] && (!mmu_en || (pe[10] && pe[8])) && (pa[19:14] != 6'b111111);   // (a prefetch never reads the I/O page; a fault is left to the real fetch)
    wire        pf_hit = (pf_a == pc);
    wire        pf_hit_now = PREFETCH && pf_busy && bus_ack && !bus_err && pf_hit;        // the word arrives in the clock in which S_BOUND wants it
    wire        pf_wait = PREFETCH && (pf_go || (pf_busy && !pf_hit_now));
    wire [15:0] m_rdv = m_byte ? {8'h00, (m_la[0] ? bus_rdata[15:8] : bus_rdata[7:0])} : bus_rdata;

    // ---- raising exceptions ----------------------------------------------------------------------------------------
    task raise(input [5:0] v);                  // illegal / privilege / divide: the PC is the instruction's
        begin
            if (in_exc) begin halted <= 1'b1; dfault <= 1'b1; state <= S_HALT; end
            else begin exc_vec <= v; exc_pc <= insn_pc; state <= S_EXC0; end
        end
    endtask
    task raise_mem(input [5:0] v, input [15:0] la, input [1:0] acc);
        begin
            faddr <= la;
            fcause <= {13'b0, f_u, acc == 2'd2, acc == 2'd1};
            raise(v);
        end
    endtask
    task trap(input [5:0] v, input [15:0] p);   // TRAP / BRK / interrupt: the PC pushed is given
        begin
            exc_vec <= v; exc_pc <= p; state <= S_EXC0;
        end
    endtask
    task finish;                                // end of an instruction: optional auto-increment, then the next one
        begin
            if (upd_en) wr_reg(upd_reg, upd_val);
            upd_en <= 1'b0;
            pc <= pcn;
            state <= S_BOUND;
        end
    endtask
    // the operand registers are read in the decode state; an ALU instruction with a register / immediate operand goes straight to S_ALU
    wire [15:0] ow = (state == S_DECODE) ? m_rd : iw;               // the instruction word in the decode states (S_DECODE: just fetched, S_DECODE2: in iw)
    wire [15:0] rd_a = rrd(ow[10:7]);                                 // (the register-file read ports are shared by both)
    wire [15:0] rd_b = rrd(ow[6:3]);
    function fast_alu(input [15:0] w);
        reg [4:0] o; reg [2:0] x;
        begin
            o = w[15:11]; x = w[2:0];
            fast_alu = (o >= OP_MOV && o <= OP_SAR && (x == M_REG || x == M_IMM16 || x == M_IMM4))
                    || ((o == OP_LDB || o == OP_LDBS) && (x == M_REG || x == M_IMM16)) || (o == OP_UNARY);
        end
    endfunction
    task opload(input [15:0] w, input [15:0] extv);
        reg [4:0] o; reg [2:0] x;
        begin
            o = w[15:11]; x = w[2:0];
            ra_v <= rd_a; rb_v <= rd_b;
            if (fast_alu(w)) begin
                opa <= rd_a;
                if (o == OP_UNARY) opb <= 16'd0;
                else if (x == M_REG) opb <= rd_b;
                else if (x == M_IMM16) opb <= extv;
                else opb <= (o == OP_SHL || o == OP_SHR || o == OP_SAR) ? {12'b0, w[6:3]} : {{12{w[6]}}, w[6:3]};
                state <= S_ALU;
            end else state <= S_EXEC;
        end
    endtask
    task pm_adv;                                // PUSHM / POPM: on to the next register slot, or the end
        begin
            if (op == OP_PUSHM) begin
                if (pm_i == 4'd0) begin wr_reg(4'd15, pm_sp); pc <= pcn; state <= S_BOUND; end
                else begin pm_i <= pm_i - 4'd1; state <= S_PM; end
            end else begin
                if (pm_i == 4'd14) begin
                    if (pm_pass) begin wr_reg(4'd15, pm_sp + (ext[14] ? 16'd2 : 16'd0)); pc <= pcn; state <= S_BOUND; end
                    else begin pm_pass <= 1'b1; pm_sp <= sp; pm_i <= 4'd0; state <= S_PM; end
                end else begin pm_i <= pm_i + 4'd1; state <= S_PM; end
            end
        end
    endtask
    task call_commit;                           // CALL: the return address is stored, commit the effects
        begin
            if (xm == M_POSTINC) begin
                wr_reg(rb, vb + 16'd2); wr_reg(4'd15, (rb == 4'd15) ? vb : (sp - 16'd2));
            end else if (xm == M_PREDEC) begin
                wr_reg(rb, vb - 16'd2); wr_reg(4'd15, (rb == 4'd15) ? (vb - 16'd4) : (sp - 16'd2));
            end else wr_reg(4'd15, sp - 16'd2);
            pc <= tgt; state <= S_BOUND;
        end
    endtask
    task mem_op(input [15:0] la, input isbyte, input we, input [15:0] wd, input [1:0] acc, input fu, input [5:0] ret);
        begin
            m_la <= la; m_byte <= isbyte; m_we <= we; m_wd <= wd; m_acc <= acc; m_fu <= fu; ret_st <= ret;
            state <= S_MEM0;
        end
    endtask

    // ---- ALU (operands are registered in opa / opb) ----------------------------------------------------------------
    reg  [15:0] a_in, b_in, res;
    reg         ci, upd_c, upd_v, upd_nz, upd_zb, wb, fc_new, use_add, illegal_op;
    reg  [16:0] sum;
    reg  [16:0] shv;
    reg  [4:0]  cnt;
    always @* begin
        a_in = opa; b_in = opb; ci = 1'b0; use_add = 1'b0;
        upd_c = 1'b0; upd_v = 1'b0; upd_nz = 1'b1; upd_zb = 1'b0; wb = 1'b1; fc_new = 1'b0; illegal_op = 1'b0;
        res = 16'h0000; shv = 17'd0; cnt = opb[4:0];
        case (op)
            OP_MOV: begin res = opb; upd_nz = 1'b0; end
            OP_LDB: begin res = {8'h00, opb[7:0]}; upd_nz = 1'b0; end
            OP_LDBS: begin res = {{8{opb[7]}}, opb[7:0]}; upd_nz = 1'b0; end
            OP_ADD, OP_ADC, OP_SUB, OP_SBC, OP_CMP, OP_STR: begin
                if (op == OP_SUB || op == OP_SBC || op == OP_CMP || op == OP_STR) b_in = ~opb;
                ci = (op == OP_ADC || op == OP_SBC) ? f_c : (op == OP_SUB || op == OP_CMP || op == OP_STR);
                use_add = 1'b1; upd_c = 1'b1; upd_v = 1'b1;
                wb = (op != OP_CMP && op != OP_STR);
            end
            OP_AND: begin res = opa & opb; upd_v = 1'b1; fc_new = 1'b0; end
            OP_OR:  begin res = opa | opb; upd_v = 1'b1; end
            OP_XOR: begin res = opa ^ opb; upd_v = 1'b1; end
            OP_TST: begin res = opa & opb; upd_v = 1'b1; wb = 1'b0; end
            OP_SHL, OP_SHR, OP_SAR: begin
                if (cnt == 5'd0) res = opa;
                else begin
                    upd_c = 1'b1;
                    if (op == OP_SHL) begin
                        shv = {1'b0, opa} << cnt;
                        res = shv[15:0]; fc_new = shv[16];
                    end else if (op == OP_SHR) begin
                        shv = {opa, 1'b0} >> cnt;
                        res = shv[16:1]; fc_new = shv[0];
                    end else begin
                        shv = $signed({opa, 1'b0}) >>> cnt;
                        res = shv[16:1]; fc_new = shv[0];
                    end
                end
            end
            OP_UNARY: begin
                case (rb)
                    4'd0: res = ~opa;
                    4'd1: begin a_in = 16'h0000; b_in = ~opa; ci = 1'b1; use_add = 1'b1; upd_c = 1'b1; upd_v = 1'b1; end
                    4'd2: res = {{8{opa[7]}}, opa[7:0]};
                    4'd3: res = {8'h00, opa[7:0]};
                    4'd4: res = {opa[7:0], opa[15:8]};
                    4'd5: begin res = {opa[14:0], opa[15]}; upd_c = 1'b1; fc_new = opa[15]; end
                    4'd6: begin res = {opa[0], opa[15:1]}; upd_c = 1'b1; fc_new = opa[0]; end
                    4'd7: begin res = {opa[14:0], f_c}; upd_c = 1'b1; fc_new = opa[15]; end
                    4'd8: begin res = {f_c, opa[15:1]}; upd_c = 1'b1; fc_new = opa[0]; end
                    4'd9: begin a_in = opa; b_in = 16'h0001; ci = 1'b0; use_add = 1'b1; upd_c = 1'b1; upd_v = 1'b1; end
                    4'd10: begin a_in = opa; b_in = 16'hFFFE; ci = 1'b1; use_add = 1'b1; upd_c = 1'b1; upd_v = 1'b1; end
                    4'd11: begin res = opa; wb = 1'b0; upd_nz = 1'b0; upd_zb = 1'b1; end      // TSTZ: Z = a byte of rd is zero
                    default: illegal_op = 1'b1;
                endcase
            end
            default: ;
        endcase
        sum = {1'b0, a_in} + {1'b0, b_in} + {16'b0, ci};
        if (use_add) begin res = sum[15:0]; fc_new = sum[16]; end
    end
    wire fl_v_new = use_add ? (((~(a_in ^ b_in)) & (a_in ^ sum[15:0])) >> 15) & 1'b1 : 1'b0;

    // multiplier (one DSP) and the divider's sign handling
    wire        md_signed = (xm == 3'd1) || (xm == 3'd3) || (xm == 3'd5);   // MULH, DIV, MOD
    wire signed [16:0] ma = (xm == 3'd1) ? {opa[15], opa} : {1'b0, opa};
    wire signed [16:0] mb = (xm == 3'd1) ? {opb[15], opb} : {1'b0, opb};
    wire [15:0] abs_a = (md_signed && opa[15]) ? (~opa + 16'd1) : opa;
    wire [15:0] abs_b = (md_signed && opb[15]) ? (~opb + 16'd1) : opb;
    wire [16:0] d_trial = {d_rem, d_num[15]};
    wire        d_ge = (d_trial >= {1'b0, d_den});

    // CALL / JMP target mode helpers
    wire [15:0] sz2 = 16'd2;
    wire        is_byte_op = (op == OP_LDB) || (op == OP_LDBS) || (op == OP_STB);
    wire [15:0] szv = is_byte_op ? 16'd1 : 16'd2;

    // ---- the FSM ---------------------------------------------------------------------------------------------------
    integer k;
    always @(posedge clk) begin
        irq0_ack <= 1'b0;
        wcnt = 1'b0;
        // register write port: slot 1 is written now, slot 2 moves up (the sequencer may refill slot 1 below)
        if (w_en) begin
            if (w_idx == 4'd15) begin if (f_u) sp_u <= w_val; else sp_k <= w_val; end
            else rf[w_idx] <= w_val;
        end
        w_en <= w2_en; w_idx <= w2_idx; w_val <= w2_val; w2_en <= 1'b0;
        if (!rst_n) begin
            state <= S_RST0; bus_req <= 1'b0; bus_we <= 1'b0; bus_byte <= 1'b0; bus_addr <= 20'd0; bus_wdata <= 16'd0;
            halted <= 1'b0; dfault <= 1'b0; waiting <= 1'b0; in_exc <= 1'b0;
            f_c <= 1'b0; f_v <= 1'b0; f_z <= 1'b0; f_n <= 1'b0; f_ie <= 1'b0; f_u <= 1'b0;
            vbr <= 16'd0; mmu_en <= 1'b0; irqmask <= 2'd3; pc <= 16'd0; insn_pc <= 16'd0;
            faddr <= 16'd0; fcause <= 16'd0; cychi_lat <= 16'd0; sp_k <= 16'd0; sp_u <= 16'd0;
            pf_go <= 1'b0; pf_busy <= 1'b0; pf_v <= 1'b0; pf_a <= 16'd0; pf_w <= 16'd0;
            upd_en <= 1'b0; ret_st <= S_BOUND; m_rd <= 16'd0; w_en <= 1'b0; w2_en <= 1'b0;
            for (k = 0; k < 16; k = k + 1) begin kmap[k] <= 11'd0; umap[k] <= 11'd0; end
        end else begin
            if (PREFETCH) begin
                if (pf_go) begin                                       // the request (the translation is that of pf_a)
                    pf_go <= 1'b0;
                    if (pf_ok) begin
                        bus_req <= 1'b1; bus_we <= 1'b0; bus_byte <= 1'b0; bus_addr <= pa; bus_wdata <= 16'd0; pf_busy <= 1'b1;
                    end
                end
                if (pf_busy && bus_ack) begin
                    bus_req <= 1'b0; pf_busy <= 1'b0;
                    if (!bus_err) begin pf_w <= bus_rdata; pf_v <= 1'b1; end
                end
            end
            case (state)
            // ---- reset: the PC comes from the vector at logical 0 (MMU off: physical F0000)
            S_RST0: mem_op(16'h0000, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_RST1);
            S_RST1: begin pc <= m_rd; state <= S_BOUND; end
            S_HALT: ;
            // ---- generic memory access: translate, then the bus
            S_MEM0: if (PREFETCH && (pf_go || pf_busy)) state <= S_MEM0;     // the prefetch holds the bus
            else begin
                pf_v <= 1'b0;
                if (x_odd) raise_mem(V_ADDR, m_la, m_acc);
                else if (mmu_en && !pe[10]) raise_mem(V_PFAULT, m_la, m_acc);
                else if (mmu_en && m_acc == 2'd1 && !pe[9]) raise_mem(V_PROT, m_la, m_acc);
                else if (mmu_en && m_acc == 2'd2 && !pe[8]) raise_mem(V_PROT, m_la, m_acc);
                else begin
                    bus_req <= 1'b1; bus_we <= m_we; bus_byte <= m_byte; bus_addr <= pa;
                    bus_wdata <= m_byte ? {m_wd[7:0], m_wd[7:0]} : m_wd;
                    state <= S_MEM1;
                end
            end
            S_MEM1: if (bus_ack) begin
                bus_req <= 1'b0;
                if (bus_err) raise_mem(V_BUS, m_la, m_acc);
                else begin
                    m_rd <= m_rdv;
                    case (ret_st)                                      // the work of the next state is done in this clock
                    S_ST1:  begin finish(); if (PREFETCH) begin pf_a <= pcn; pf_go <= 1'b1; end end
                    default: state <= ret_st;
                    endcase
                end
            end
            // ---- instruction boundary: interrupts, WAIT
            S_BOUND: begin
                insn_pc <= pc;
                if (wbusy) state <= S_BOUND;                           // let the register writes land
                else if (halted) state <= S_HALT;
                else if (waiting && !((irqmask[0] && irq0) || (irqmask[1] && irq1))) state <= S_BOUND;
                else if (pf_wait) state <= S_BOUND;                    // the prefetch is under way
                else begin
                    waiting <= 1'b0;
                    pf_v <= 1'b0;                                      // (the buffer is used once)
                    if (f_ie && irqmask[0] && irq0) begin irq0_ack <= 1'b1; trap(V_IRQ0, pc); end
                    else if (f_ie && irqmask[1] && irq1) trap(V_IRQ1, pc);
                    else if (pf_hit_now) begin m_rd <= bus_rdata; state <= S_DECODE; end
                    else if (PREFETCH && pf_v && pf_hit) begin m_rd <= pf_w; state <= S_DECODE; end
                    else if (!FETCH_MERGE) mem_op(pc, 1'b0, 1'b0, 16'd0, 2'd2, 1'b0, S_DECODE);
                    else begin                                         // the instruction fetch (what S_MEM0 does, for the PC)
                        m_la <= pc; m_byte <= 1'b0; m_we <= 1'b0; m_wd <= 16'd0; m_acc <= 2'd2; m_fu <= 1'b0; ret_st <= S_DECODE;
                        if (pc[0]) raise_mem(V_ADDR, pc, 2'd2);
                        else if (mmu_en && !pe[10]) raise_mem(V_PFAULT, pc, 2'd2);
                        else if (mmu_en && !pe[8]) raise_mem(V_PROT, pc, 2'd2);
                        else begin
                            bus_req <= 1'b1; bus_we <= 1'b0; bus_byte <= 1'b0; bus_addr <= pa; bus_wdata <= 16'd0;
                            state <= S_MEM1;
                        end
                    end
                end
            end
            S_DECODE: begin
                iw <= m_rd; pcn <= pc + 16'd2; upd_en <= 1'b0;
                if (m_rd[15:13] == 3'b111) begin                       // short branch
                    if (cond(m_rd[12:9])) begin
                        pc <= pc + 16'd2 + {{6{m_rd[8]}}, m_rd[8:0], 1'b0};
                    end else begin
                        pc <= pc + 16'd2;
                    end
                    state <= S_BOUND;
                end else if (two_words(m_rd)) mem_op(pc + 16'd2, 1'b0, 1'b0, 16'd0, 2'd2, 1'b0, S_DECODE2);
                else begin
                    ext <= 16'd0; opload(m_rd, 16'd0);
                    if (PREFETCH && fast_alu(m_rd)) begin pf_a <= pc + 16'd2; pf_go <= 1'b1; end
                end
            end
            S_DECODE2: begin
                ext <= m_rd; pcn <= pc + 16'd4; opload(iw, m_rd);
                if (PREFETCH && fast_alu(iw)) begin pf_a <= pc + 16'd4; pf_go <= 1'b1; end
            end

            // ---- execute: operand fetch and dispatch
            S_EXEC: begin
                case (op)
                OP_SYS: case (xm)
                    3'd0: begin                                                // control
                        case (ra)
                        4'd0: begin pc <= pcn; state <= S_BOUND; end
                        4'd1: if (f_u) raise(V_PRIV); else begin halted <= 1'b1; pc <= pcn; state <= S_HALT; end
                        4'd2: mem_op(sp, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_RET1);
                        4'd3: if (f_u) raise(V_PRIV); else mem_op(sp, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_RETI1);
                        4'd4: if (f_u) raise(V_PRIV); else begin f_ie <= 1'b1; pc <= pcn; state <= S_BOUND; end
                        4'd5: if (f_u) raise(V_PRIV); else begin f_ie <= 1'b0; pc <= pcn; state <= S_BOUND; end
                        4'd6: trap(V_BRK, pcn);
                        4'd7: begin waiting <= 1'b1; pc <= pcn; state <= S_BOUND; end
                        4'd8: begin f_c <= 1'b0; pc <= pcn; state <= S_BOUND; end
                        4'd9: begin f_c <= 1'b1; pc <= pcn; state <= S_BOUND; end
                        4'd10: begin f_v <= 1'b0; pc <= pcn; state <= S_BOUND; end
                        default: raise(V_ILLEGAL);
                        endcase
                    end
                    3'd1: trap(V_TRAP0 + {2'b0, ra}, pcn);
                    3'd2: begin                                                // MFSR
                        if (rb != 4'd5 && rb != 4'd6 && rb != 4'd7 && f_u) raise(V_PRIV);
                        else begin
                            case (rb)
                            4'd0: wr_reg(ra, psw);
                            4'd1: wr_reg(ra, sp_u);
                            4'd2: wr_reg(ra, sp_k);
                            4'd3: wr_reg(ra, vbr);
                            4'd4: wr_reg(ra, {15'b0, mmu_en});
                            4'd5: begin wr_reg(ra, cyc[15:0]); cychi_lat <= cyc[31:16]; end
                            4'd6: wr_reg(ra, cychi_lat);
                            4'd7: wr_reg(ra, 16'h9001);
                            4'd8: wr_reg(ra, faddr);
                            4'd9: wr_reg(ra, fcause);
                            4'd10: wr_reg(ra, {14'b0, irqmask});
                            4'd11: wr_reg(ra, {14'b0, irq1, irq0});
                            default: wr_reg(ra, 16'd0);
                            endcase
                            pc <= pcn; state <= S_BOUND;
                        end
                    end
                    3'd3: begin                                                // MTSR
                        if (f_u) raise(V_PRIV);
                        else begin
                            case (rb)
                            4'd0: begin f_c <= va[0]; f_v <= va[1]; f_z <= va[2]; f_n <= va[3]; f_ie <= va[4]; end
                            4'd1: sp_u <= va;
                            4'd2: sp_k <= va;
                            4'd3: vbr <= {va[15:1], 1'b0};
                            4'd4: mmu_en <= va[0];
                            4'd10: irqmask <= va[1:0];
                            default: ;
                            endcase
                            pc <= pcn; state <= S_BOUND;
                        end
                    end
                    3'd4: begin                                                // MAPW
                        if (f_u) raise(V_PRIV);
                        else begin
                            if (va[4]) kmap[va[3:0]] <= {vb[15:13], vb[7:0]};
                            else umap[va[3:0]] <= {vb[15:13], vb[7:0]};
                            pc <= pcn; state <= S_BOUND;
                        end
                    end
                    3'd5: begin                                                // MAPR
                        if (f_u) raise(V_PRIV);
                        else begin
                            wr_reg(ra, vb[4] ? {kmap[vb[3:0]][10:8], 5'b0, kmap[vb[3:0]][7:0]}
                                             : {umap[vb[3:0]][10:8], 5'b0, umap[vb[3:0]][7:0]});
                            pc <= pcn; state <= S_BOUND;
                        end
                    end
                    3'd6: if (f_u) raise(V_PRIV); else mem_op(vb, 1'b0, 1'b0, 16'd0, 2'd0, 1'b1, S_LDU1);
                    3'd7: if (f_u) raise(V_PRIV); else mem_op(vb, 1'b0, 1'b1, va, 2'd1, 1'b1, S_STU1);
                endcase

                OP_MOV, OP_ADD, OP_ADC, OP_SUB, OP_SBC, OP_AND, OP_OR, OP_XOR, OP_CMP, OP_TST,
                OP_SHL, OP_SHR, OP_SAR, OP_LDB, OP_LDBS: begin
                    opa <= va;
                    if ((op == OP_LDB || op == OP_LDBS) && xm == M_IMM4) raise(V_ILLEGAL);
                    else case (xm)
                        M_REG:  begin opb <= vb; state <= S_ALU; end
                        M_IMM16: begin opb <= ext; state <= S_ALU; end
                        M_IMM4: begin
                            opb <= (op == OP_SHL || op == OP_SHR || op == OP_SAR) ? {12'b0, rb} : {{12{rb[3]}}, rb};
                            state <= S_ALU;
                        end
                        M_IND:     mem_op(vb, is_byte_op, 1'b0, 16'd0, 2'd0, 1'b0, S_OPRD);
                        M_IDX:     mem_op(vb + ext, is_byte_op, 1'b0, 16'd0, 2'd0, 1'b0, S_OPRD);
                        M_POSTINC: begin upd_en <= 1'b1; upd_reg <= rb; upd_val <= vb + szv;
                                         mem_op(vb, is_byte_op, 1'b0, 16'd0, 2'd0, 1'b0, S_OPRD); end
                        M_PREDEC:  begin upd_en <= 1'b1; upd_reg <= rb; upd_val <= vb - szv;
                                         mem_op(vb - szv, is_byte_op, 1'b0, 16'd0, 2'd0, 1'b0, S_OPRD); end
                        M_ABS:     mem_op(ext, is_byte_op, 1'b0, 16'd0, 2'd0, 1'b0, S_OPRD);
                    endcase
                end

                OP_MULDIV: begin
                    opa <= va; opb <= vb;
                    if (xm > 3'd6) raise(V_ILLEGAL);
                    else if (xm >= 3'd3 && vb == 16'd0) raise(V_DIV0);
                    else state <= (xm <= 3'd2) ? S_MUL : S_DIV;
                end
                OP_UNARY: begin opa <= va; opb <= 16'd0; state <= S_ALU; end

                OP_ST, OP_STB: begin
                    if (xm == M_REG || xm == M_IMM16 || xm == M_IMM4) raise(V_ILLEGAL);
                    else case (xm)
                        M_IND:     mem_op(vb, op == OP_STB, 1'b1, va, 2'd1, 1'b0, S_ST1);
                        M_IDX:     mem_op(vb + ext, op == OP_STB, 1'b1, va, 2'd1, 1'b0, S_ST1);
                        M_POSTINC: begin upd_en <= 1'b1; upd_reg <= rb; upd_val <= vb + szv;
                                         mem_op(vb, op == OP_STB, 1'b1, va, 2'd1, 1'b0, S_ST1); end
                        M_PREDEC:  begin upd_en <= 1'b1; upd_reg <= rb; upd_val <= vb - szv;
                                         mem_op(vb - szv, op == OP_STB, 1'b1, va, 2'd1, 1'b0, S_ST1); end
                        default:   mem_op(ext, op == OP_STB, 1'b1, va, 2'd1, 1'b0, S_ST1);          // M_ABS
                    endcase
                end

                OP_JMP, OP_CALL: begin
                    if (!cond(ra)) begin
                        pc <= pcn; state <= S_BOUND;
                        if (PREFETCH) begin pf_a <= pcn; pf_go <= 1'b1; end
                    end else case (xm)
                        M_REG:   begin tgt <= vb; state <= S_JMP2; end
                        M_IMM16: begin tgt <= ext; state <= S_JMP2; end
                        M_IND:   mem_op(vb, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_JMP1);
                        M_IDX:   mem_op(vb + ext, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_JMP1);
                        M_POSTINC: mem_op(vb, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_JMP1);
                        M_PREDEC:  mem_op(vb - 16'd2, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_JMP1);
                        M_IMM4:  begin tgt <= pcn + ext; state <= S_JMP2; end                      // PC-relative (X=6)
                        default: mem_op(ext, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_JMP1);               // M_ABS
                    endcase
                end

                OP_LEA: begin
                    case (xm)
                        M_IND:   begin wr_reg(ra, vb); pc <= pcn; state <= S_BOUND; end
                        M_IDX:   begin wr_reg(ra, vb + ext); pc <= pcn; state <= S_BOUND; end
                        M_IMM4:  begin wr_reg(ra, pcn + ext); pc <= pcn; state <= S_BOUND; end
                        M_ABS, M_IMM16: begin wr_reg(ra, ext); pc <= pcn; state <= S_BOUND; end
                        default: raise(V_ILLEGAL);
                    endcase
                end

                OP_XCHG: begin
                    if (xm == M_REG) begin
                        if (ra != rb) begin wr_reg(ra, vb); wr_reg(rb, va); end
                        pc <= pcn; state <= S_BOUND;
                    end else if (xm == M_IMM16 || xm == M_IMM4) raise(V_ILLEGAL);
                    else case (xm)
                        M_IND:     begin ea <= vb; mem_op(vb, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_XCH1); end
                        M_IDX:     begin ea <= vb + ext; mem_op(vb + ext, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_XCH1); end
                        M_POSTINC: begin ea <= vb; upd_en <= 1'b1; upd_reg <= rb; upd_val <= vb + 16'd2;
                                         mem_op(vb, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_XCH1); end
                        M_PREDEC:  begin ea <= vb - 16'd2; upd_en <= 1'b1; upd_reg <= rb; upd_val <= vb - 16'd2;
                                         mem_op(vb - 16'd2, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_XCH1); end
                        default:   begin ea <= ext; mem_op(ext, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_XCH1); end
                    endcase
                end

                OP_SCC: begin wr_reg(ra, {15'b0, cond(rb)}); pc <= pcn; state <= S_BOUND; end

                OP_STR: begin                                              // STUDY: ea = destination pointer, tgt = source pointer, tmp = a word of the first string
                    if (xm > 3'd2 || xm == 3'd1) raise(V_ILLEGAL);                 // (variant 3: no SCMP)
                    else begin
                        ea <= (xm == 3'd2) ? 16'd0 : va; tgt <= vb; str_byte <= (xm == 3'd2) ? vb[0] : (va[0] | vb[0]);
                        state <= S_SRD;                                          // (SCPY and SLEN read [tgt] first; SCMP reads [ea] first, see S_SRD)
                    end
                end
                OP_PUSHM: begin pm_sp <= sp; pm_i <= 4'd14; pm_pass <= 1'b1; state <= S_PM; end
                OP_POPM:  begin pm_sp <= sp; pm_i <= 4'd0; pm_pass <= 1'b0; state <= S_PM; end
                default: raise(V_ILLEGAL);
                endcase
            end

            // ---- operand read done (ALU group): m_rd is the value
            S_OPRD: begin
                opb <= m_rd; state <= S_ALU;
                if (PREFETCH) begin pf_a <= pcn; pf_go <= 1'b1; end
            end
            // ---- ALU: result and flags, then commit
            S_ALU: begin
                if (op == OP_UNARY && illegal_op) raise(V_ILLEGAL);
                else begin
                    if (upd_en) wr_reg(upd_reg, upd_val);
                    upd_en <= 1'b0;
                    if (wb) wr_reg(ra, res);
                    if (upd_c) f_c <= fc_new;
                    if (upd_v) f_v <= fl_v_new;
                    if (upd_nz) begin f_n <= res[15]; f_z <= (res == 16'd0); end
                    if (upd_zb) f_z <= (opa[7:0] == 8'd0) || (opa[15:8] == 8'd0);
                    pc <= pcn; state <= S_BOUND;
                end
            end
            S_ST1: finish();
            S_FIN: finish();
            S_CALL2: call_commit();

            // ---- multiply (the DSP block), divide (restoring, 16 steps)
            S_MUL: begin prod <= ma * mb; state <= S_MUL2; end
            S_MUL2: begin
                tmp <= (xm == 3'd0) ? prod[15:0] : prod[31:16];
                wr_reg(ra, (xm == 3'd0) ? prod[15:0] : prod[31:16]);
                f_n <= (xm == 3'd0) ? prod[15] : prod[31];
                f_z <= ((xm == 3'd0) ? prod[15:0] : prod[31:16]) == 16'd0;
                pc <= pcn; state <= S_BOUND;
            end
            S_DIV: begin
                d_num <= abs_a; d_den <= abs_b; d_rem <= 16'd0; d_quo <= 16'd0; d_cnt <= 5'd0;
                d_sneg_q <= md_signed && (opa[15] ^ opb[15]); d_sneg_r <= md_signed && opa[15];
                state <= S_DIVF;
            end
            S_DIVF: begin
                if (d_cnt == 5'd16) begin
                    tmp <= (xm == 3'd3 || xm == 3'd4) ? (d_sneg_q ? (~d_quo + 16'd1) : d_quo)
                                                       : (d_sneg_r ? (~d_rem + 16'd1) : d_rem);
                    state <= S_DIVW;
                end else begin
                    if (d_ge) begin d_rem <= d_trial[15:0] - d_den; d_quo <= {d_quo[14:0], 1'b1}; end
                    else begin d_rem <= d_trial[15:0]; d_quo <= {d_quo[14:0], 1'b0}; end
                    d_num <= {d_num[14:0], 1'b0};
                    d_cnt <= d_cnt + 5'd1;
                end
            end

            S_DIVW: begin
                wr_reg(ra, tmp); f_n <= tmp[15]; f_z <= (tmp == 16'd0);
                pc <= pcn; state <= S_BOUND;
            end
            // ---- small second halves
            S_LDU1: begin wr_reg(ra, m_rd); pc <= pcn; state <= S_BOUND; end
            S_STU1: begin pc <= pcn; state <= S_BOUND; end
            S_RET1: begin
                wr_reg(4'd15, sp + 16'd2); pc <= m_rd; state <= S_BOUND;
            end
            S_RETI1: begin tgt <= m_rd; mem_op(sp + 16'd2, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_RETI2); end
            S_RETI2: begin
                sp_k <= sp + 16'd4;
                pc <= tgt;
                f_c <= m_rd[0]; f_v <= m_rd[1]; f_z <= m_rd[2]; f_n <= m_rd[3]; f_ie <= m_rd[4];
                f_u <= m_rd[8];
                state <= S_BOUND;
            end
            S_JMP1: begin
                if (op == OP_JMP || op == OP_CALL) begin
                    if (xm == M_IND || xm == M_IDX || xm == M_POSTINC || xm == M_PREDEC || xm == M_ABS) tgt <= m_rd;
                end
                state <= S_JMP2;
            end
            S_JMP2: begin
                if (tgt[0]) raise_mem(V_ADDR, tgt, 2'd2);
                else if (op == OP_CALL) mem_op(sp - 16'd2, 1'b0, 1'b1, pcn, 2'd1, 1'b0, S_CALL2);
                else begin
                    if (xm == M_POSTINC) wr_reg(rb, vb + 16'd2);
                    else if (xm == M_PREDEC) wr_reg(rb, vb - 16'd2);
                    pc <= tgt; state <= S_BOUND;
                end
            end
            S_XCH1: begin
                tmp <= m_rd;
                mem_op(ea, 1'b0, 1'b1, va, 2'd1, 1'b0, S_XCH2);
            end
            S_XCH2: begin
                if (upd_en) wr_reg(upd_reg, upd_val);
                upd_en <= 1'b0;
                wr_reg(ra, tmp);
                pc <= pcn; state <= S_BOUND;
            end
            // ---- PUSHM (from R14 down) / POPM (from R0 up; the reads are done twice: first only to find faults)
            S_PM: begin
                if (op == OP_PUSHM) begin
                    if (ext[pm_i]) begin
                        pm_sp <= pm_sp - 16'd2;
                        mem_op(pm_sp - 16'd2, 1'b0, 1'b1, rf[pm_i], 2'd1, 1'b0, S_PM2);
                    end else pm_adv();
                end else begin
                    if (ext[pm_i]) mem_op(pm_sp, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_PM2);
                    else pm_adv();
                end
            end
            S_PM2: begin
                if (op == OP_POPM) begin                                   // (only reached for a register in the list)
                    pm_sp <= pm_sp + 16'd2;
                    if (pm_pass) wr_reg(pm_i, m_rd);
                end
                pm_adv();
            end

            // ---- STUDY: string instructions.  A word is committed (both pointers written back) after it has been read and written, so that a fault or an interrupt
            //      leaves the registers at the start of that word and the instruction (PC = its own) goes on from there.
            S_SRD: begin                                                   // SCPY / SLEN: read [src]; SCMP: read [dst]
                mem_op((xm == 3'd1) ? ea : tgt, str_byte, 1'b0, 16'd0, 2'd0, 1'b0, (xm == 3'd1) ? S_CRD2 : S_SRD2);
            end
            S_SRD2: begin                                                  // m_rd = a word (byte) of the source
                str_lastz <= !str_zl;                                      // (the terminator is the high byte when the low byte is not zero)
                if (xm == 3'd2) begin                                      // SLEN: ea counts the bytes
                    if (str_zw) begin wr_reg(ra, ea_n); pc <= pcn; state <= S_BOUND; end
                    else begin
                        ea <= ea_n; tgt <= tgt_n;
                        if (str_irq) begin if (irqmask[0] && irq0) irq0_ack <= 1'b1; trap((irqmask[0] && irq0) ? V_IRQ0 : V_IRQ1, insn_pc); end
                        else state <= S_SRD;
                    end
                end else mem_op(ea, str_byte || (str_zw && str_zl), 1'b1, m_rd, 2'd1, 1'b0, str_zw ? S_SEND : S_SWR2);   // (a byte write for the last byte when it is the low one)
            end
            S_SWR2: begin                                                  // a word was copied: commit
                ea <= ea_n; tgt <= tgt_n;
                wr_reg(ra, ea_n); wr_reg(rb, tgt_n);
                if (str_irq) begin if (irqmask[0] && irq0) irq0_ack <= 1'b1; trap((irqmask[0] && irq0) ? V_IRQ0 : V_IRQ1, insn_pc); end
                else state <= S_SRD;
            end
            S_SEND: begin                                                  // the terminator was written: both registers point at it
                wr_reg(ra, ea_n); wr_reg(rb, tgt_n);
                pc <= pcn; state <= S_BOUND;
            end
            S_CRD2: begin tmp <= m_rd; mem_op(tgt, str_byte, 1'b0, 16'd0, 2'd0, 1'b0, S_CRD3); end      // SCMP: tmp = [dst] word, then read [src]
            S_CRD3: begin                                                  // m_rd = [src] word, tmp = [dst] word
                if (c_lo || c_hi) begin
                    wr_reg(ra, ea_n); wr_reg(rb, tgt_n);
                    opa <= {8'd0, c_lo ? tmp[7:0] : tmp[15:8]}; opb <= {8'd0, c_lo ? m_rd[7:0] : m_rd[15:8]}; state <= S_ALU;
                end else begin                                                                    // equal, no terminator: commit the word
                    ea <= ea_n; tgt <= tgt_n;
                    wr_reg(ra, ea_n); wr_reg(rb, tgt_n);
                    if (str_irq) begin if (irqmask[0] && irq0) irq0_ack <= 1'b1; trap((irqmask[0] && irq0) ? V_IRQ0 : V_IRQ1, insn_pc); end
                    else state <= S_SRD;
                end
            end
            // ---- exception entry
            S_EXC0: begin
                in_exc <= 1'b1;
                f_u <= 1'b0;                                           // kernel mode (the kernel SP bank)
                mem_op(sp_k - 16'd2, 1'b0, 1'b1, psw, 2'd1, 1'b0, S_EXC1);
            end
            S_EXC1: mem_op(sp_k - 16'd4, 1'b0, 1'b1, exc_pc, 2'd1, 1'b0, S_EXC2);
            S_EXC2: begin
                sp_k <= sp_k - 16'd4;
                f_ie <= 1'b0;
                mem_op(vbr + {9'b0, exc_vec, 1'b0}, 1'b0, 1'b0, 16'd0, 2'd0, 1'b0, S_EXC3);
            end
            S_EXC3: begin pc <= m_rd; in_exc <= 1'b0; waiting <= 1'b0; state <= S_BOUND; end
            default: state <= S_BOUND;
            endcase
        end
    end
endmodule
