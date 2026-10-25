# t1.ld - a linker script for the test
entry _start
place .text at 0x1000
place .data after .text
place .bss after .data
