/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Linux "Image" header (so U-Boot's booti can start us), trap entry, user mode switch. */
#define FRAME 288	/* struct frame in kernel.h: 31 regs + sepc, sstatus, scause, stval */

	.section .head, "ax"
	.globl _start
_start:
	.option push
	.option norvc
	j	start
	.word	0
	.option pop
	.dword	0x200000		/* text offset from the start of RAM */
	.dword	_end - _start		/* memory size, including bss and stack */
	.dword	0
	.word	2			/* header version 0.2 */
	.word	0
	.dword	0
	.ascii	"RISCV\0\0\0"
	.ascii	"RSC\x05"
	.word	0

/* From booti: a0 = hart id, a1 = device tree, paging off, S-mode */
start:
	csrw	sie, zero
	csrci	sstatus, 2
	csrw	satp, zero
	la	sp, __stack_top
	la	t0, __bss
	la	t1, __stack_top
1:	sd	zero, 0(t0)
	addi	t0, t0, 8
	bltu	t0, t1, 1b
	la	t0, trap_entry
	csrw	stvec, t0
	csrw	sscratch, zero
	li	t0, 0x6000		/* FPU on, for the programs */
	csrs	sstatus, t0
	call	kmain
2:	wfi
	j	2b

/* sscratch = kernel stack while a program runs in U-mode, 0 while in the kernel */
	.text
	.balign 4
trap_entry:
	csrrw	sp, sscratch, sp
	bnez	sp, 1f
	csrr	sp, sscratch
1:	addi	sp, sp, -FRAME
	sd	x1, 0(sp)
	.irp	n, 3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	sd	x\n, (\n - 1) * 8(sp)
	.endr
	csrr	t0, sscratch
	sd	t0, 8(sp)
	csrw	sscratch, zero
	csrr	t0, sepc
	sd	t0, 248(sp)
	csrr	t0, sstatus
	sd	t0, 256(sp)
	csrr	t0, scause
	sd	t0, 264(sp)
	csrr	t0, stval
	sd	t0, 272(sp)
	mv	a0, sp
	call	trap
	csrci	sstatus, 2
	ld	t0, 248(sp)
	csrw	sepc, t0
	ld	t0, 256(sp)
	csrw	sstatus, t0
	andi	t0, t0, 0x100		/* SPP: did we come from S-mode? */
	bnez	t0, 2f
	addi	t0, sp, FRAME
	csrw	sscratch, t0
2:	ld	x1, 0(sp)
	.irp	n, 3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	ld	x\n, (\n - 1) * 8(sp)
	.endr
	ld	sp, 8(sp)
	sret

/*
 * void user_run(entry, user_sp, psp): run a program in U-mode until user_exit(). Can nest: the
 * callee-saved registers, floating point too, belong to the parent program.
 */
	.option	push
	.option	arch, +d
	.globl user_run
user_run:
	addi	sp, sp, -224
	sd	ra, 0(sp)
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11
	sd	s\n, (\n + 1) * 8(sp)
	fsd	fs\n, (\n + 14) * 8(sp)
	.endr
	frcsr	t0
	sd	t0, 208(sp)
	la	t0, saved_sp
	ld	t1, 0(t0)
	sd	t1, 104(sp)
	sd	sp, 0(t0)
	csrci	sstatus, 2
	csrw	sscratch, sp
	csrw	sepc, a0
	li	t0, 0x100
	csrc	sstatus, t0		/* return to U-mode ... */
	li	t0, 0x20
	csrs	sstatus, t0		/* ... with interrupts on */
	fscsr	zero
	fence.i
	mv	sp, a1
	mv	a0, a2
	la	ra, user_return
	sret
/* a handler of a program (INT 23h) returns to this, still in U-mode */
	.globl user_return
user_return:
	li	a7, 0x123
	ecall

	.globl user_exit
user_exit:
	csrci	sstatus, 2
	csrw	sscratch, zero
	la	t0, saved_sp
	ld	sp, 0(t0)
	ld	t1, 104(sp)
	sd	t1, 0(t0)
	ld	t0, 208(sp)
	fscsr	t0
	ld	ra, 0(sp)
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11
	ld	s\n, (\n + 1) * 8(sp)
	fld	fs\n, (\n + 14) * 8(sp)
	.endr
	addi	sp, sp, 224
	ret
	.option	pop

/* setjmp and longjmp, for restarting an INT 21h call */
	.globl save_point, jump_back
save_point:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11
	sd	s\n, \n * 8(a0)
	.endr
	sd	ra, 96(a0)
	sd	sp, 104(a0)
	li	a0, 0
	ret
jump_back:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11
	ld	s\n, \n * 8(a0)
	.endr
	ld	ra, 96(a0)
	ld	sp, 104(a0)
	li	a0, 1
	ret

	.bss
	.balign 8
saved_sp: .dword 0
