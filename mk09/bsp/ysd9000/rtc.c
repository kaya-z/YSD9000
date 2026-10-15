/* SPDX-License-Identifier: MIT */
/* rtc.c - YSD9000_poc has no real time clock: the date is the one of the build (BUILD_DATE = FAT date, BUILD_TIME) */
#include "bsp.h"

#ifndef BUILD_DATE
#define BUILD_DATE      ((46u << 9) | (10u << 5) | 16u)     /* 2026-10-16 */
#endif
#ifndef BUILD_TIME
#define BUILD_TIME      0
#endif

void bsp_now_fat(u16 *date, u16 *time)
{
    *date = BUILD_DATE;
    *time = BUILD_TIME;
}
