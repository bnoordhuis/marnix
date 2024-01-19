#include <stdint.h>
#include <stdalign.h>
#include <stdatomic.h>
#include <stdbool.h>

#define NCPU			4
#define PAGESIZE		4096

typedef unsigned char		byte;
typedef unsigned long		uint32;
typedef unsigned long long	uint64;
typedef unsigned long long	uintptr;

#define UART0_REG(x)		(*(volatile byte *)(0x10000000+x))
#define RHR			UART0_REG(0)
#define THR			UART0_REG(0)
#define IER			UART0_REG(1)
#define FCR			UART0_REG(2)
#define ISR			UART0_REG(2)
#define LCR			UART0_REG(3)
#define LSR			UART0_REG(5)

static void
uartinit(void)
{
	IER = 0;	// disable interrupts
	LCR = 128;	// set baud rate
	RHR = 3;	// LSB for 38.4k
	IER = 0;	// MSB for 38.k
	LCR = 3;	// 8 bits, no parity
	FCR = 7;	// reset and clear fifos
	IER = 3;	// send/receive enable
}

static void
uartputc(byte c)
{
	while(!(LSR & 32)); // wait for THR to clear
	THR = c;
}

static byte
uartgetc(void)
{
	while(!(LSR & 1)); // wait for RHR to fill up
	return RHR;
}

void
puts(char *s)
{
	while (*s)
		uartputc(*s++);
	uartputc('\n');
}

_Noreturn void
supervisormodestart(void)
{
	uartinit();
	puts("ok!");
	for(;;)
		__asm__ __volatile__("wfi":::"memory");
}

_Noreturn void
machinemodestart(void)
{
	uint64 r;

	// set MPP (M Previous Privilege) to supervisor mode
	__asm__ __volatile__("csrr %0,mstatus":"=r"(r));
	r &= 0xFFFFFFFFFFFFE7FFull;
	r |= 0x0000000000000800ull;
	__asm__ __volatile__("csrw mstatus,%0"::"r"(r));

	// set mret return address
	__asm__ __volatile__("csrw mepc,%0"::"r"((uintptr)supervisormodestart));

	// disable paging
	__asm__ __volatile__("csrw satp,0");

	// delegate exceptions to supervisor mode
	__asm__ __volatile__("csrw medeleg,%0"::"r"(0xFFFF));

	// delegate interrupts to supervisor mode
	__asm__ __volatile__("csrw mideleg,%0"::"r"(0xFFFF));

	// enable supervisor mode interrupts
	__asm__ __volatile__("csrr %0,sie":"=r"(r));
	r |= 2; // SSIE: software
	r |= 32; // STIE: timer
	r |= 512; // SEIE: external
	__asm__ __volatile__("csrw sie,%0"::"r"(r));

	// set PMP (Physical Memory Protection) to something really big
	__asm__ __volatile__("csrw pmpaddr0,%0"::"r"(0x3FFFFFFFFFFFFFull));

	// PMPCFG0 = RWX + NAPOT + Locked
	__asm__ __volatile__("csrw pmpcfg0,15");

	// set thread pointer to hart id
	__asm__ __volatile__("csrr %0,mhartid":"=r"(r));
	__asm__ __volatile__("mv tp,%0"::"r"(r));

	// switch to supervisor mode
	__asm__ __volatile__("mret");

	__builtin_unreachable();
}

alignas(4096) char stacks[NCPU][PAGESIZE];
