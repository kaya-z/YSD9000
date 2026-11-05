# fpga/study/strinsn - study of string instructions (docs/STRINSN.md)

**Not part of the build, not part of the processor.**  Everything here is a copy of a file of the real design (`fpga/rtl/ysd9000_cpu.v`, `src/sim/sim.c`, `src/common/ysd_isa.h`, `lib/strasm.s`) with an experimental
instruction at OP5=27.  The real files are not changed.

| file | what |
|---|---|
| `rtl/ysd9000_cpu_ldz.v`, `_ldz2.v` | LDZ ea (a MOV that sets Z = a byte of the word is zero); `ldz2` takes the flag from the registered operand |
| `rtl/ysd9000_cpu_str.v`, `_str2.v`, `_str3.v` | SCPY / SCMP / SLEN rd,rs; `str2` shares two incrementers (the one in the study), `str3` = `str2` without SCMP |
| `sim/sim_ldz.c`, `sim/sim_str.c` (+ `ysd_isa_*.h`) | the C simulator with the same instructions (build: `gcc -O2 -w -std=gnu11 -o ysd-sim-str sim/sim_str.c ../../../src/common/{util,yof,disasm}.c`) |
| `lib/strasm_ldz.s`, `lib/strasm_str.s` | `strcpy` `strcmp` `strlen` with the new instructions (`.word` encodings: (27<<11)\|(A<<7)\|(B<<3)\|X) |
| `build_study.sh` | `fpga/scripts/build.sh` with `STUDY_NAME` (build/fpga_study/NAME) and `CPU_V` (the CPU source); `CPU_FAST=1`, `PNR_PLACE=0..2` |
| `build_soc_study.sh` | the Verilator SoC with the board's RAM path (soc_ps / soc_ps0) and another CPU |
| `cmp_trace_*.sh` | RTL against simulator, instruction by instruction (like `fpga/sim/cmp_trace.sh`) |
| `report.py` | logic / CLS / registers / Fmax of a build |
