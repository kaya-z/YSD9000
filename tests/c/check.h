/* ============================================================
 * YSD9000_poc  tests/c/check.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#ifndef CHECK_H
#define CHECK_H
#include <stdio.h>
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define DONE() do { if (fails) { printf("%d FAILURES\n", fails); return 1; } printf("PASS\n"); return 0; } while (0)
#endif
