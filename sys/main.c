#include <stdint.h>
#include <stdalign.h>
#include <stdatomic.h>
#include <stdbool.h>

#define NCPU			4
#define PAGESIZE		4096

#define asm			__asm__ __volatile__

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

#define TIMER_INTERVAL		(3*1000*1000) // about .3 second
#define CLINT_MTIMECMP		((volatile uint64 *)0x2004000)
#define CLINT_MTIME		((volatile uint64 *)0x200BFF8)

alignas(4096) char kernstacks[NCPU][PAGESIZE];
alignas(4096) char machstacks[NCPU][PAGESIZE];

extern void
machvec(void);

extern void
kernvec(void);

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

static void
print(const char *s)
{
	while (*s)
		uartputc(*s++);
}

static void
puts(const char *s)
{
	print(s);
	uartputc('\n');
}

_Noreturn void
panic(const char *s)
{
	print("panic: ");
	puts(s);
	for(;;);
}
_Noreturn void
kernstart(uint64 hartid)
{
	uartinit();

	uint64 r;
	asm("csrr %0,sstatus":"=r"(r));
	r |= 2; // SIE: supervisor interrupt enable
	asm("csrw sstatus,%0"::"r"(r));

	puts("ok!");
	for(;;)
	{
		asm("wfi":::"memory");
		uartputc('.'+hartid);
	}
}

// called by kernvec
void
kerntrap(void)
{
	uint64 r;

	asm("csrr %0,scause":"=r"(r));

	if(r == 0x8000000000000001ull)
	{
		// ack interrupt
		asm("csrr %0,sip":"=r"(r));
		r ^= 2; // clear SSIP bit
		asm("csrw sip,%0"::"r"(r));
	}
	else
	{
		panic("unexpected scause");
	}
}

_Noreturn void
machstart(uint64 hartid)
{
	uint64 r;

	// set thread pointer to hart id
	asm("mv tp,%0"::"r"(hartid));

	// set machine mode and supervisor mode interrupt handlers
	asm("csrw mscratch,%0"::"r"(&machstacks[hartid][4096-30*8]));
	asm("csrw mtvec,%0"::"r"(machvec));
	asm("csrw stvec,%0"::"r"(kernvec));

	// arm machine mode timer
	CLINT_MTIMECMP[hartid] = *CLINT_MTIME + TIMER_INTERVAL;

	// set MPP (M Previous Privilege) to supervisor mode
	asm("csrr %0,mstatus":"=r"(r));
	r &= 0xFFFFFFFFFFFFE7FFull;
	r |= 0x0000000000000800ull;
	asm("csrw mstatus,%0"::"r"(r));

	// disable paging
	asm("csrw satp,0");

	// delegate exceptions to supervisor mode
	asm("csrw medeleg,%0"::"r"(0xFFFF));

	// delegate interrupts to supervisor mode
	asm("csrw mideleg,%0"::"r"(0xFFFF));

	// enable supervisor mode interrupts
	asm("csrr %0,sie":"=r"(r));
	r |= 2; // SSIE: software
	r |= 32; // STIE: timer
	r |= 512; // SEIE: external
	asm("csrw sie,%0"::"r"(r));

	// set PMP (Physical Memory Protection) to something really big
	asm("csrw pmpaddr0,%0"::"r"(0x3FFFFFFFFFFFFFull));

	// PMPCFG0 = RWX + NAPOT + Locked
	asm("csrw pmpcfg0,15");

	// enable interrupts
	asm("csrr %0,mstatus":"=r"(r));
	r |= 8; // MIE: machine mode interrupt enable
	asm("csrw mstatus,%0"::"r"(r));

	asm("csrr %0,mie":"=r"(r));
	r |= 128; // MTIE: machine mode timer interrupt enable
	asm("csrw mie,%0"::"r"(r));

	// set mret return address
	asm("csrw mepc,%0"::"r"(kernstart));

	// switch to supervisor mode
	asm("csrr a0,mhartid; mret");

	__builtin_unreachable();
}

// called by machvec
void
machtrap(uint64 hartid)
{
	// rearm timer
	CLINT_MTIMECMP[hartid] += TIMER_INTERVAL;

	// raise supervisor interrupt to forward timer tick to kerntrap()
	asm("csrw sip,2");

	uartputc('+'+hartid);
}
