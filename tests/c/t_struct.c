/* ============================================================
 * YSD9000_poc  tests/c/t_struct.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"
#include <string.h>
#include <stddef.h>

struct pt { int x, y; };
struct rect { struct pt a, b; char name[6]; };
struct mix { char c; int i; char d; long l; };
union u { int i; char c[2]; long l; };
enum color { RED, GREEN = 5, BLUE };
typedef struct { unsigned char r, g, b; } rgb_t;

struct pt origin = { 0, 0 };
struct rect gr = { { 1, 2 }, { 3, 4 }, "box" };
struct pt pts[3] = { { 1, 2 }, { 3, 4 }, { 5, 6 } };
rgb_t colors[2] = { { 10, 20, 30 }, { 40, 50, 60 } };

int area(struct rect *r) { return (r->b.x - r->a.x) * (r->b.y - r->a.y); }
void move(struct pt *p, int dx, int dy) { p->x += dx; p->y += dy; }
int sump(struct pt p[], int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i].x + p[i].y; return s; }

int main(void)
{
    struct pt p = { 3, 4 }, q;
    struct rect r;
    struct mix m;
    union u un;
    enum color c = BLUE;
    rgb_t col;

    q = p; CHECK(q.x == 3 && q.y == 4);
    q.x = 9; CHECK(p.x == 3);
    r.a = p; r.b.x = 10; r.b.y = 20; strcpy(r.name, "abc");
    CHECK(r.a.y == 4); CHECK(area(&r) == 7 * 16); CHECK(strcmp(r.name, "abc") == 0);
    move(&r.a, 1, 1); CHECK(r.a.x == 4 && r.a.y == 5);
    CHECK(gr.b.y == 4); CHECK(gr.name[2] == 'x');
    CHECK(sump(pts, 3) == 21); CHECK(pts[1].y == 4);
    CHECK(colors[1].g == 50); col = colors[0]; CHECK(col.b == 30);
    CHECK(sizeof(struct pt) == 4); CHECK(sizeof(struct rect) == 14); CHECK(sizeof(rgb_t) == 3);
    CHECK(offsetof(struct rect, name) == 8); CHECK(offsetof(struct mix, i) == 2); CHECK(offsetof(struct mix, d) == 4);
    CHECK(offsetof(struct mix, l) == 6); CHECK(sizeof(struct mix) == 10);
    un.l = 0x01020304L; CHECK(un.i == 0x0304); CHECK(un.c[0] == 4); CHECK(un.c[1] == 3); CHECK(sizeof(un) == 4);
    CHECK(RED == 0 && GREEN == 5 && BLUE == 6); CHECK(c == 6); c = RED; CHECK(c + 1 == 1);
    memset(&m, 0, sizeof m); m.c = 'a'; m.i = 1000; m.d = 'b'; m.l = 70000L;
    CHECK(m.c == 'a' && m.i == 1000 && m.d == 'b' && m.l == 70000L);
    {
        struct pt *pp = pts + 1;
        CHECK(pp->x == 3); pp++; CHECK(pp->y == 6); CHECK(pp - pts == 2);
        *pp = origin; CHECK(pts[2].x == 0 && pts[2].y == 0);
    }
    {
        struct pt a[2], b[2];
        a[0].x = 1; a[0].y = 2; a[1].x = 3; a[1].y = 4;
        memcpy(b, a, sizeof a); CHECK(b[1].x == 3 && b[0].y == 2);
    }
    DONE();
}
