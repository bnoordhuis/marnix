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

#define CSR(name)					\
	static inline uint64 r_##name(void)		\
	{						\
		uint64 r;				\
		asm("csrr %0,"#name:"=r"(r));		\
		return r;				\
	}						\
	static inline void w_##name(uint64 r)		\
	{						\
		asm("csrw "#name ",%0"::"r"(r));	\
	}

// machine mode csrs
CSR(medeleg)
CSR(mepc)
CSR(mhartid)
CSR(mideleg)
CSR(mie)
CSR(mscratch)
CSR(mstatus)
CSR(mtvec)
CSR(pmpaddr0)
CSR(pmpcfg0)

// supervisor mode csrs
CSR(satp)
CSR(scause)
CSR(sie)
CSR(sip)
CSR(sstatus)
CSR(stvec)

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

	w_sstatus(2 | r_sstatus()); // SIE: supervisor interrupt enable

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
	if(r_scause() == 0x8000000000000001ull)
	{
		// ack interrupt, clear SSIP bit
		w_sip(2 ^ r_sip());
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
	w_mscratch((uint64)&machstacks[hartid][4096-30*8]);
	w_mtvec((uint64)machvec);
	w_stvec((uint64)kernvec);

	// arm machine mode timer
	CLINT_MTIMECMP[hartid] = *CLINT_MTIME + TIMER_INTERVAL;

	// set MPP (M Previous Privilege) to supervisor mode
	r = r_mstatus();
	r &= 0xFFFFFFFFFFFFE7FFull;
	r |= 0x0000000000000800ull;
	w_mstatus(r);

	// turn off paging for the moment
	w_satp(0);

	// delegate exceptions to supervisor mode
	w_medeleg(0xFFFF);

	// delegate interrupts to supervisor mode
	w_mideleg(0xFFFF);

	// enable supervisor mode interrupts
	r = r_sie();
	r |= 2; // SSIE: software
	r |= 32; // STIE: timer
	r |= 512; // SEIE: external
	w_sie(r);

	// set PMP (Physical Memory Protection) to something really big
	w_pmpaddr0(0x3FFFFFFFFFFFFFull);

	// PMPCFG0 = RWX + NAPOT + Locked
	w_pmpcfg0(15);

	// enable machine mode interrupts
	w_mstatus(8 | r_mstatus());	// MIE: machine mode interrupt enable
	w_mie(128 | r_mie());		// MTIE: machine mode timer interrupt enable

	// set mret return address
	w_mepc((uint64)kernstart);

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
	w_sip(2);

	uartputc('+'+hartid);
}
