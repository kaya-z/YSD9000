/* ============================================================
 * YSD9000_poc  os/user/ymk/types.h
 * Version : 0.1.0
 * Date    : 2026-10-25
 * History :
 *   0.1.0  2026-10-25  Initial release.
 * ============================================================ */
/* the "types.h" of the MK09 sources (mk09/include/types.h) for the programs of MK09 that are built for SORA too (basic, sfp.h): found through -I os/user/ymk */
#ifndef MK_TYPES_H
#define MK_TYPES_H
typedef unsigned char  u8;
typedef signed char    s8;
typedef unsigned int   u16;
typedef int            s16;
typedef unsigned long  u32;
typedef long           s32;
#ifndef NULL
#define NULL ((void *)0)
#endif
#endif
