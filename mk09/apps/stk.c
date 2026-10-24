/* SPDX-License-Identifier: MIT */
/*
 * stk - how deep did the stacks of the system tasks go?  (a diagnostic tool)
 *
 * The servers fill their unused stack with $A5 when they start (lib/crt0.s).  Every task has its own address space on the YSD9000, so the
 * kernel looks at the memory (mk_tinfo with ti.stk = 1) and reports the longest run of $A5 bytes; this program prints, for each task, the
 * size of its region and how many bytes of its stack area have never been touched.
 */
#include "types.h"
#include "mklib.h"

int main(void)
{
    taskinfo_t ti;
    u8 t;

    puts("TID REGION         UNUSED STACK (bytes)");
    for (t = 1; t < TID_USER0; t++) {                  /* (the system servers: only they fill their stack with $A5) */
        ti.stk = 1;
        if (mk_tinfo(t, &ti) || ti.state == TS_FREE) continue;
        printf("%3d %04x-%04x  %5u (the run ends %u bytes below the top)\n", t, ti.lo, ti.hi, ti.stk, ti.hi - ti.lo - ti.stkend);
    }
    return 0;
}
