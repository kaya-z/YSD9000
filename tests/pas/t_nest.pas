program t_nest;
{ nested procedures: static links, parameters and variables of the procedures around, recursion }
var
  fails, total: integer;
  arr: array[1..6] of integer;

procedure check(line: integer; ok: boolean);
begin
  if not ok then begin writeln('FAIL at ', line); fails := fails + 1 end
end;

function outer(n: integer; var cnt: integer): integer;
var acc: integer;
  function inner(k: integer): integer;
  var local: integer;
    procedure bump(d: integer);
    begin
      acc := acc + d;
      cnt := cnt + 1;
      local := local + n
    end;
  begin
    local := 0;
    bump(k);
    bump(k * 2);
    inner := local + acc
  end;
begin
  acc := 0;
  outer := inner(n)
end;

procedure walk(depth: integer);
var mark: integer;
  procedure note;
  begin
    mark := mark + depth;
    total := total + 1
  end;
begin
  mark := 0;
  note;
  if depth > 0 then walk(depth - 1);
  note;
  arr[depth + 1] := mark
end;

procedure ptest;
var a, b: integer;
  procedure sw(var x, y: integer);
  var t: integer;
  begin t := x; x := y; y := t end;
begin
  a := 1; b := 2;
  sw(a, b);
  check(5, (a = 2) and (b = 1))
end;

function sumto(n: integer): integer;
  function go(i, acc: integer): integer;
  begin
    if i > n then go := acc else go := go(i + 1, acc + i)
  end;
begin
  sumto := go(1, 0)
end;

var c: integer;
begin
  fails := 0; total := 0;
  c := 0;
  { n = 3: bump(3): acc = 3, local = 3; bump(6): acc = 9, local = 6; inner = 6 + 9 = 15; cnt = 2 }
  check(1, outer(3, c) = 15);
  check(2, c = 2);
  walk(3);
  { depth 3: mark = 3 + 3 = 6, depth 2: 4, depth 1: 2, depth 0: 0 }
  check(3, (arr[4] = 6) and (arr[3] = 4) and (arr[2] = 2) and (arr[1] = 0));
  check(4, total = 8);
  ptest;
  check(6, sumto(100) = 5050);
  if fails = 0 then writeln('PASS')
end.
