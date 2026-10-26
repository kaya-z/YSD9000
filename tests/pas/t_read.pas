program t_read;
var a, b: integer; c, d: char; l: longint; n: integer;
begin
  read(a, b);
  writeln(a + b);
  readln;
  read(c, d);
  writeln(c, d, ord(d));
  readln(l);
  writeln(l * 2);
  b := 0;
  for n := 1 to 3 do begin
    readln(a);
    b := b + a
  end;
  writeln('sum ', b)
end.
