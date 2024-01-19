ENTRY(start)

SECTIONS
{
	. = 2<<30;	/* 2 GiB */

	.text :
	{
		*(.text .text.*);
	}

	. = ALIGN(4096);

	.rodata :
	{
		*(.srodata .srodata.*);
		*(.rodata .rodata.*);
	}

	. = ALIGN(4096);

	.data :
	{
		*(.sdata .sdata.*);
		*(.data .data.*);
	}

	. = ALIGN(4096);

	.bss :
	{
		*(.sbss .sbss.*);
		*(.bss .bss.*);
	}

	. = ALIGN(4096);

	PROVIDE(end = .);
}
