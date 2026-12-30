OUTPUT_ARCH(riscv)
ENTRY(_start)
SECTIONS
{
	. = KERNEL_BASE;	/* kernel/<board>/board.mk */
	.text : { KEEP(*(.head)) *(.text .text.*) }
	.rodata : ALIGN(16) { *(.rodata .rodata.* .srodata .srodata.*) }
	.data : ALIGN(16) { *(.data .data.* .sdata .sdata.*) }
	. = ALIGN(16);
	_edata = .;
	.bss (NOLOAD) : { __bss = .; *(.bss .bss.* .sbss .sbss.* COMMON) . = ALIGN(16); }
	.stack (NOLOAD) : { . += 0x10000; __stack_top = .; }
	_end = .;
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.riscv.attributes) }
}
