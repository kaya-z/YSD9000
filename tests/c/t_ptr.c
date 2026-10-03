/* ============================================================
 * YSD9000_poc  tests/c/t_ptr.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"
#include <string.h>

int arr[10];
char buf[32];
int mat[3][4];
int (*fp)(int);
int twice(int x) { return 2 * x; }
int thrice(int x) { return 3 * x; }
int (*tbl[2])(int) = { twice, thrice };

struct node { int v; struct node *next; };

int sum(int *p, int n) { int s = 0; while (n--) s += *p++; return s; }
void swap(int *a, int *b) { int t = *a; *a = *b; *b = t; }
int len(const char *s) { const char *p = s; while (*p) p++; return p - s; }

int main(void)
{
    int i, *p, **pp, x = 5;
    char *cp;
    struct node n1, n2, n3, *np;

    for (i = 0; i < 10; i++) arr[i] = i * i;
    CHECK(arr[3] == 9); CHECK(*(arr + 4) == 16); CHECK(sum(arr, 10) == 285); CHECK(sum(arr + 2, 3) == 29);
    p = arr; p += 5; CHECK(*p == 25); p--; CHECK(*p == 16); CHECK(p - arr == 4); CHECK(&arr[7] - &arr[2] == 5);
    CHECK(p < arr + 5); CHECK(p == &arr[4]); CHECK(p != arr);
    pp = &p; **pp = 99; CHECK(arr[4] == 99);
    swap(&arr[0], &arr[9]); CHECK(arr[0] == 81 && arr[9] == 0);
    strcpy(buf, "hello"); CHECK(len(buf) == 5); CHECK(buf[1] == 'e'); CHECK(*(buf + 4) == 'o');
    cp = buf; cp += 2; CHECK(*cp == 'l'); CHECK(strlen(cp) == 3);
    for (i = 0; i < 3; i++) { int j; for (j = 0; j < 4; j++) mat[i][j] = i * 10 + j; }
    CHECK(mat[2][3] == 23); CHECK(mat[1][0] == 10); CHECK(*(*(mat + 1) + 2) == 12); CHECK(sizeof(mat) == 24); CHECK(sizeof(mat[0]) == 8);
    CHECK((&mat[2][0] - &mat[0][0]) == 8);
    fp = twice; CHECK(fp(7) == 14); fp = thrice; CHECK((*fp)(7) == 21);
    CHECK(tbl[0](5) == 10); CHECK(tbl[1](5) == 15);
    n1.v = 1; n1.next = &n2; n2.v = 2; n2.next = &n3; n3.v = 3; n3.next = 0;
    i = 0; for (np = &n1; np; np = np->next) i += np->v; CHECK(i == 6);
    CHECK(n1.next->next->v == 3);
    np = &n2; np->next->v = 30; CHECK(n3.v == 30);
    CHECK((char *)&x == (char *)&x); CHECK((void *)0 == 0);
    {
        char *s = "abc";
        CHECK(s[0] == 'a' && s[2] == 'c' && s[3] == 0);
        CHECK(strcmp(s, "abc") == 0); CHECK(strcmp(s, "abd") < 0); CHECK(strcmp("b", "a") > 0);
        CHECK(sizeof("abcd") == 5);
    }
    {
        int a2[5] = { 1, 2, 3 };
        CHECK(a2[0] == 1 && a2[2] == 3 && a2[3] == 0 && a2[4] == 0);
        CHECK(sizeof(a2) == 10);
    }
    {
        char c2[] = "xyz"; CHECK(sizeof(c2) == 4); CHECK(c2[2] == 'z');
    }
    {
        int v = 10; int *q = &v; int **qq = &q; ***&qq; CHECK(**qq == 10);
    }
    DONE();
}
