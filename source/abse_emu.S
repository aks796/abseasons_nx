/* abse_emu.S -- EMULATOR ONLY (Ryujinx 1.1.1098; never runs on a Switch).
 *
 * Ryujinx's A32 decoder has no VQDMULH / VQRDMULH by scalar, which the
 * engine's statically linked image decoders use (158 sites in Seasons'
 * library; the boot's first splash reaches one). abse_loader.c points each
 * at a small stub of its own that calls here with the instruction word: the
 * whole NEON register file, the flags and FPSCR are saved, abse_emu_neon()
 * (abse_loader.c) works the instruction out on the saved registers, and
 * everything is put back. MIT. */
	.syntax unified
	.arm
	.fpu neon
	.text
	.global abse_emu_neon_call
	.type abse_emu_neon_call, %function
@ in: r0 = the instruction word; r1-r3, r12 and lr were saved by the caller's
@ stub (which restores them), lr = the stub's return point
abse_emu_neon_call:
	push	{r4, r5, r6, lr}
	mrs	r4, apsr
	vmrs	r5, fpscr
	vpush	{d0-d15}
	vpush	{d16-d31}
	mov	r1, r0
	mov	r0, sp			@ d16..d31, then d0..d15
	mov	r6, sp
	bic	sp, sp, #7
	bl	abse_emu_neon
	mov	sp, r6
	vpop	{d16-d31}
	vpop	{d0-d15}
	vmsr	fpscr, r5
	msr	APSR_nzcvq, r4
	pop	{r4, r5, r6, pc}
	.size abse_emu_neon_call, . - abse_emu_neon_call
