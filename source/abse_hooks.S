/* abse_hooks.S -- the way back into a hooked function of the game's
 * (abse_guest.c): its first two instructions, which the hook's jump took
 * the place of, then on into the rest of it (lib+0xf6de0). MIT. */
	.syntax unified
	.arm
	.text
	.global abse_setusername_orig
	.type abse_setusername_orig, %function
abse_setusername_orig:
	push	{r4, r5, r6, r7, r8, r9, r10, r11, lr}	@ e92d4ff0
	sub	sp, sp, #0x284				@ e24ddfa1
	ldr	ip, 1f
	ldr	pc, [ip]
1:	.word	abse_setusername_cont
	.size abse_setusername_orig, . - abse_setusername_orig
