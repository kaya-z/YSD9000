{ hip.pas - a program in Pascal for SORA, compiled on the PC:   make build/pas/hip.yxe   (on the card: run hip) }
{ YSD9000_poc  os/user/hip.pas   Version : 0.1.0   Date : 2026-12-26   (the sample of MK09, mk09/disk/dev/hip.pas, with another title) }
program hip;
const
  n = 30;
var
  sieve: array[2..n] of boolean;
  i, j, count: integer;

function fib(k: integer): integer;
begin
  if k < 2 then fib := k else fib := fib(k - 1) + fib(k - 2)
end;

procedure primes;
var found: integer;
  procedure show(p: integer);
  begin
    write(p:4);
    found := found + 1
  end;
begin
  found := 0;
  for i := 2 to n do sieve[i] := true;
  for i := 2 to n do
    if sieve[i] then begin
      show(i);
      j := i + i;
      while j <= n do begin sieve[j] := false; j := j + i end
    end;
  writeln;
  count := found
end;

begin
  writeln('Pascal on SORA');
  primes;
  writeln(count, ' primes up to ', n);
  writeln('fib(15) = ', fib(15))
end.
