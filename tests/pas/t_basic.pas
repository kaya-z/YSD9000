program t_basic;
{ expressions, statements, simple types }
const
  max = 10;
  neg = -3;
  letter = 'A';
  msg = 'hello';
type
  color = (red, green, blue, yellow);
  small = 0..9;
  digit = '0'..'9';
var
  fails, i, j, k, n: integer;
  c: char;
  b: boolean;
  col: color;
  s: small;
  d: digit;
  a: array[1..5] of integer;
  l: longint;

procedure check(line: integer; ok: boolean);
begin
  if not ok then begin
    writeln('FAIL at ', line);
    fails := fails + 1
  end
end;

begin
  fails := 0;
  i := 7; j := 3;
  check(1, i + j = 10);
  check(2, i - j = 4);
  check(3, i * j = 21);
  check(4, i div j = 2);
  check(5, i mod j = 1);
  check(6, -i + j = -4);
  check(7, (i > j) and (j < max));
  check(8, not (i = j));
  check(9, (i <> j) or false);
  check(10, neg + max = 7);
  check(11, ord(letter) = 65);
  check(12, chr(66) = 'B');
  check(13, succ('a') = 'b');
  check(14, pred(10) = 9);
  check(15, odd(7) and not odd(8));
  check(16, abs(-5) = 5);
  check(17, sqr(6) = 36);
  c := 'x';
  check(18, c = 'x');
  col := green;
  check(19, col = green);
  check(20, ord(blue) = 2);
  col := succ(col);
  check(21, col = blue);
  s := 9; check(22, s = 9);
  d := '5'; check(23, d = '5');
  n := 0;
  for i := 1 to max do n := n + i;
  check(24, n = 55);
  n := 0;
  for i := max downto 1 do n := n * 2 + 1;
  check(25, n = 1023);
  n := 0; i := 0;
  while i < 20 do begin i := i + 3; n := n + 1 end;
  check(26, n = 7);
  n := 0;
  repeat n := n + 5 until n >= 23;
  check(27, n = 25);
  for i := 1 to 5 do a[i] := i * i;
  n := 0;
  for i := 1 to 5 do n := n + a[i];
  check(28, n = 55);
  { case }
  n := 0;
  for i := 0 to 12 do
    case i of
      0: n := n + 1;
      1, 2, 3: n := n + 10;
      4..6: n := n + 100;
      9: n := n + 1000;
      else n := n + 2000
    end;
  { 0:1, 1-3:30, 4-6:300, 9:1000, 7,8,10,11,12: 10000 } 
  check(29, n = 11331);
  n := 0;
  case 'b' of
    'a': n := 1;
    'b': n := 2;
    'c': n := 3
  end;
  check(30, n = 2);
  b := i > 100;
  check(31, not b);
  i := 13; b := (i = 13) xor false;
  check(32, b);
  { longint }
  l := 100000;
  check(33, l = 100000);
  l := l * 3;
  check(34, l = 300000);
  l := l div 7;
  check(35, l = 42857);
  i := 200;
  l := i;
  l := l * 200;
  check(36, l = 40000);
  check(37, (l > 32767) and (l - 40000 = 0));
  { bit operations }
  check(38, (12 and 10) = 8);
  check(39, (12 or 3) = 15);
  check(40, (12 xor 5) = 9);
  { write formats }
  writeln('[', 42:5, ']', '[', -7:4, ']', '[', 'ab':4, ']', '[', true, ']', '[', 'c', ']');
  writeln(msg, ' ', l);
  if fails = 0 then writeln('PASS')
end.
