/* ============================================================
 * YSD9000_poc  mk09/dev/cdef.h
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* The C compiler of MK09 is three programs one after the other (each has the 60 KB of a program for itself), with files in between:
 *
 *     cpp  file.c  ->  file.i      the preprocessor (dev/cpp9.c)
 *     cc1  file.i  ->  file.ir     the front end (dev/cc1.c): declarations, types, expressions as trees; control flow as labels and jumps
 *     pas1 file.pas -> file.ir    the front end of Pascal (dev/pas1.c) instead of cpp + cc1
 *     inl  file.ir ->  file.iro    the inliner (dev/inl9.c): small functions of the file are put into their callers (IR in, IR out)
 *     cg   file.iro ->  file.s     the back end (dev/cg9.c): the trees become YSD9000 assembly (for as)
 *     cc            the driver (dev/cc.c): runs the passes, as, and the linker
 *
 * The intermediate language (.ir) is text.  A line is a statement; an expression is a tree in prefix notation, the tokens are separated by blanks.
 * A type letter t is one of   c  signed char   b  unsigned char   i  int   u  unsigned int or pointer   l  long   m  unsigned long   v  void.
 * Values of c and b in a register are int (the loads M c and M b extend); the arithmetic is done in i, u, l, m.
 *
 * Statements (the first letter, then blank-separated operands):
 *     F name g        a function begins (g = 1: global); the code goes to .text
 *     E size          the function ends; size = bytes of the local variables (they start at L 0)
 *     X tree          an expression whose value is not used
 *     R tree | R      return (with a value | without)
 *     T tree label    jump to the label if the tree is not zero
 *     U tree label    jump to the label if the tree is zero
 *     J label         jump
 *     D label         define a label
 *     S text...       the rest of the line is written to the assembly file as it is (data, strings, asm)
 *
 * Expressions (operands: sub-trees; the others are numbers or names):
 *     K t v           constant (a number)
 *     G name off      address of a symbol (+ off); name as the assembler writes it (_f, .LC3)
 *     L off           address of a local variable (off from the start of the locals)
 *     P off           address of a parameter (off from the first parameter)
 *     M t a           load a value of type t from the address a (c, b: a byte extended to int)
 *     A t a v         store v at a (v has the type t or int for c, b); the value is v
 *     a o t a v       a o= v   (o is one of + - * / % & | ^ l r;  l and r are the shifts; v is an int for the shifts, otherwise of type t)
 *     i t a n         ++a (the pointer: n = size of the object), n is added      j t a n    a++ (the value is the old one)
 *     + - * / % & | ^ l r t a b      arithmetic of type t (l, r: shifts, b is an int)
 *     n t a   ~ t a   ! t a          negation, complement, logical not (the result of ! is int)
 *     < > { } = # t a b              <, >, <=, >=, ==, != on operands of type t; the value is int 0 or 1
 *     Y a b   Z a b                  && and ||  (int)
 *     ? t c a b       c ? a : b
 *     , t a b         comma
 *     X to from a     conversion:  Xli  int to long   Xlu  unsigned to long   Xil  long to int   Xci  int to signed char   Xbi  int to unsigned char
 *     C t n f a1..an  a call of the function f (an address) with n arguments (an argument of type l or m takes two words), t = the type of the result
 *     Q size d s      copy size bytes from the address s to the address d (the value is d)
 *     W size a        fill size bytes at the address a with zeros
 */
#ifndef CDEF_H
#define CDEF_H
#endif
