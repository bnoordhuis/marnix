#include <stdalign.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NCPU			4
#define PAGESIZE		4096

#define asm			__asm__ __volatile__
#define static_assert		_Static_assert

#define countof(a)		(sizeof(a) / sizeof(*(a)))
#define endof(a)		((a) + countof(a))

typedef unsigned char		byte;
typedef unsigned long		uint32;
typedef unsigned long long	uint64;

enum
{
	MIE_MSIE		= 8,	// software
	MIE_MTIE		= 128,	// timer
	MIE_MEIE		= 2048,	// external

	MSTATUS_MIE		= 8,	// interrupt enable

	SIE_SSIE		= 2,	// software
	SIE_STIE		= 32,	// timer
	SIE_SEIE		= 512,	// external

	SIP_SSIP		= 2,

	SSTATUS_SIE		= 2,	// interrupt enable
	SSTATUS_SPIE		= 32,	// previous privilege mode interrupt enable
	SSTATUS_SPP		= 256,	// previous privilege mode (0=U, 1=S)
};

struct regs
{
	// x2/sp is last due to how uservec and userret save/restore it
	union
	{
		struct
		{
			uint64	x1,x3,x4,x5,x6,x7,x8,x9,x10,x11,x12,x13,x14,x15,x16,x17,x18,x19,x20,x21,x22,x23,x24,x25,x26,x27,x28,x29,x30,x31,x2;
		};
		struct
		{
			uint64	ra,gp,tp,t0,t1,t2,s0,s1,a0,a1,a2,a3,a4,a5,a6,a7,s2,s3,s4,s5,s6,s7,s8,s9,s10,s11,t3,t4,t5,t6,sp;
		};
	};
};

static_assert(offsetof(struct regs, ra) == offsetof(struct regs, x1));
static_assert(offsetof(struct regs, sp) == offsetof(struct regs, x2));
static_assert(offsetof(struct regs, a0) == offsetof(struct regs, x10));
static_assert(offsetof(struct regs, t6) == offsetof(struct regs, x31));

struct proc
{
	struct proc	*next;
	struct regs	regs;
	uint64		pc;
};

struct proc	procs[2], *P;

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
CSR(sepc)
CSR(sie)
CSR(sip)
CSR(sscratch)
CSR(sstatus)
CSR(stval)
CSR(stvec)

alignas(PAGESIZE) char sysstack[PAGESIZE];
alignas(PAGESIZE) char userstack[PAGESIZE];
alignas(PAGESIZE) char kernstacks[NCPU][PAGESIZE];
alignas(PAGESIZE) char machstacks[NCPU][PAGESIZE];

extern void
machvec(void);

extern void
kernvec(void);

extern void
uservec(void);

extern _Noreturn void
userret(struct regs *r, uint64 epc);

void *
memcpy(void *d, const void *s, size_t n)
{
	for (size_t i = 0; i < n; i++)
		((byte *)d)[i] = ((byte *)s)[i];
	return d;
}

void *
memset(void *d, int c, size_t n)
{
	for (size_t i = 0; i < n; i++)
		((byte *)d)[i] = c;
	return d;
}

static char *
hex(char b[static 32], uint64 v)
{
	char *p;

	p = &b[17];
	*--p = '\0';
	for(; p > b; v /= 16)
		*--p = "0123456789abcdef"[v & 15];

	return b;
}

static char *
dec(char b[static 32], uint64 v)
{
	char *p;

	p = b;
	do
	{
		*p++ = '0' + (v % 10);
		v /= 10;
	}
	while (v);
	*p = '\0';

	return b;
}

static void
vsnprintf(char *p, size_t n, const char *fmt, va_list ap)
{
	char	*pe, *s, b[32];

	if(n == 0)
		return;

	pe = &p[n-1];
	while(p < pe && *fmt)
	{
		if(*fmt != '%')
			goto copychar;
		switch(*++fmt)
		{
		case '\0':
			goto out;
		case 'd':
			s = dec(b, va_arg(ap, uint64));
			goto copystring;
		case 'p':
			s = hex(b, va_arg(ap, uint64));
			goto copystring;
		case 's':
			s = va_arg(ap, char *);
			goto copystring;
		copystring:
			while(p < pe && *s)
				*p++ = *s++;
			break;
		copychar:
		default:
			*p++ = *fmt;
		}
		fmt++;
	}
out:
	*p = '\0';
}

static void
snprintf(char *p, size_t n, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(p, n, fmt, ap);
	va_end(ap);
}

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
	while(*s)
		uartputc(*s++);
}

static void
vprintf(const char *fmt, va_list ap)
{
	char s[256];

	vsnprintf(s, sizeof(s), fmt, ap);
	print(s);
}

static void
printf(const char *fmt, ...)
{
	va_list ap;
	char s[256];

	va_start(ap, fmt);
	vsnprintf(s, sizeof(s), fmt, ap);
	va_end(ap);
	print(s);
}

static void
puts(const char *s)
{
	print(s);
	uartputc('\n');
}

_Noreturn void
panic(const char *fmt, ...)
{
	va_list ap;

	print("panic: ");
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	print("\n");

	for(;;);
}

static bool supervisormode(void)
{
	return SSTATUS_SPP & r_sstatus();
}

static _Noreturn void
switchto(struct proc *p)
{
	userret(&p->regs, p->pc);
}

// called from uservec with sp pointing inside userstack
_Noreturn void
usertrap(struct regs *r, uint64 pc)
{
	if(8 != r_scause())
		printf("usertrap sstatus=%p scause=%p stval=%p epc=%p\n", r_sstatus(), r_scause(), r_stval(), r_sepc());

	if(supervisormode())
		panic("usertrap: not a usermode trap");

	if(8 != r_scause())
		panic("usertrap: not a system call");

	P->regs = *r;
	P->pc = pc+4; // continue after ecall instruction
	P = P->next;

	uartputc('.' + P->regs.a0);
	w_stvec((uint64)kernvec);
	w_sstatus(SSTATUS_SIE | r_sstatus());
	asm("wfi":::"memory");
	w_sstatus(~SSTATUS_SIE & r_sstatus());
	w_stvec((uint64)uservec);

	switchto(P);
}

static _Noreturn void
userproc0(uint64 id)
{
	register uint64 a0 __asm__("a0") = id;
	for(;;)
		asm("ecall"::"r"(a0):"memory");
}

static void
newproc(struct proc *p, uint64 id)
{
	p->regs = (struct regs)
	{
		.a0 = id,
		.sp = (uint64)endof(userstack),
	};
	p->pc = (uint64)userproc0;
}

_Noreturn void
kernstart(uint64 hartid)
{
	static atomic_bool barrier = ATOMIC_FLAG_INIT;

	if(hartid == 0)
	{
		uartinit();
		atomic_store(&barrier, true);
	}
	else
	{
		while(!atomic_load(&barrier)); // TODO use IPI + wfi
	}

	if(hartid == 0)
	{
		procs[0].next = &procs[1];
		procs[1].next = &procs[0];
		newproc(&procs[0], 0);
		newproc(&procs[1], 1);
		P = &procs[0];

		w_sscratch((uint64)endof(sysstack) - sizeof(struct regs));
		w_stvec((uint64)uservec);
		uint64 v = r_sstatus();
		v &= ~SSTATUS_SPP;
		v |= SSTATUS_SPIE;
		w_sstatus(v);

		switchto(P);
	}

	w_sstatus(SSTATUS_SIE | r_sstatus());

	puts("ok!");
	for(;;)
		asm("wfi":::"memory");
}

// called by kernvec
void
kerntrap(void)
{
	printf("kerntrap sstatus=%p scause=%p stval=%p epc=%p\n", r_sstatus(), r_scause(), r_stval(), r_sepc());

	// Supervisor Previous Privilege bit should be set
	if(!supervisormode())
		panic("kerntrap: not a supervisor trap");

	// supervisor software interupt generated by machine mode timer?
	if(r_scause() == 0x8000000000000001ull)
	{
		w_sip(~SIP_SSIP & r_sip()); // acknowledge interrupt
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
	w_mscratch((uint64)&machstacks[hartid][PAGESIZE-30*8]);
	w_mtvec((uint64)machvec);
	w_stvec((uint64)kernvec);

	// arm machine mode timer
	CLINT_MTIMECMP[hartid] = *CLINT_MTIME + TIMER_INTERVAL;

	// set MPP (M Previous Privilege) to supervisor mode
	r = r_mstatus();
	r &= 0xFFFFFFFFFFFFE7FFull; // mask off MSTATUS_MPP bits
	r |= 0x0000000000000800ull; // MSTATUS_MPP_S
	w_mstatus(r);

	// turn off paging for the moment
	w_satp(0);

	// delegate exceptions to supervisor mode
	w_medeleg(0xFFFF);

	// delegate interrupts to supervisor mode
	w_mideleg(0xFFFF);

	// enable software+timer+external supervisor mode interrupts
	w_sie(SIE_SSIE | SIE_STIE | SIE_SEIE | r_sie());

	// set PMP (Physical Memory Protection) to something really big
	w_pmpaddr0(0x3FFFFFFFFFFFFFull);

	// PMPCFG0 = RWX + NAPOT + Locked
	w_pmpcfg0(15);

	// enable machine mode interrupts
	w_mstatus(MSTATUS_MIE | r_mstatus());
	w_mie(MIE_MTIE | r_mie());

	// set mret return address
	w_mepc((uint64)kernstart);

	// switch to supervisor mode
	register uint64 a0 __asm__("a0") = r_mhartid();
	asm("mret"::"r"(a0));

	__builtin_unreachable();
}

// called by machvec
void
machtrap(uint64 hartid)
{
	// rearm timer
	CLINT_MTIMECMP[hartid] += TIMER_INTERVAL;

	// raise supervisor interrupt to forward timer tick to kerntrap()
	if(supervisormode())
		w_sip(SIP_SSIP | r_sip());

	uartputc('+'+hartid);
}
