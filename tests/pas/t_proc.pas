program t_proc;
{ procedures, functions, var parameters, recursion, forward, nested procedures, records, arrays, pointers }
type
  vec = array[0..4] of integer;
  grid = array[1..3, 1..3] of integer;
  point = record x, y: integer end;
  line = record a, b: point; tag: char end;
  link = ^node;
  node = record val: integer; next: link end;
var
  fails: integer;
  v: vec;
  g: grid;
  p, q: point;
  ln: line;
  head, t: link;
  i, n: integer;

procedure check(lineno: integer; ok: boolean);
begin
  if not ok then begin
    writeln('FAIL at ', lineno);
    fails := fails + 1
  end
end;

function fact(n: integer): integer;
begin
  if n <= 1 then fact := 1 else fact := n * fact(n - 1)
end;

function fib(n: integer): integer;
begin
  if n < 2 then fib := n else fib := fib(n - 1) + fib(n - 2)
end;

function gcd(a, b: integer): integer;
begin
  while b <> 0 do begin
    n := a mod b; a := b; b := n
  end;
  gcd := a
end;

procedure swap(var a, b: integer);
var t: integer;
begin
  t := a; a := b; b := t
end;

procedure fill(var x: vec; k: integer);
var j: integer;
begin
  for j := 0 to 4 do x[j] := j * k
end;

function sum(x: vec): integer;
var j, s: integer;
begin
  s := 0;
  for j := 0 to 4 do s := s + x[j];
  x[0] := 99;           { a copy: the caller does not see it }
  sum := s
end;

function isodd(n: integer): boolean; forward;
function iseven(n: integer): boolean;
begin
  if n = 0 then iseven := true else iseven := isodd(n - 1)
end;
function isodd;
begin
  if n = 0 then isodd := false else isodd := iseven(n - 1)
end;

function outer(a: integer): integer;
var x, y: integer;
  procedure inner(b: integer);
  var z: integer;
    procedure innermost;
    begin
      x := x + b + z + a
    end;
  begin
    z := 100;
    innermost;
    y := y + 1
  end;
begin
  x := 1; y := 0;
  inner(10);
  inner(20);
  outer := x * 10 + y
end;

function len(l: link): integer;
var c: integer;
begin
  c := 0;
  while l <> nil do begin c := c + 1; l := l^.next end;
  len := c
end;

function dist(a: point; var b: point): integer;
begin
  b.x := b.x + 1;
  dist := abs(a.x - b.x) + abs(a.y - b.y)
end;

begin
  fails := 0;
  check(1, fact(5) = 120);
  check(2, fib(15) = 610);
  check(3, gcd(48, 18) = 6);
  i := 5; n := 9;
  swap(i, n);
  check(4, (i = 9) and (n = 5));
  fill(v, 3);
  check(5, v[4] = 12);
  check(6, sum(v) = 30);
  check(7, v[0] = 0);
  check(8, iseven(10) and not iseven(7) and isodd(7));
  { outer(5): inner(10): x = 1 + 10 + 100 + 5 = 116; inner(20): x = 116 + 20 + 100 + 5 = 241; y = 2 }
  check(9, outer(5) = 2412);
  for i := 1 to 3 do for n := 1 to 3 do g[i, n] := i * 10 + n;
  check(10, g[2, 3] = 23);
  check(11, g[3][1] = 31);
  p.x := 3; p.y := 4;
  q := p;
  q.x := 10;
  check(12, (p.x = 3) and (q.x = 10) and (q.y = 4));
  ln.a := p; ln.b := q; ln.tag := 'z';
  check(13, (ln.b.x = 10) and (ln.a.y = 4) and (ln.tag = 'z'));
  check(14, dist(p, q) = 8 + 0);
  check(15, q.x = 11);
  head := nil;
  for i := 1 to 5 do begin
    new(t); t^.val := i * i; t^.next := head; head := t
  end;
  check(16, len(head) = 5);
  check(17, head^.val = 25);
  n := 0; t := head;
  while t <> nil do begin n := n + t^.val; t := t^.next end;
  check(18, n = 55);
  while head <> nil do begin t := head; head := head^.next; dispose(t) end;
  check(19, head = nil);
  new(t); t^.val := 7; check(20, t^.val = 7); dispose(t);
  if fails = 0 then writeln('PASS')
end.
