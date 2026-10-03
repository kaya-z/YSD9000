/* ============================================================
 * YSD9000_poc  os/user/sieve.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* Sieve of Eratosthenes: counts primes below 8192 (classic BYTE benchmark flavour) */
#include <stdio.h>
#include <stdlib.h>
#include "ysdos.h"

#define SIZE 8190

int main(void)
{
    char *flags = (char *)malloc(SIZE + 1);
    int i, k, prime, count = 0, iter;
    unsigned long t0 = ysd_cycles(), t1;
    for (iter = 0; iter < 5; iter++) {
        count = 0;
        for (i = 0; i <= SIZE; i++) flags[i] = 1;
        for (i = 0; i <= SIZE; i++) {
            if (flags[i]) {
                prime = i + i + 3;
                for (k = i + prime; k <= SIZE; k += prime) flags[k] = 0;
                count++;
            }
        }
    }
    t1 = ysd_cycles();
    printf("sieve: %d primes (expected 1899), 5 iterations, %lu clocks\n", count, t1 - t0);
    return count == 1899 ? 0 : 1;
}
