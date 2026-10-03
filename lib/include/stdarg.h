/* ============================================================
 * YSD9000_poc  lib/include/stdarg.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#ifndef _STDARG_H
#define _STDARG_H
typedef char *va_list;
#define va_start(ap, last) ((ap) = (char *)&(last) + ((sizeof(last) + 1) & ~1))
#define va_arg(ap, type) (*(type *)((ap) += ((sizeof(type) + 1) & ~1), (ap) - ((sizeof(type) + 1) & ~1)))
#define va_end(ap) ((void)0)
#define va_copy(d, s) ((d) = (s))
#endif
