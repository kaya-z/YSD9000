/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/* mem - the memory for the programs (the frame pool, in frames of 4 KB) and the programs that run */
#include "types.h"
#include "mklib.h"

int main(void)
{
    u16 total, freep, big, procs;
    if (meminfo(&total, &freep, &big, &procs) < 0) { puts("mem: no answer"); return 1; }
    printf("%u frames of 4 KB: %u free (%u KB); %u programs\n", total, freep, (u16)(freep << 2), procs);
    return 0;
}
