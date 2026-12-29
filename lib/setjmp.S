/* SPDX-License-Identifier: GPL-2.0-or-later */
	.text
	.globl	setjmp, longjmp
setjmp:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11
	sd	s\n, \n * 8(a0)
	fsd	fs\n, (\n + 14) * 8(a0)
	.endr
	sd	ra, 96(a0)
	sd	sp, 104(a0)
	li	a0, 0
	ret
longjmp:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11
	ld	s\n, \n * 8(a0)
	fld	fs\n, (\n + 14) * 8(a0)
	.endr
	ld	ra, 96(a0)
	ld	sp, 104(a0)
	seqz	a0, a1
	add	a0, a0, a1
	ret
	.section .note.GNU-stack, "", @progbits
