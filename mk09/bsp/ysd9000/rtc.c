/* SPDX-License-Identifier: MIT */
/* rtc.c - the clock of YSD9000_poc.  There is no calendar chip and no battery: the clock counts the ticks of the system (50 Hz, the 32 bit uptime
 * of the kernel: SYS_TICKS and SYS_TICKHI) from a base.  The base is the date and time of the build (BUILD_DATE, BUILD_TIME: FAT format) until
 * `date -s` sets the clock (FS_STIME); a reboot starts again from the build.  Seconds since 1980-01-01 are kept in 32 bits (until 2116). */
#include "bsp.h"
#include "mk09.h"

#ifndef BUILD_DATE
#define BUILD_DATE      ((46u << 9) | (10u << 5) | 16u)     /* 2026-10-16 */
#endif
#ifndef BUILD_TIME
#define BUILD_TIME      0
#endif

static const u8 mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
static u32 base;                                /* seconds since 1980-01-01 00:00:00 at the uptime 0 */
static u8 have_base;

static u8 leap(u16 y) { return (y & 3) == 0; }  /* (1980..2107: every fourth year; 2000 was a leap year) */

/* FAT date and time -> seconds since 1980 */
static u32 to_secs(u16 date, u16 time)
{
    u16 y = date >> 9, mo = (date >> 5) & 15, d = date & 31, i;
    u32 days = (u32)y * 365 + (y + 3) / 4;      /* the days of the years before (1980 is a leap year) */
    for (i = 1; i < mo; i++) days += mdays[i - 1] + (i == 2 && leap(y));
    days += d - 1;
    return days * 86400UL + (u32)(time >> 11) * 3600UL + (u32)((time >> 5) & 63) * 60UL + (u32)((time & 31) << 1);
}

static u32 uptime(void)                         /* seconds of uptime */
{
    u16 hi, lo;
    do { hi = mk_tickhi(); lo = mk_ticks(); } while (hi != mk_tickhi());
    return (((u32)hi << 16) | lo) / TICK_HZ;
}

void bsp_now_fat(u16 *date, u16 *time)
{
    u32 s, days;
    u16 y, mo;
    u32 sec;
    if (!have_base) { base = to_secs(BUILD_DATE, BUILD_TIME); have_base = 1; }
    s = base + uptime();
    days = s / 86400UL;
    sec = s % 86400UL;
    y = 0;
    for (;;) {                                  /* the year: 366 days in a leap year */
        u16 n = leap(y) ? 366 : 365;
        if (days < n) break;
        days -= n;
        y++;
    }
    for (mo = 0; mo < 12; mo++) {
        u16 n = mdays[mo] + (mo == 1 && leap(y));
        if (days < n) break;
        days -= n;
    }
    *date = (y << 9) | ((mo + 1) << 5) | (u16)(days + 1);
    *time = (u16)(((u16)(sec / 3600) << 11) | ((u16)((sec / 60) % 60) << 5) | (u16)((sec % 60) >> 1));
}

/* set the clock to a FAT date and time (the checks are done by the caller: settime()) */
void bsp_set_fat(u16 date, u16 time)
{
    base = to_secs(date, time) - uptime();
    have_base = 1;
}
