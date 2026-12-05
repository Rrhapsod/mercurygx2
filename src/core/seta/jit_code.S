/********************************************************************************
 * Copyright (C) 2026 Evoca
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; version 2.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program; if not, see <http://www.gnu.org/licenses/>.
 *******************************************************************************/

#define FUNC_START(x) .globl x; .type x,@function; x:
#define FUNC_END(x) .size x,.-x
.text
.balign 4


#ifdef MERCURYGX2_SETA_FASTPATH
/* Fast paths added for MercuryGX2 (GPL-2.0-only). Each one computes exactly
 * what the C routine it fronts computes and falls back to it otherwise.
 *
 * JIT_LOOKUP: r3 = SH2 PC -> r3 = block entry or _jit_GenBlock; HashGet's
 * index formula and seta_lookup's exact tag comparison, without the two calls.
 * A tag mismatch still calls HashGet. Clobbers r5-r9, CR0, LR on the miss. */
	.extern seta_tags
	.extern seta_table
	.extern seta_executable
#ifdef MERCURYGX2_SLAVE_CORE
	.extern seta_wgen
	.extern seta_wgen_cur
	.extern seta_spec_table
	.extern seta_spec_tags
	.extern seta_spec_miss
#endif
	.extern seta_ram_view
.macro JIT_LOOKUP
	rlwinm r5, r3, 9, 28, 29		//(pc >> 23) & 0xC
	rlwinm r6, r3, 12, 30, 30		//(pc >> 20) & 0x2
	or r5, r5, r6
	li r6, -0x700B					//low 16 bits 0x8FF5
	slw r6, r6, r5
	rlwinm r6, r6, 5, 11, 12		//((0x8FF5 << sector) << 5) & 0x180000
	rlwinm r7, r3, 31, 13, 31		//(pc >> 1) & 0x7FFFF
	or r7, r7, r6
	slwi r7, r7, 2
	lis r8, seta_tags@ha
	addi r8, r8, seta_tags@l
	lwzx r9, r8, r7
	cmplw r9, r3
	bne 1f
	lis r8, seta_table@ha
	addi r8, r8, seta_table@l
	lwzx r3, r8, r7
	b 2f
1:	bl HashGet
2:
.endm

/* seta_ram_pointer(.., write) for the two work RAM areas: r3 = address ->
 * r8 = bound host base, r7 = offset; with bios=1 (reads) also the BIOS ROM.
 * Anything else (other areas, an unbound view) goes to \slow with r3/r4 intact. Clobbers r5, r6, CR0. */
.macro JIT_RAM_BASE slow, bios=0, dev=9f
	srwi r5, r3, 29
	li r6, 0x23						//areas 0, 1 and 5
	srw r6, r6, r5
	andi. r6, r6, 1
	beq \slow
	rlwinm r6, r3, 0, 4, 31			//p = address & 0x0FFFFFFF
	rlwinm r7, r3, 0, 12, 31		//p & 0xFFFFF
	srwi r5, r6, 25
	cmplwi r5, 3					//0x06000000 <= p < 0x08000000
	lis r8, seta_ram_view@ha
	addi r8, r8, seta_ram_view@l
	beq 3f
	srwi r5, r6, 20
	cmplwi r5, 2					//0x00200000 <= p < 0x00300000
	addi r8, r8, 4
	beq 3f
.if \bios
	cmplwi r5, 0					//p < 0x00100000: BIOS ROM, reads only
	bne \dev
	addi r8, r8, 4
	rlwinm r7, r3, 0, 13, 31		//p & 0x7FFFF
.else
	b \dev
.endif
3:	lwz r8, 0(r8)
	cmplwi r8, 0
	beq \dev
.endm

#ifdef MERCURYGX2_SETA_LINKS
/* Aligned read in area 0/1/5 that no RAM view served: seta_slow_readN would
 * call device_readN, i.e. ctx->ReadXList[(a>>16)&0xFFF](ctx,a) when the
 * installed read is the nocache one (seta_core.c DEVICE_READ). Same test, read
 * live at every access; tail call so the handler returns to generated code.
 * \w = 0/4/8 for byte/word/long. Clobbers r4-r6, r9, r10, CTR, CR0. */
	.extern seta_route
.macro JIT_DEVICE w, slow
	lis r9, seta_route@ha
	addi r9, r9, seta_route@l
	lwz r10, 0(r9)					//ctx (0 outside seta_run)
	cmplwi r10, 0
	beq \slow
	lwz r6, (4+\w)(r9)				//&ctx->MappedMemoryReadX
	lwz r6, 0(r6)
	lwz r5, (16+\w)(r9)				//MappedMemoryReadXNocache
	cmplw r6, r5
	bne \slow
	lwz r6, (28+\w)(r9)				//ctx->ReadXList
	rlwinm r5, r3, 18, 18, 29		//((a >> 16) & 0xFFF) * 4
	lwzx r6, r6, r5
	lwz r5, 40(r9)					//direct_reads (statistics only)
	addi r5, r5, 1
	stw r5, 40(r9)
	mtctr r6
	mr r4, r3
	mr r3, r10
	bctr
.endm
#endif

/* seta_invalidate's first test for an aligned access: the 256-byte physical
 * page holds no compiled source. Otherwise \slow, which stores AND invalidates.
 * Clobbers r5, r6, r9, r10, CR0. */
.macro JIT_NOT_CODE slow
	rlwinm r5, r3, 9, 28, 29
	rlwinm r6, r3, 12, 30, 30
	or r5, r5, r6
	li r6, -0x700B
	slw r6, r6, r5
	rlwinm r6, r6, 6, 10, 11		//sector bits of physical(): 0x300000
	rlwinm r9, r3, 0, 12, 31
	or r9, r9, r6
#if defined(MERCURYGX2_SETA_CODE_MAP) && defined(MERCURYGX2_SETA_CODE_FINE)
	srwi r9, r9, 3					//8-byte source units (runtime.c SETA_CODE_FINE)
#elif defined(MERCURYGX2_SETA_CODE_MAP)
	srwi r9, r9, 5					//32-byte source units (runtime.c SETA_CODE_MAP)
#else
	srwi r9, r9, 8
#endif
	slwi r9, r9, 1
#ifdef MERCURYGX2_SLAVE_CORE
	lis r6, seta_executable@ha		//keeps r9 = 2*unit for the write mark
	addi r6, r6, seta_executable@l
	lhzx r10, r6, r9
	cmplwi r10, 0
#else
	lis r10, seta_executable@ha
	addi r10, r10, seta_executable@l
	lhzx r9, r10, r9
	cmplwi r9, 0
#endif
	bne \slow
.endm

#endif
	.extern _jit_GenBlock
	.extern HashGet
	.extern sh2_HandleInterrupt
	.extern HashClearRange

//r3 contains sh2 context and r4 the number of cycles to exectue
FUNC_START(sh2_DrcExec)
	stwu r1, -112(r1)
	mflr r0
	stw r0, 116(r1)
	mfcr r0
	stw r0, 24(r1)
	stmw r14, 32(r1)	//store host regs
	mr r31, r3						//move to sh2 context (r31)
	lwz r5, (25*4)(r31)  			//load cycles
	subf r5, r4, r5 				//subtract the cycles we need to run
	stw r5, (25*4)(r31)				//store cycles
	bl sh2_HandleInterrupt			//handle interrupts at the start
	//Load sh2 regs
	lwz r14, (0*4)(r31)
	lwz r15, (1*4)(r31)
	lwz r16, (2*4)(r31)
	lwz r17, (3*4)(r31)
	lwz r18, (4*4)(r31)
	lwz r19, (5*4)(r31)
	lwz r20, (6*4)(r31)
	lwz r21, (7*4)(r31)
	lwz r22, (8*4)(r31)
	lwz r23, (9*4)(r31)
	lwz r24, (10*4)(r31)
	lwz r25, (11*4)(r31)
	lwz r26, (12*4)(r31)
	lwz r27, (13*4)(r31)
	lwz r28, (14*4)(r31)
	lwz r29, (15*4)(r31)			//load R15 register
	lwz r30, (16*4)(r31)			//load SR register
	li r3, 0						//clear r3
	b jit_endblock_test
FUNC_END(sh2_DrcExec)


FUNC_START(jit_exit)
	//Store all the sh2 regs
	stw r14, (0*4)(r31)
	stw r15, (1*4)(r31)
	stw r16, (2*4)(r31)
	stw r17, (3*4)(r31)
	stw r18, (4*4)(r31)
	stw r19, (5*4)(r31)
	stw r20, (6*4)(r31)
	stw r21, (7*4)(r31)
	stw r22, (8*4)(r31)
	stw r23, (9*4)(r31)
	stw r24, (10*4)(r31)
	stw r25, (11*4)(r31)
	stw r26, (12*4)(r31)
	stw r27, (13*4)(r31)
	stw r28, (14*4)(r31)
	stw r29, (15*4)(r31)
	stw r30, (16*4)(r31) //SR
	//Load host regs and return to SH2Exec
	lwz r0, 24(r1)
	mtcrf 0x38, r0
	lwz r0, 116(r1)
	mtlr r0
	lmw r14, 32(r1)
	addi r1, r1, 112
	blr
FUNC_END(jit_exit)

//In r3 are the number cycles that are added to the sh2 cycles
FUNC_START(jit_endblock_test)
	//check if we need to exit because we finished cycles
	lwz r4, (25*4)(r31)  			//load cycles
	add. r4, r4, r3 				//update and check if cycles >= 0
	stw r4, (25*4)(r31)				//store cycles
	bc 0b00100, 0, jit_exit			//move to JIT exit if cycles >= 0
	lwz r3, (17*4)(r31)				//get the next block from PC
#ifdef MERCURYGX2_SETA_FASTPATH
	JIT_LOOKUP
#else
	bl HashGet
#endif
	mtctr r3						//Set block (could be _jit_GenBlock)
	lwz r3, (17*4)(r31)				//reload PC if block was not found
	//lwz r5, 0(r3)					//Get block address (could be _jit_GenBlock)
	bcctrl 0b10100, 1				//execute block (linked if _jit_GenBlock is called)
	mtctr r3
	bcctr 0b10100, 1				//execute block
FUNC_END(jit_endblock_test)


#ifdef MERCURYGX2_SETA_LDC_IRQ
	.extern seta_ldc_irq
//r3 number of cycles; the block ended after LDC ...,SR and stored the next PC.
//Accept a pending interrupt the new mask admits (seta_core.c), then continue
//as an unlinked block end. 104(r1) is a free word of sh2_DrcExec's frame.
FUNC_START(jit_ldc_endblock_test)
	stw r3, 104(r1)					//keep the block's cycles
	stw r29, (15*4)(r31)			//R15 and SR for the interrupt entry
	stw r30, (16*4)(r31)
	mr r3, r31
	bl seta_ldc_irq					//may push SR/PC, set SR/PC/R15
	lwz r29, (15*4)(r31)
	lwz r30, (16*4)(r31)
	lwz r3, 104(r1)
	b jit_endblock_test
FUNC_END(jit_ldc_endblock_test)
#endif

//r3 number of cycles, r4 destination block address
FUNC_START(jit_known_dest_endblock_test)
	//check if we need to exit because we finished cycles
	lwz r5, (25*4)(r31)				//load cycles
	add. r5, r5, r3 				//update and check if cycles >= 0
	stw r5, (25*4)(r31)				//store cycles
	bc 0b00100, 0, jit_exit			//move to JIT exit if cycles >= 0
	lwz r3, (17*4)(r31)
#ifdef MERCURYGX2_SETA_FASTPATH
	JIT_LOOKUP
#else
	bl HashGet                       // Exact virtual PC tag, including aliases.
#endif
	mtctr r3						//Set block (could be _jit_GenBlock)
	lwz r3, (17*4)(r31)				//load PC if we need to recompile block
	bcctrl 0b10100, 1				//execute block (linked if _jit_GenBlock is called)
	mtctr r3
	bcctr 0b10100, 1				//execute block
FUNC_END(jit_known_dest_endblock_test)

#ifdef MERCURYGX2_SETA_LINKS
/* End of a block whose next PC the compiler knew: r3 cycles, r4 = &table[i],
 * r5 = &tags[i] for that PC's index. Same result as the lookup in
 * jit_known_dest_endblock_test: the tag is compared with the PC actually
 * stored, a mismatch takes HashGet exactly as JIT_LOOKUP does. */
FUNC_START(jit_linked_endblock)
	lwz r6, (25*4)(r31)				//load cycles
	add. r6, r6, r3					//update and check if cycles >= 0
	stw r6, (25*4)(r31)				//store cycles
	bc 0b00100, 0, jit_exit			//move to JIT exit if cycles >= 0
	lwz r3, (17*4)(r31)				//PC
	lwz r9, 0(r5)
	cmplw r9, r3
	bne 1f
	lwz r6, 0(r4)					//block (could be _jit_GenBlock)
	mtctr r6
	bcctrl 0b10100, 1				//r3 = PC if _jit_GenBlock is called
	mtctr r3
	bcctr 0b10100, 1
1:	bl HashGet
	mtctr r3
	lwz r3, (17*4)(r31)
	bcctrl 0b10100, 1
	mtctr r3
	bcctr 0b10100, 1
FUNC_END(jit_linked_endblock)
#endif


#ifdef MERCURYGX2_SLAVE_CORE
/* Speculative slave (seta_core.c slave_spec.inc): the same entry, block-end
 * tests and lookup over seta_spec_table/seta_spec_tags. A missing block is
 * never compiled here (the worker is not on the codegen core): the table's
 * default entry and the tag-mismatch path call seta_spec_miss(pc), which
 * abandons the speculative slice (longjmp). */
.macro JIT_LOOKUP_SPEC
	rlwinm r5, r3, 9, 28, 29
	rlwinm r6, r3, 12, 30, 30
	or r5, r5, r6
	li r6, -0x700B
	slw r6, r6, r5
	rlwinm r6, r6, 5, 11, 12
	rlwinm r7, r3, 31, 13, 31
	or r7, r7, r6
	slwi r7, r7, 2
	lis r8, seta_spec_tags@ha
	addi r8, r8, seta_spec_tags@l
	lwzx r9, r8, r7
	cmplw r9, r3
	bne 1f
	lis r8, seta_spec_table@ha
	addi r8, r8, seta_spec_table@l
	lwzx r3, r8, r7
	b 2f
1:	bl seta_spec_miss
2:
.endm

/* The owner asked the running slice to stop (seta_spec_cancel, before it
 * rewrites the arena): leave through seta_spec_miss, which abandons it. */
	.extern seta_spec_cancel
.macro JIT_SPEC_CANCEL
	lis r9, seta_spec_cancel@ha
	lwz r9, seta_spec_cancel@l(r9)
	cmpwi r9, 0
	beq 1f
	lwz r3, (17*4)(r31)
	bl seta_spec_miss
1:
.endm

FUNC_START(sh2_DrcExec_spec)
	stwu r1, -112(r1)
	mflr r0
	stw r0, 116(r1)
	mfcr r0
	stw r0, 24(r1)
	stmw r14, 32(r1)
	mr r31, r3
	lwz r5, (25*4)(r31)
	subf r5, r4, r5
	stw r5, (25*4)(r31)
	lwz r14, (0*4)(r31)
	lwz r15, (1*4)(r31)
	lwz r16, (2*4)(r31)
	lwz r17, (3*4)(r31)
	lwz r18, (4*4)(r31)
	lwz r19, (5*4)(r31)
	lwz r20, (6*4)(r31)
	lwz r21, (7*4)(r31)
	lwz r22, (8*4)(r31)
	lwz r23, (9*4)(r31)
	lwz r24, (10*4)(r31)
	lwz r25, (11*4)(r31)
	lwz r26, (12*4)(r31)
	lwz r27, (13*4)(r31)
	lwz r28, (14*4)(r31)
	lwz r29, (15*4)(r31)
	lwz r30, (16*4)(r31)
	li r3, 0
	b jit_endblock_test_spec
FUNC_END(sh2_DrcExec_spec)

FUNC_START(jit_endblock_test_spec)
	lwz r4, (25*4)(r31)
	add. r4, r4, r3
	stw r4, (25*4)(r31)
	bc 0b00100, 0, jit_exit
	JIT_SPEC_CANCEL
	lwz r3, (17*4)(r31)
	JIT_LOOKUP_SPEC
	mtctr r3
	lwz r3, (17*4)(r31)
	bcctrl 0b10100, 1
	mtctr r3
	bcctr 0b10100, 1
FUNC_END(jit_endblock_test_spec)

FUNC_START(jit_known_dest_endblock_test_spec)
	lwz r5, (25*4)(r31)
	add. r5, r5, r3
	stw r5, (25*4)(r31)
	bc 0b00100, 0, jit_exit
	JIT_SPEC_CANCEL
	lwz r3, (17*4)(r31)
	JIT_LOOKUP_SPEC
	mtctr r3
	lwz r3, (17*4)(r31)
	bcctrl 0b10100, 1
	mtctr r3
	bcctr 0b10100, 1
FUNC_END(jit_known_dest_endblock_test_spec)

FUNC_START(jit_linked_endblock_spec)
	lwz r6, (25*4)(r31)
	add. r6, r6, r3
	stw r6, (25*4)(r31)
	bc 0b00100, 0, jit_exit
	JIT_SPEC_CANCEL
	lwz r3, (17*4)(r31)
	lwz r9, 0(r5)
	cmplw r9, r3
	bne 1f
	lwz r6, 0(r4)
	mtctr r6
	bcctrl 0b10100, 1
	mtctr r3
	bcctr 0b10100, 1
1:	bl seta_spec_miss
FUNC_END(jit_linked_endblock_spec)

/* setjmp/longjmp of the speculative slice, independent of the C library (the
 * Linux/PPC replay links these Wii U objects with glibc, whose jmp_buf is
 * larger than newlib's). Buffer of 240 bytes, 8-byte aligned: r1, LR, CR, r2,
 * r13, r14-r31, f14-f31. seta_spec_setjmp returns 0, then 1 via longjmp. */
FUNC_START(seta_spec_setjmp)
	mflr r0
	mfcr r12
	stw r1, 0(r3)
	stw r0, 4(r3)
	stw r12, 8(r3)
	stw r2, 12(r3)
	stw r13, 16(r3)
	stmw r14, 20(r3)
	stfd f14, 96(r3)
	stfd f15, 104(r3)
	stfd f16, 112(r3)
	stfd f17, 120(r3)
	stfd f18, 128(r3)
	stfd f19, 136(r3)
	stfd f20, 144(r3)
	stfd f21, 152(r3)
	stfd f22, 160(r3)
	stfd f23, 168(r3)
	stfd f24, 176(r3)
	stfd f25, 184(r3)
	stfd f26, 192(r3)
	stfd f27, 200(r3)
	stfd f28, 208(r3)
	stfd f29, 216(r3)
	stfd f30, 224(r3)
	stfd f31, 232(r3)
	li r3, 0
	blr
FUNC_END(seta_spec_setjmp)
FUNC_START(seta_spec_longjmp)
	lwz r1, 0(r3)
	lwz r0, 4(r3)
	lwz r12, 8(r3)
	lwz r2, 12(r3)
	lwz r13, 16(r3)
	mtlr r0
	mtcrf 0xff, r12
	lfd f14, 96(r3)
	lfd f15, 104(r3)
	lfd f16, 112(r3)
	lfd f17, 120(r3)
	lfd f18, 128(r3)
	lfd f19, 136(r3)
	lfd f20, 144(r3)
	lfd f21, 152(r3)
	lfd f22, 160(r3)
	lfd f23, 168(r3)
	lfd f24, 176(r3)
	lfd f25, 184(r3)
	lfd f26, 192(r3)
	lfd f27, 200(r3)
	lfd f28, 208(r3)
	lfd f29, 216(r3)
	lfd f30, 224(r3)
	lfd f31, 232(r3)
	lmw r14, 20(r3)
	li r3, 1
	blr
FUNC_END(seta_spec_longjmp)

#ifdef MERCURYGX2_SETA_LDC_IRQ
	.extern seta_ldc_irq_spec
FUNC_START(jit_ldc_endblock_test_spec)
	stw r3, 104(r1)
	stw r29, (15*4)(r31)
	stw r30, (16*4)(r31)
	mr r3, r31
	bl seta_ldc_irq_spec
	lwz r29, (15*4)(r31)
	lwz r30, (16*4)(r31)
	lwz r3, 104(r1)
	b jit_endblock_test_spec
FUNC_END(jit_ldc_endblock_test_spec)
#endif
#endif
//================================
//Implementation of DIV1/MACL/MACW
//================================

//Use r3 and r4 for rn and rm
FUNC_START(jit_div1)
	mtcrf	0x07, r30
	creqv	3, 31-9, 31-8	//(M == oldQ)
	bc	    0b00100, 3,	div1_skip_rm_neg // do not negate if false
	neg     r4, r4					//Rm = -Rm
div1_skip_rm_neg:
	mtcrf	0x80, r3			//Q = MSB(Rn)
	crxor   31-8, 0, 31-8		//Q ^= oldQ
	rlwimi  r30, r3, 1, 0, 30	// Rn = (Rn << 1) | T
	addc    r3, r30, r4			// Rn += Rm
	mcrxr   0					// Q ^= carry(Rn += Rm)
	creqv   31-8, 2, 31-8
	creqv   31, 31-8, 31-9		//T = (Q == M)
	mfcr    r5
	andi.	r30, r5, 0xFFF
	blr
FUNC_END(jit_div1)


//Use r3 and r4 for @rn and @rm
FUNC_START(jit_macl)
	lwz   r6, (21*4)(r31)  		// load mach
	mullw r5, r3, r4
	mulhw r4, r3, r4
	lwz   r7, (22*4)(r31)  		// load macl
	andi. r8, r30, 0x2			// check for S bit
	addc  r7, r7, r5
	bc 0b01100, 1, macl_saturate	//if S=1 then do saturation
	adde  r6, r6, r4
	stw   r6, (21*4)(r31)
	stw   r7, (22*4)(r31)
	blr
macl_saturate:
	extsh r4, r4
	extsh r6, r6
	srawi r3, r6, 31
	addeo r6, r6, r4
	bc 0b00100, 3, macl_end
	xori  r6, r3, 0xFFFF
	not   r7, r3
macl_end:
	stw   r6, (21*4)(r31)
	stw   r7, (22*4)(r31)
	blr

//	mullw r8, r3, r4			// calc low(rn*rm)
//	xor r9, r3, r4				// xor rn * rm and MSB for flipping saturation
//	srawi r9, r9, 31			// extend MSB
//	lwz r6, (22*4)(r31)  		// load macl
//	mulhw r7, r3, r4			// calc high(rn*rm)
//	addc r6, r6, r8				// result low macl + low(rn*rm)
//	mtcrf 0x01, r30		 		// is S set? move S to CR
//	lwz r5, (21*4)(r31)  		// load mach
//	adde r5, r5, r7				// result high macl + high(rn*rm)
//	addic. r8, r5, -0x8000		// add 0xFFFF8000_00000000 to result
//	crandc 0, 30, 0				// is S set and is it negative?
//	bc	0b00101, 0,	macl_skip_saturation // branch to end if false
//	xori r5, r9, 0x7FFF
//	not r6, r9
//macl_skip_saturation:
//	stw r5, (21*4)(r31)  		// store mach
//	stw r6, (22*4)(r31)  		// store macl
//	blr

FUNC_END(jit_macl)


//Use r3 and r4 for @rn and @rm
FUNC_START(jit_macw)
	mullw r3, r3, r4
	lwz r6, (22*4)(r31)  		//load macl
	lwz r7, (21*4)(r31)  		//load mach
	andi. r5, r30, 0x2			//Check for saturation (S bit)
	bc 0b01100, 1, macw_saturate
	srawi r4, r3, 31
	addc r6, r6, r3 			//TODO: Add lower, this can be optimized with addco
	adde r7, r7, r4
	stw r6, (22*4)(r31)  			//store macl
	stw r7, (21*4)(r31)  			//store mach
	blr
macw_saturate:
	addo r3, r6, r3
	mfxer r5
	rlwinm r5, r5, 2, 31, 31
	neg r5, r5
	andc r6, r3, r5
	srawi r3, r3, 31
	addis r3, r3, 0x8000
	and r3, r3, r5
	or r6, r6, r3
	ori r7, r5, 0x1
	stw r6, (22*4)(r31)  			//store macl
	stw r7, (21*4)(r31)  			//store mach
	blr
FUNC_END(jit_macw)


/*Common idle loop: found in Cotton-Boomerang, cotton 2, princess Crown, radiant silvergun
	C6F3 - mov.l @(0x3CC, gbr), r0 //TODO: CHECK THIS INSTRUCTION
	400b - jsr @r0
	0009 - nop
	C413 - mov.b @(0x13, gbr), r0
	4011 - cmp/pz r0
	89F9 - bt 0x60370D8
	 -> 000B rts
	 -> 0009 nop
*/
FUNC_START(jit_idle_loop0)

//C6F3 - mov.l @(0x3CC, gbr), r0
	lwz    r3, (19*4)(r31)     // load gbr+0x3CC
	addi   r3, r3, 0x3CC
	bl     sh2_Read32
	mr     r14, r3		       //store in r0

//400b - jsr @r0
//0009 - nop
	//TODO: check if it jumps to a 0x000B0009 (rts/nop)
	bl     sh2_GetPCAddr
	lwz    r3, 0(r3)		//get instructionpair
	lis    r4, 0x000B
	ori    r4, r4, 0x0009
	cmp    cr0, r3, r4
	bc     0b01100, 2, no_jsr	//if true (equal) then skip the jsr instruction
	lwz    r3, (17*4)(r31)		//Do JSR (should be +6 for pr)
	addi   r3, r3, 6
	stw    r3, (18*4)(r31)
	stw    r14, (17*4)(r31)
	li     r3, 4
	b      jit_endblock_test

//C413 - mov.b @(0x13, gbr), r0
no_jsr:
	lwz    r3, (19*4)(r31)     // load gbr+0x13
	addi   r3, r3, 0x13
	bl     sh2_Read8
	extsb  r14, r3		       //store in r0

//4011 - cmp/pz r0
	rlwimi r30, r14, 1, 31, 31 //Store MSB in T
	xori   r30, r30, 1			//negate T

//89F9 - bt to begining of block
	andi.  r4, r30, 0x0001
	bc     0b00100, 2, skip_idle0
	lwz    r3, (17*4)(r31)		//Update PC (should be 12 from current pc)
	addi   r3, r3, 12
	stw    r3, (17*4)(r31)
	li     r3, 11		        //Update cycles (should be 8 + 3 from rts/nop)
	b      jit_endblock_test
skip_idle0:
	//no need to update pc since it's a loop
	addi   r4, 0, 0				//Set cycles to zero and exit
	stw    r4, (25*4)(r31)
	b      jit_exit
FUNC_END(jit_idle_loop0)

.section .note.GNU-stack,"",@progbits

#ifdef MERCURYGX2_SETA_FASTPATH
.text
.balign 4
FUNC_START(sh2_Read8)
#ifdef MERCURYGX2_SETA_LINKS
	JIT_RAM_BASE 9f, 1, 8f
#else
	JIT_RAM_BASE 9f, 1
#endif
	lbzx r3, r8, r7
	blr
#ifdef MERCURYGX2_SETA_LINKS
8:	JIT_DEVICE 0, 9f
#endif
9:	b seta_slow_read8
FUNC_END(sh2_Read8)

FUNC_START(sh2_Read16)
	andi. r0, r3, 1
	bne 9f
#ifdef MERCURYGX2_SETA_LINKS
	JIT_RAM_BASE 9f, 1, 8f
#else
	JIT_RAM_BASE 9f, 1
#endif
	lhzx r3, r8, r7
	blr
#ifdef MERCURYGX2_SETA_LINKS
8:	JIT_DEVICE 4, 9f
#endif
9:	b seta_slow_read16
FUNC_END(sh2_Read16)

FUNC_START(sh2_Read32)
	andi. r0, r3, 3
	bne 9f
#ifdef MERCURYGX2_SETA_LINKS
	JIT_RAM_BASE 9f, 1, 8f
#else
	JIT_RAM_BASE 9f, 1
#endif
	lwzx r3, r8, r7
	blr
#ifdef MERCURYGX2_SETA_LINKS
8:	JIT_DEVICE 8, 9f
#endif
9:	b seta_slow_read32
FUNC_END(sh2_Read32)

#ifdef MERCURYGX2_SETA_RAM_WAITS
/* 98: the SH-2 cache is write-through, so every store to work RAM waits for
 * the bus (Mednafen's SH7095 bus timing: +2 cycles high work RAM, +7 low work
 * RAM). Charged to the running context's cycles (sh_ctx, set by seta_run);
 * r3 = the stored address. Clobbers r5, r6, r10, CR0. */
	.extern sh_ctx
.macro JIT_RAM_WAIT
	lis r6, sh_ctx@ha
	lwz r6, sh_ctx@l(r6)
	cmplwi r6, 0
	beq 8f
	rlwinm r5, r3, 7, 29, 31		//(address >> 25) & 7: 3 = high work RAM
	cmplwi r5, 3
	li r5, 7
	bne 7f
	li r5, 2
7:	lwz r10, 100(r6)				//SH2.cycles
	add r10, r10, r5
	stw r10, 100(r6)
8:
.endm
#else
.macro JIT_RAM_WAIT
.endm
#endif

FUNC_START(sh2_Write8)
	JIT_RAM_BASE 9f
	JIT_NOT_CODE 9f
	stbx r4, r8, r7
#ifdef MERCURYGX2_SLAVE_CORE
	srwi r9, r9, 1					//unit index (JIT_NOT_CODE left it doubled)
	lis r10, seta_wgen_cur@ha
	lbz r10, seta_wgen_cur@l(r10)
	lis r11, seta_wgen@ha
	addi r11, r11, seta_wgen@l
	stbx r10, r11, r9				//write generation of the unit (slave_spec.inc)
#endif
	JIT_RAM_WAIT
	blr
9:	b seta_slow_write8
FUNC_END(sh2_Write8)

FUNC_START(sh2_Write16)
	andi. r0, r3, 1
	bne 9f
	JIT_RAM_BASE 9f
	JIT_NOT_CODE 9f
	sthx r4, r8, r7
#ifdef MERCURYGX2_SLAVE_CORE
	srwi r9, r9, 1					//unit index (JIT_NOT_CODE left it doubled)
	lis r10, seta_wgen_cur@ha
	lbz r10, seta_wgen_cur@l(r10)
	lis r11, seta_wgen@ha
	addi r11, r11, seta_wgen@l
	stbx r10, r11, r9				//write generation of the unit (slave_spec.inc)
#endif
	JIT_RAM_WAIT
	blr
9:	b seta_slow_write16
FUNC_END(sh2_Write16)

FUNC_START(sh2_Write32)
	andi. r0, r3, 3
	bne 9f
	JIT_RAM_BASE 9f
	JIT_NOT_CODE 9f
	stwx r4, r8, r7
#ifdef MERCURYGX2_SLAVE_CORE
	srwi r9, r9, 1					//unit index (JIT_NOT_CODE left it doubled)
	lis r10, seta_wgen_cur@ha
	lbz r10, seta_wgen_cur@l(r10)
	lis r11, seta_wgen@ha
	addi r11, r11, seta_wgen@l
	stbx r10, r11, r9				//write generation of the unit (slave_spec.inc)
#endif
	JIT_RAM_WAIT
	blr
9:	b seta_slow_write32
FUNC_END(sh2_Write32)
#endif
