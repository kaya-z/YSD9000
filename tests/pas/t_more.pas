program t_more;
{ YSD9000_poc tests/pas/t_more.pas  Version : 0.1.0  Date : 2026-12-26 : longint, aggregates, forward, deep nesting, signed bytes, pointers }
const big = 100000; hi = 'hello';
type
  small = -100..100;
  color = (red, green, blue);
  pt = record x, y: integer; tag: char; l: longint end;
  vec = array[0..4] of pt;
  str = array[1..5] of char;
  link = ^node;
  node = record v: integer; next: link end;
var
  i, j: integer;  a, b: longint;  s: small;  v, w: vec;  t: str;  head, p: link;
  m: array[1..3, 1..4] of integer;  c: char;  col: color;  f: boolean;

function odd2(n: integer): boolean; forward;
function even2(n: integer): boolean;
begin if n = 0 then even2 := true else even2 := odd2(n - 1) end;
function odd2;
begin if n = 0 then odd2 := false else odd2 := even2(n - 1) end;

function fact(n: integer): longint;
begin if n <= 1 then fact := 1 else fact := n * fact(n - 1) end;

procedure byval(x: vec; var y: vec; n: integer; big2: longint);
var k: integer;
begin
  x[1].x := 999;
  for k := 0 to 4 do y[k] := x[k];
  writeln('byval ', n, ' ', big2, ' ', y[1].x)
end;

procedure l1(a1: integer);
var u: integer;
  procedure l2(a2: integer);
  var q: integer;
    procedure l3(a3: integer);
    begin u := u + a1 + a2 + a3; q := q + 1 end;
  begin q := 0; l3(10); l3(20); writeln('q ', q) end;
begin u := 0; l2(a1 * 2); writeln('u ', u) end;

procedure swap(var x, y: longint);
var z: longint;
begin z := x; x := y; y := z end;

procedure ch(x: small; y: char; z: boolean);
begin writeln(x, ' ', y, ' ', z) end;

begin
  a := big; b := -7;
  writeln(a * b, ' ', a div b, ' ', a mod b);
  write(-a, ' ');
  write(abs(b), ' ');
  writeln(a - b * 3);
  writeln(a > b, ' ', a < b, ' ', a = 100000);
  writeln(a <> b, ' ', b <= -7, ' ', b >= a);
  a := 65535; a := a + 1; writeln(a, ' ', a - 1);
  swap(a, b); writeln(a, ' ', b);
  write(fact(12), ' ');
  writeln(even2(10), ' ', odd2(7));
  i := -32767; j := i - 1; writeln(j, ' ', j div 3, ' ', j mod 3);
  writeln(sqr(100), ' ', sqr(a));
  s := -50; writeln(s, ' ', s * 2, ' ', s < 0);
  ch(-5, 'z', false); ch(100, succ('a'), odd(3));
  for i := 0 to 4 do begin v[i].x := i * 3; v[i].y := -i; v[i].tag := chr(ord('A') + i); v[i].l := i * 70000 end;
  byval(v, w, 5, 123456);
  write(v[1].x, ' ', w[4].tag);
  writeln(w[2].y, ' ', w[3].l);
  t := hi; writeln(t, ' [', t:8, '] ', hi, '!');
  for i := 1 to 3 do for j := 1 to 4 do m[i, j] := i * 10 + j;
  i := 2; j := 3; write(m[i, j], ' ');
  writeln(m[3, 4], ' ', m[i][j - 1]);
  head := nil;
  for i := 1 to 5 do begin new(p); p^.v := i * i; p^.next := head; head := p end;
  p := head; while p <> nil do begin write(p^.v, ' '); p := p^.next end; writeln;
  while head <> nil do begin p := head; head := head^.next; dispose(p) end;
  for c := 'e' downto 'a' do write(c); writeln;
  for col := red to blue do write(ord(col)); writeln;
  l1(1);
  f := (i > 0) and not (i = 3) or false; write(f, ' ', (12 and 10), ' ');
  writeln((12 or 3), ' ', not 5);
  case 7 of 1..3: writeln('low'); 5, 7: writeln('mid'); else writeln('other') end;
  halt(0)
end.
