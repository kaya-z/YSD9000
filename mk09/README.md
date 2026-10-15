# MK09 on the YSD9000_poc

The MK09 microkernel (originally for the MC6809, MIT) ported to the YSD9000_poc: every task has its own address space (MMU), the servers (TTY, DISK, FS = FAT16, PM) and the programs are ordinary tasks.  See [../docs/MK09.md](../docs/MK09.md) (Japanese) for the differences from the original, the memory map and the tests.

```
make -C .. mk09        # or: make   (in this directory, after "make" in the parent for the toolchain)
make -C .. run-mk09    # boot build/mk09.img in the simulator
python3 tests/mk09_test.py
```
