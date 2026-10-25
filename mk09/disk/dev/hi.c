/* hi.c - a program in C for MK09:   cc -o /hi /dev/hi.c   then   /hi a b c */
#include "types.h"
#include "mklib.h"

static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

int main(int argc, char **argv)
{
    int i;
    for (i = 0; i < argc; i++) printf("arg %d: %s\n", i, argv[i]);
    printf("fib(15) = %d\n", fib(15));
    return 0;
}
