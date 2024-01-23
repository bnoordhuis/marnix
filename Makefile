CROSS	=riscv64-linux-gnu-
CC	=$(CROSS)gcc
LD	=$(CROSS)ld

CFLAGS	+=-Wall -Wextra -std=c2x
CFLAGS	+=-ffreestanding -fno-common -fno-pie -nostdlib -mcmodel=medany
CFLAGS	+=-O0 -g -fno-omit-frame-pointer

GDB	=gdb-multiarch
SMP	=2

.PHONY: all clean gdb qemu

all: k.out

clean:
	$(RM) k.out sys/*.[ado]

qemu: k.out
	qemu-system-riscv64 -kernel $< -machine virt -bios none -nographic -m 128 -smp $(SMP)

gdb:
	$(GDB) -q -x gdbinit k.out

qemu-gdb: k.out
	qemu-system-riscv64 -S -s -kernel $< -machine virt -bios none -nographic -m 128 -smp $(SMP)

k.out: sys/sys.ld sys/start.o sys/main.o
	$(LD) -o $@ -T $^
