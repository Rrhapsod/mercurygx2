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

#include "runtime.h"
#include "emit_ppc.inc"
#include "sh2.h"
#include "compiler.h"


#include <malloc.h>
#include <stdlib.h>
#include <string.h>


extern void jit_exit();
extern void jit_export_regs();
extern void jit_endblock_test();
extern void jit_known_dest_endblock_test();
extern void jit_div1();
extern void jit_macl();
extern void jit_macw();
extern void jit_idle_loop0();
#define MAX_BLOCK_INST	1024			/* NOTE: change this value eventually */
#define BLOCK_ARR_SIZE	(4*1024*1024)/2		//TODO:x16?
#include "arena_size.h"
#define DRC_CODE_SIZE	SETA_ARENA_WORDS	/* 4Mb of instructions (16 MiB: SETA_ARENA16) */

/*Instruction metadata
 * we can get an instruction and store its metadata with information
 * useful for future optimizations:
 * like [T bit used in the future (1bit)][Opcode decodification (8 bits)][is delay slot (1bit)][store regs used (2 bits)][used regs (1 bit)]
 * (more can be added later)*/

//Define all instruction flag codes to store metadata
#define IFC_T_USED				(0x0100)				/* If the T bit generated is used by any subsequent instruction */
#define IFC_ILGL_BRANCH			(0x0200)				/* Instruction is a branch in a delay slot (which is illegal slot) */
#define IFC_IS_DELAY			(0x0400)				/* Instruction is a delay slot instruction */
#define IFC_RLS(rls)			((rls) << 12)			/* If RN needs to be stored */
#define IFC_RLS_GET(ifc)		(((ifc) >> 12) & 0xF)	/* If RN needs to be stored */

enum RegisterLoadStoreCode {
	RLS_NONE,
	RLS_L0,		/* R0 needs to be loaded */
	RLS_L15,	/* R15 needs to be loaded */
	RLS_LN,		/* Rn needs to be loaded */
	RLS_LNM,	/* Rn and Rm need to be loaded */
	RLS_LM0,	/* Rm and R0 need to be loaded */
	RLS_LNM0,	/* Rn, Rm and R0 need to be loaded */
	RLS_LM_S0,	/* Rm needs to be loaded and R0 is stored (and loaded) */
	RLS_LM_SN,	/* Rm needs to be loaded and Rn is stored (and loaded) */
	RLS_LM0_SN,	/* Rm and R0 need to be loaded and Rn is stored (and loaded) */
	RLS_S0,		/* R0 needs to be stored (and loaded) */
	RLS_S15,	/* R15 needs to be stored (and loaded) */
	RLS_SN,		/* Rn needs to be stored (and loaded) */
	RLS_SNM,	/* Rn and Rm need to be stored (and loaded) */
};


enum InstFlagCode {
	IFC_ILLEGAL,
	//Algebraic/Logical
	IFC_ADD,   IFC_ADDI,   IFC_ADDC,  IFC_ADDV,
	IFC_SUB,   IFC_SUBC,   IFC_SUBV,  IFC_AND,
	IFC_ANDI,  IFC_ANDM,   IFC_OR,    IFC_ORI,
	IFC_ORM,   IFC_XOR,    IFC_XORI,  IFC_XORM,
	IFC_ROTCL, IFC_ROTCR,  IFC_ROTL,  IFC_ROTR,
	IFC_SHAL,  IFC_SHAR,   IFC_SHLL,  IFC_SHLL2,
	IFC_SHLL8, IFC_SHLL16, IFC_SHLR,  IFC_SHLR2,
	IFC_SHLR8, IFC_SHLR16, IFC_NOT,   IFC_NEG,
	IFC_NEGC,  IFC_DT,     IFC_EXTSB, IFC_EXTSW,
	IFC_EXTUB, IFC_EXTUW,
	//Mult and Division
	IFC_DIV0S, IFC_DIV0U,  IFC_DIV1,  IFC_DMULS,
	IFC_DMULU, IFC_MACL,   IFC_MACW,  IFC_MULL,
	IFC_MULS,  IFC_MULU,
	//Set and Clear
	IFC_CLRMAC, IFC_CLRT, IFC_SETT,
	//Compare
	IFC_CMPEQ, IFC_CMPGE, IFC_CMPGT,  IFC_CMPHI,
	IFC_CMPHS, IFC_CMPPL, IFC_CMPPZ,  IFC_CMPSTR,
	IFC_CMPIM,
	//Load and Store
	IFC_LDCSR,   IFC_LDCGBR,   IFC_LDCVBR,   IFC_LDCMSR,
	IFC_LDCMGBR, IFC_LDCMVBR,  IFC_LDSMACH,  IFC_LDSMACL,
	IFC_LDSPR,   IFC_LDSMMACH, IFC_LDSMMACL, IFC_LDSMPR,
	IFC_STCSR,   IFC_STCGBR,   IFC_STCVBR,   IFC_STCMSR,
	IFC_STCMGBR, IFC_STCMVBR,  IFC_STSMACH,  IFC_STSMACL,
	IFC_STSPR,   IFC_STSMMACH, IFC_STSMMACL, IFC_STSMPR,
	//Move Data
	IFC_MOV,    IFC_MOVBS,  IFC_MOVWS,  IFC_MOVLS,
	IFC_MOVBL,  IFC_MOVWL,  IFC_MOVLL,  IFC_MOVBM,
	IFC_MOVWM,  IFC_MOVLM,  IFC_MOVBP,  IFC_MOVWP,
	IFC_MOVLP,  IFC_MOVBS0, IFC_MOVWS0, IFC_MOVLS0,
	IFC_MOVBL0, IFC_MOVWL0, IFC_MOVLL0, IFC_MOVI,
	IFC_MOVWI,  IFC_MOVLI,  IFC_MOVBLG, IFC_MOVWLG,
	IFC_MOVLLG, IFC_MOVBSG, IFC_MOVWSG, IFC_MOVLSG,
	IFC_MOVBS4, IFC_MOVWS4, IFC_MOVLS4, IFC_MOVBL4,
	IFC_MOVWL4, IFC_MOVLL4, IFC_MOVA,   IFC_MOVT,
	//Branch and Jumps
	IFC_BF,  IFC_BFS,  IFC_BRA, IFC_BRAF,
	IFC_BSR, IFC_BSRF, IFC_BT,  IFC_BTS,
	IFC_JMP, IFC_JSR,  IFC_RTE, IFC_RTS,
	//Other
	IFC_NOP,  IFC_SLEEP, IFC_SWAPB, IFC_SWAPW,
	IFC_TAS,  IFC_TRAPA, IFC_TST,   IFC_TSTI,
	IFC_TSTM, IFC_XTRCT
};

typedef u32 (*DrcCode)(void *shctx);
void drc_MarkCodePage(u32 addr);
extern SH2 *sh_ctx;

u32 *drc_code;
u32 *drc_blocks;
u32 ifc_array[4*1024] ATTRIBUTE_ALIGN(32);	//8k instructions

u32 drc_code_pos = 0;
#ifdef MERCURYGX2_SETA_REUSE
#ifdef MERCURYGX2_SLAVE_CORE
#error SETA_REUSE does not cover the speculative slave code region
#endif
/* MercuryGX2 (round 107): arena space for self-modifying code. Burning
 * Rangers rewrites instructions inside six small blocks ~100 times a frame;
 * each recompile appended its code, the arena filled every ~30 frames and
 * HashClearAll threw the whole working set away. A block index that was
 * invalidated once gets, at its next compile, a region sized for the worst
 * case of its instruction count; when that block is invalidated the region
 * becomes free for the same index, and later compiles of the index that fit
 * are emitted there instead of at the end of the arena. Only an index
 * reuses its own region. _jit_GenBlock runs from the dispatcher only (no
 * generated code is active then), so the old code is never executing when
 * it is overwritten; the region is published (copied, cache-flushed) as any
 * new block. Entries are direct-mapped; a collision only loses the reuse. */
#define SETA_REUSE_SLOTS 4096
static struct {u32 indx,pos,cap,state;} seta_reuse[SETA_REUSE_SLOTS]; /* state 0 none, 1 invalidated without region, 2 region in use, 3 region free */
u32 seta_reuse_hits,seta_reuse_slack,seta_reuse_overflow;
static unsigned reuse_slot(u32 indx) {return (indx*2654435761u)>>20;}
void seta_reuse_release(u32 indx) {
	const unsigned k=reuse_slot(indx);
	if (seta_reuse[k].indx==indx && seta_reuse[k].state>=2) seta_reuse[k].state=3;
	else if (seta_reuse[k].state!=2 || seta_reuse[k].indx==indx) {seta_reuse[k].indx=indx;seta_reuse[k].state=1;} /* a region in use by another index is kept */
}
static void seta_reuse_clear(void) {for (unsigned k=0;k<SETA_REUSE_SLOTS;++k) seta_reuse[k].state=0;}
#endif
#ifdef MERCURYGX2_SETA_VERSIONS
#ifndef MERCURYGX2_SETA_REUSE
#error SETA_VERSIONS extends SETA_REUSE
#endif
#ifdef MERCURYGX2_SETA_DCACHE
#error SETA_VERSIONS: the instruction-fetch hook depends on seta_ifetch_on at compile time
#endif
/* MercuryGX2 (round 108): compiled versions of rewritten blocks. Burning
 * Rangers patches the same instructions of six blocks back and forth about
 * 130 times a frame; SETA_REUSE kept the arena from filling, but every
 * rewrite still cost a compile and a publish (two codegen mode switches),
 * ~1.6 ms a frame on the console. An index that was invalidated keeps up to
 * four compiled versions, each with a copy of the SH-2 words it was compiled
 * from. When the index is looked up again and the words in memory equal a
 * version's, that version is installed without compiling. The generated
 * code depends only on the block's words and address: literals are read on
 * execution, blocks reach each other through the table, and the compile-time
 * switches (LDC end, linking) are fixed for the session. A version's region
 * is overwritten only when it is chosen as the victim of a new compile, and
 * the region it replaces is never installed then (its index is being
 * compiled). Direct-mapped by index; an owner recently used is not evicted,
 * and a slot lost only means compiling as before. HashClearAll clears all. */
#define SETA_VER_SLOTS 1024
#define SETA_VER_N 4
#define SETA_VER_WORDS 64
struct seta_version {u32 pos,cap,blk,addr,count;u16 w[SETA_VER_WORDS];};
static struct {u32 indx,own,used,victim,stamp;struct seta_version v[SETA_VER_N];} seta_ver[SETA_VER_SLOTS];
u32 seta_ver_hits,seta_ver_stores,seta_ver_clock;
static unsigned ver_slot(u32 indx) {return (indx*2654435761u)>>22;}
/* runtime.c: the block at indx was invalidated. */
void seta_ver_release(u32 indx) {
	const unsigned k=ver_slot(indx);
	if (seta_ver[k].own && seta_ver[k].indx==indx) return;
	if (seta_ver[k].own && seta_ver[k].used && seta_ver_clock-seta_ver[k].stamp<65536u) return; /* in use by another index */
	seta_ver[k].own=1;seta_ver[k].indx=indx;seta_ver[k].used=0;seta_ver[k].victim=0;seta_ver[k].stamp=seta_ver_clock;
}
static void seta_ver_clear(void) {for (unsigned k=0;k<SETA_VER_SLOTS;++k) seta_ver[k].own=0;}
#endif
static unsigned seta_linear;
#ifdef MERCURYGX2_SETA_LDC_IRQ
/* MercuryGX2: LDC Rm,SR and LDC.L @Rm+,SR (outside a delay slot) end the
 * block, which leaves through jit_ldc_endblock_test: a pending interrupt the
 * new mask admits is taken at that instruction boundary. Slices only end at
 * block boundaries, so a mask opened for one instruction inside a block
 * (Marvel Super Heroes vs. Street Fighter, 0601BA8A: ldc r1,sr; nop;
 * ldc r2,sr) was never seen and the game waited for its interrupt forever. */
static unsigned seta_ldc;
extern unsigned seta_ldc_enabled;	/* seta_core.c, selected while no core is open */
extern void jit_ldc_endblock_test();
#define SETA_LDC_END if (seta_ldc_enabled && bstate == BSTATE_CONT) {bstate = BSTATE_END; seta_linear = 1; seta_ldc = 1;}
#else
#define SETA_LDC_END
#endif
#ifdef MERCURYGX2_SETA_CYCLES
/* MercuryGX2: instruction costs as the SH-2 manual and the Yabause
 * interpreter count them (TRAPA 8, TAS.B 4, MAC.L/MAC.W 3). Upstream adds
 * these on top of the per-instruction cycle and gave 9, 5 and 2. */
#define SETA_CYC_TRAPA 7
#define SETA_CYC_TAS 3
#define SETA_CYC_MAC 2
#else
#define SETA_CYC_TRAPA 8
#define SETA_CYC_TAS 4
#define SETA_CYC_MAC 1
#endif
u32 _uses_t = 1;			//T bit check must not allways be done
u32 _jit_opcode = 0;
u32 rn = 0;
u32 rm = 0;

//Addr 060FFC48 -> 260EF3C4 -> 260EF3D0
//Addr 060FFC48 -> 260EF3C4 -> 260EF3CC
#define MAX_PREV 1024
const u32 pc_breakpoint = 0x06068880;
u32 pc_prev_unreached = 0;
u32 pc_breakpoint_val = 0;
u32 pc_prev_pos = 0;
u32 pc_prev[MAX_PREV];

u32 HashGet(u32 key);

#define PPCE_LOAD(rA, name)		PPCC_LWZ(rA, GP_CTX, offsetof(SH2, name))
#define PPCE_SAVE(rA, name)		PPCC_STW(rA, GP_CTX, offsetof(SH2, name))

#ifdef MERCURYGX2_SLAVE_CORE
/* MercuryGX2 (GPL-2.0-only): blocks for the speculative slave
 * (seta_core.c). While seta_spec_compile is set, _jit_GenBlock emits the same
 * block (same boundaries, cycles and register code) with every memory access
 * through the speculative helpers and every block end through the *_spec
 * dispatchers, over seta_spec_table/seta_spec_tags, in its own code region. */
int seta_spec_compile;
extern u32 seta_spec_table[],seta_spec_tags[];
extern u32 seta_spec_read8(u32),seta_spec_read16(u32),seta_spec_read32(u32);
extern void seta_spec_write8(u32,u32),seta_spec_write16(u32,u32),seta_spec_write32(u32,u32);
extern void jit_endblock_test_spec(),jit_known_dest_endblock_test_spec(),jit_linked_endblock_spec(),jit_ldc_endblock_test_spec();
#define SETA_SPEC(spec,normal) (seta_spec_compile?(uintptr_t)(spec):(uintptr_t)(normal))
#define SETA_W8 SETA_SPEC(seta_spec_write8,sh2_Write8)
#define SETA_W16 SETA_SPEC(seta_spec_write16,sh2_Write16)
#define SETA_W32 SETA_SPEC(seta_spec_write32,sh2_Write32)
#define SETA_END_TEST SETA_SPEC(jit_endblock_test_spec,jit_endblock_test)
#define SETA_LDC_TEST SETA_SPEC(jit_ldc_endblock_test_spec,jit_ldc_endblock_test)
/* Code regions of the arena (words): master blocks below, speculative ones
 * above, the veneers in the last 512 bytes. */
#define SETA_SPEC_WORDS (128*1024)
#define SETA_MASTER_WORDS (DRC_CODE_SIZE-SETA_SPEC_WORDS)
static u32 spec_code_pos=SETA_MASTER_WORDS;
extern void seta_spec_reset(void);
#else
#define SETA_W8 sh2_Write8
#define SETA_W16 sh2_Write16
#define SETA_W32 sh2_Write32
#define SETA_END_TEST jit_endblock_test
#define SETA_LDC_TEST jit_ldc_endblock_test
#endif
#ifdef MERCURYGX2_SETA_LINKS
/* MercuryGX2 (GPL-2.0-only). Same results as the calls they replace:
 * - reads: address in r3 -> value in r3. Plain work RAM straight from the
 *   seta_read_base page table, anything else (misaligned, BIOS, devices, an
 *   unbound view) through the unchanged sh2_ReadN entry. Uses only r5, r6 and
 *   CR0, all of which that call clobbers too.
 * - known next PC: the end-of-block test also receives that index's tag
 *   address (r5), so it does not recompute the index from the stored PC. */
#include "fastpath.h"
extern void jit_linked_endblock();
extern u32 seta_tags[];
static u32 *seta_emit_read(u32 *icache_ptr,unsigned bytes) {
#ifdef MERCURYGX2_SLAVE_CORE
	if(seta_spec_compile) {
		if(bytes == 1) PPCC_BL(seta_spec_read8)
		else if(bytes == 2) PPCC_BL(seta_spec_read16)
		else PPCC_BL(seta_spec_read32)
		return icache_ptr;
	}
#endif
	const u32 table=(u32)(uintptr_t)seta_read_base;
	const u32 load=bytes==1?0x7C0000AE:bytes==2?0x7C00022E:0x7C00002E; /* lbzx/lhzx/lwzx */
	const unsigned slow=bytes==1?7:9;	/* word index of the bl below */
	PPCC_RLWINM(5, 3, 14, 18, 29);		/* (address >> 20) * 4 */
	PPCC_ADDIS(5, 5, (table + 0x8000) >> 16);
	PPCC_LWZ(5, 5, table & 0xFFFF);		/* host base - page address */
	PPCC_CMPI(0, 5, 0);
	EMIT(0x41820000 | ((slow - 4) << 2));	/* beq slow */
	if(bytes > 1) {
		PPCC_ANDI(6, 3, bytes - 1);
		EMIT(0x40820000 | ((slow - 6) << 2));	/* bne slow */
	}
	EMIT(load | (3 << 21) | (5 << 16) | (3 << 11));
	EMIT(0x48000008);					/* b over the call */
	if(bytes == 1) PPCC_BL(sh2_Read8)
	else if(bytes == 2) PPCC_BL(sh2_Read16)
	else PPCC_BL(sh2_Read32)
	return icache_ptr;
}
#define SETA_READ8	icache_ptr = seta_emit_read(icache_ptr, 1)
#define SETA_READ16	icache_ptr = seta_emit_read(icache_ptr, 2)
#define SETA_READ32	icache_ptr = seta_emit_read(icache_ptr, 4)
#define SETA_KNOWN_SKIP 8
#ifdef MERCURYGX2_SLAVE_CORE
#define SETA_KNOWN_END \
	{ const u32 tag_address = (u32)(uintptr_t)(seta_spec_compile ? &seta_spec_tags[drc_indx] : &seta_tags[drc_indx]); \
	  PPCC_ADDIS(5, 0, tag_address >> 16); PPCC_ORI(5, 5, tag_address); \
	  PPCC_B(SETA_SPEC(jit_linked_endblock_spec, jit_linked_endblock)); }
#else
#define SETA_KNOWN_END \
	{ const u32 tag_address = (u32)(uintptr_t)&seta_tags[drc_indx]; \
	  PPCC_ADDIS(5, 0, tag_address >> 16); PPCC_ORI(5, 5, tag_address); \
	  PPCC_B(jit_linked_endblock); }
#endif
#else
#ifdef MERCURYGX2_SLAVE_CORE
#define SETA_READ8	PPCC_BL(SETA_SPEC(seta_spec_read8, sh2_Read8))
#define SETA_READ16	PPCC_BL(SETA_SPEC(seta_spec_read16, sh2_Read16))
#define SETA_READ32	PPCC_BL(SETA_SPEC(seta_spec_read32, sh2_Read32))
#define SETA_KNOWN_SKIP 6
#define SETA_KNOWN_END PPCC_B(SETA_SPEC(jit_known_dest_endblock_test_spec, jit_known_dest_endblock_test));
#else
#define SETA_READ8	PPCC_BL(sh2_Read8)
#define SETA_READ16	PPCC_BL(sh2_Read16)
#define SETA_READ32	PPCC_BL(sh2_Read32)
#define SETA_KNOWN_SKIP 6
#define SETA_KNOWN_END PPCC_B(jit_known_dest_endblock_test);
#endif
#endif


#define OPCODE_ARG_REGL(i)		(((i) >> 8) & 0xF)
#define OPCODE_ARG_REGR(i)		(((i) >> 4) & 0xF)
#define imm 					(_jit_opcode)
#define disp 					(_jit_opcode)


#define SH2JIT_ADD			/* ADD Rm,Rn  0011nnnnmmmm1100 */ \
	PPCC_ADD(rn, rn, rm);


#define SH2JIT_ADDI			/* ADD #imm,Rn  0111nnnniiiiiiii */ \
	if((imm & 0xff) != 0) {PPCC_ADDI(rn, rn, EXT_IMM8(imm));}


#define SH2JIT_ADDC			/* ADDC Rm,Rn  0011nnnnmmmm1110 */ \
	PPCC_RLWINM(GP_TMP, GP_SR, 29, 2, 2); 	/*Extract T*/ \
	PPCC_MTXER(GP_TMP);  					/*Store T in XER[CA]*/ \
	PPCC_ADDEO(rn, rn, rm); 				/*Add rn + rm + XER[CA]*/ \
	PPCC_MFXER(GP_TMP); 					/*Load XER[CA] to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 3, 31, 31); 	/*Store T*/


#define SH2JIT_ADDV			/* ADDV Rm,Rn  0011nnnnmmmm1111 */ \
	PPCC_ADDO(rn, rn, rm); 					/*Add rn + rm*/ \
	PPCC_MFXER(GP_TMP); 					/*Load XER[OV] to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 2, 31, 31); 	/*Store T*/


#define SH2JIT_SUB			/* SUB Rm,Rn  0011nnnnmmmm1000*/ \
	PPCC_SUBF(rn, rm, rn);


#define SH2JIT_SUBC			/* SUBC Rm,Rn  0011nnnnmmmm1010*/ \
	PPCC_XORI(GP_SR, GP_SR, 1);				 \
	PPCC_RLWINM(GP_TMP, GP_SR, 29, 2, 2); 	/*Extract T*/ \
	PPCC_MTXER(GP_TMP);  					/*Store T in XER[CA]*/ \
	PPCC_SUBFEO(rn, rm, rn); 				/* rn - rm - !XER[CA]*/ \
	PPCC_MFXER(GP_TMP); 					/*Load XER[CA] to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 3, 31, 31); 	/*Store T*/ \
	PPCC_XORI(GP_SR, GP_SR, 1);


#define SH2JIT_SUBV			/* SUBV Rm,Rn  0011nnnnmmmm1011*/ \
	PPCC_SUBFOp(rn, rm, rn); 				/*Rn - Rm */ \
	PPCC_MFXER(GP_TMP); 					/*Load XER[OV] to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 2, 31, 31); 	/*Store T*/



#define SH2JIT_AND			/* AND Rm,Rn  0010nnnnmmmm1001*/ \
	PPCC_AND(rn, rn, rm);


#define SH2JIT_ANDI			/* AND #imm,R0  11001001iiiiiiii*/ \
	PPCC_ANDI(GP_R0, GP_R0, imm & 0xFF);


#define SH2JIT_ANDM			/* AND.B #imm,@(R0,GBR)  11001101iiiiiiii*/ \
	PPCE_LOAD(3, gbr);				\
	PPCC_ADD(3, 3, GP_R0);			/*(R0+GBR) -> address*/ \
	SETA_READ8;				/*Read addr*/ \
	PPCC_ANDI(4, 3, imm & 0xFF);	/*(R0+GBR) & imm -> value*/ \
	PPCE_LOAD(3, gbr);				\
	PPCC_ADD(3, 3, GP_R0);			/*(R0+GBR) -> address*/ \
	PPCC_BL(SETA_W8);			/*Write (R0+GBR) & imm */


#define SH2JIT_OR			/* OR Rm,Rn  0010nnnnmmmm1011 */ \
	PPCC_OR(rn, rn, rm);


#define SH2JIT_ORI			/* OR #imm,R0  11001011iiiiiiii */ \
	PPCC_ORI(GP_R0, GP_R0, imm & 0xFF);


#define SH2JIT_ORM			/* OR.B #imm,@(R0,GBR)  11001111iiiiiiii */ \
	PPCE_LOAD(3, gbr);				\
	PPCC_ADD(3, 3, GP_R0);			/*(R0+GBR) -> address*/ \
	SETA_READ8;				/*Read addr*/ \
	PPCC_ORI(4, 3, imm & 0xFF);		/*val(R0+GBR) | imm -> value*/ \
	PPCE_LOAD(3, gbr);				\
	PPCC_ADD(3, 3, GP_R0);			/*(R0+GBR) -> address*/ \
	PPCC_BL(SETA_W8);			/*Write (R0+GBR) & imm */


#define SH2JIT_XOR			/* XOR Rm,Rn  0010nnnnmmmm1010 */ \
	PPCC_XOR(rn, rn, rm);


#define SH2JIT_XORI			/* XOR #imm,R0  11001010iiiiiiii */ \
	PPCC_XORI(GP_R0, GP_R0, imm & 0xFF);


#define SH2JIT_XORM			/* XOR.B #imm,@(R0,GBR)  11001110iiiiiiii */ \
	PPCE_LOAD(3, gbr);				\
	PPCC_ADD(3, 3, GP_R0);			/*(R0+GBR) -> address*/ \
	SETA_READ8;				/*Read addr*/ \
	PPCC_XORI(4, 3, imm & 0xFF);	/*(R0+GBR) ^ imm -> value*/ \
	PPCE_LOAD(3, gbr);				\
	PPCC_ADD(3, 3, GP_R0);			/*(R0+GBR) -> address*/ \
	PPCC_BL(SETA_W8);			/*Write (R0+GBR) & imm */


#define SH2JIT_ROTCL		/* ROTCL Rn  0100nnnn00100100 */ \
	PPCC_RLWINM(rn, rn, 1, 0, 31); 			/*Rotate Left by 1*/ \
	PPCC_ANDI(GP_TMP, rn, 1); 				/*Extract MSB Rn -> TMP*/ \
	PPCC_RLWIMI(rn, GP_SR, 0, 31, 31);		/*Insert T as LSB*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 0, 31, 31);	/*Store TMP as T bit*/


#define SH2JIT_ROTCR		/* ROTCR Rn  0100nnnn00100101 */ \
	PPCC_ANDI(GP_TMP, rn, 1); 				/*Extract LSB Rn -> TMP*/ \
	PPCC_RLWIMI(rn, GP_SR, 0, 31, 31);		/*Insert T as LSB*/ \
	PPCC_RLWINM(rn, rn, 32-1, 0, 31); 		/*Rotate Right by 1*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 0, 31, 31);	/*Store TMP as T bit*/


#define SH2JIT_ROTL			/* ROTL Rn  0100nnnn00000100 */ \
	PPCC_RLWIMI(GP_SR, rn, 1, 31, 31);	/*Store the T bit*/ \
	PPCC_RLWINM(rn, rn, 1, 0, 31); 		/*Rotate Left by 1*/


#define SH2JIT_ROTR			 \
	PPCC_RLWIMI(GP_SR, rn, 0, 31, 31);	/*Store the T bit*/\
	PPCC_RLWINM(rn, rn, 32-1, 0, 31); 	/*Rotate Right by 1*/


#define SH2JIT_SHAL			 \
	PPCC_RLWIMI(GP_SR, rn, 1, 31, 31);	/*Store the T bit*/\
	PPCC_RLWINM(rn, rn, 1, 0, 30); 		/*Shift Algebraic Left by 1*/


#define SH2JIT_SHAR \
	PPCC_RLWIMI(GP_SR, rn, 0, 31, 31);	/*Store the T bit*/\
	PPCC_SRAWI(rn, rn, 1); 				/*Shift Algebraic Right by 1*/


#define SH2JIT_SHLL \
	PPCC_RLWIMI(GP_SR, rn, 1, 31, 31);	/*Store the T bit*/ \
	PPCC_RLWINM(rn, rn, 1, 0, 30); 		/*Shift Logical Left by 1*/


#define SH2JIT_SHLL2 \
	PPCC_RLWINM(rn, rn, 2, 0, 31-2);


#define SH2JIT_SHLL8 \
	PPCC_RLWINM(rn, rn, 8, 0, 31-8);


#define SH2JIT_SHLL16 \
	PPCC_RLWINM(rn, rn, 16, 0, 31-16);


#define SH2JIT_SHLR \
	PPCC_RLWIMI(GP_SR, rn, 0, 31, 31);	/*Store the T bit*/ \
	PPCC_RLWINM(rn, rn, 32-1, 1, 31); 	/*Shift Logical Right by 1*/


#define SH2JIT_SHLR2 \
	PPCC_RLWINM(rn, rn, 32-2, 2, 31);


#define SH2JIT_SHLR8 \
	PPCC_RLWINM(rn, rn, 32-8, 8, 31);

#define SH2JIT_SHLR16 \
	PPCC_RLWINM(rn, rn, 32-16, 16, 31);


#define SH2JIT_NOT /* NOT Rm,Rn  0110nnnnmmmm0111 */ \
	PPCC_NOR(rn, rm, rm);


#define SH2JIT_NEG /* NEG Rm,Rn  0110nnnnmmmm1011 */ \
	PPCC_NEG(rn, rm);


#define SH2JIT_NEGC /* NEGC Rm,Rn  0110nnnnmmmm1010 */ \
	PPCC_XORI(GP_TMP, GP_SR, 1); 			/*Extract ~T*/ \
	PPCC_RLWINM(GP_TMP, GP_TMP, 29, 2, 2);	 \
	PPCC_MTXER(GP_TMP);  					/*Store T in XER[CA]*/ \
	PPCC_SUBFZE(rn, rm);					 \
	PPCC_MFXER(GP_TMP); 					/*Load XER[CA] to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 3, 31, 31); 	/*Store ~T*/ \
	PPCC_XORI(GP_SR, GP_SR, 1);


#define SH2JIT_DT /* DT Rn  0100nnnn00010000 */ \
	PPCC_ADDICR(rn, rn, -1);				/*Add -1 set CR0 reg NOTE: Check for overflow problems*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 3, 31, 31); 	/*Store CR[EQ] in T*/


#define SH2JIT_EXTSB /* EXTS.B Rm,Rn  0110nnnnmmmm1110 */ \
	PPCC_EXTSB(rn, rm);


#define SH2JIT_EXTSW /* EXTS.W Rm,Rn  0110nnnnmmmm1111 */ \
	PPCC_EXTSH(rn, rm);


#define SH2JIT_EXTUB /* EXTU.B Rm,Rn  0110nnnnmmmm1100 */ \
	PPCC_ANDI(rn, rm, 0x00FF);


#define SH2JIT_EXTUW /* EXTU.W Rm,Rn  0110nnnnmmmm1101 */ \
	PPCC_ANDI(rn, rm, 0xFFFF);



/*Mult and Division*/
#define SH2JIT_DIV0S /* DIV0S Rm,Rn  0010nnnnmmmm0111 */ \
	PPCC_XOR(GP_TMP, rn, rm);					/*Q ^ M*/ \
	PPCC_RLWIMI(GP_SR, rn, 8+1, 31-8, 31-8);	/*Store MSB of Rn as Q bit*/ \
	PPCC_RLWIMI(GP_SR, rm, 9+1, 31-9, 31-9);	/*Store MSB of Rm as M bit*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 1, 31, 31);		/*Store Q ^ M as T bit*/ \
//NOTE: Is this optimal?


#define SH2JIT_DIV0U /* DIV0U  0000000000011001 */ \
	PPCC_ANDI(GP_SR, GP_SR, 0xFCFE);


#define SH2JIT_DIV1 /* DIV1 Rm,Rn  0011nnnnmmmm0100 */ \
	PPCC_MOV(3, rn); \
	PPCC_MOV(4, rm); \
	PPCC_BL(jit_div1); \
	PPCC_MOV(rn, 3); \


#define SH2JIT_DMULS 				/* DMULS.L Rm,Rn  0011nnnnmmmm1101 */ \
	PPCC_MULHW(GP_MACH, rn, rm); 	/*Multiply for signed high word*/ \
	PPCC_MULLW(GP_MACL, rn, rm); 	/*Multiply for low word*/ \
	PPCE_SAVE(GP_MACH, mach);		\
	PPCE_SAVE(GP_MACL, macl);		\


#define SH2JIT_DMULU /* DMULU.L Rm,Rn  0011nnnnmmmm0101 */ \
	PPCC_MULHWU(GP_MACH, rn, rm); 	/*Multiply for unsigned high word*/ \
	PPCC_MULLW(GP_MACL, rn, rm); 	/*Multiply for low word*/ \
	PPCE_SAVE(GP_MACH, mach);		\
	PPCE_SAVE(GP_MACL, macl);		\

extern void sh2_int_MACL(SH2 *sh, u32 inst);
extern void sh2_int_MACW(SH2 *sh, u32 inst);

#define SH2JIT_MACL /* MAC.L @Rm+,@Rn+  0000nnnnmmmm1111 */ \
	PPCC_MOV(3, rn);							/*Rn -> address*/ \
	SETA_READ32;						/*Read addr*/ \
	PPCE_SAVE(3, tmp);							/*value -> TMP*/ \
	PPCC_ADDI(rn, rn, 4);						 \
	PPCC_MOV(3, rm);							/*Rm -> address*/ \
	SETA_READ32;						/*Read addr*/ \
	PPCC_MOV(4, 3);								/*value -> TMP2*/ \
	PPCE_LOAD(3, tmp);							/* restore TMP*/ \
	PPCC_ADDI(rm, rm, 4);						 \
	PPCC_BL(jit_macl); \

#define SH2JIT_MACW /* MAC.W @Rm+,@Rn+  0100nnnnmmmm1111 */ \
	PPCC_MOV(3, rn);							/*Rn -> address*/ \
	SETA_READ16;						/*Read addr*/ \
	PPCC_EXTSH(3, 3);							/*value -> TMP*/ \
	PPCE_SAVE(3, tmp);							/*value -> TMP*/ \
	PPCC_ADDI(rn, rn, 2);						 \
	PPCC_MOV(3, rm);							/*Rm -> address*/ \
	SETA_READ16;						/*Read addr*/ \
	PPCC_EXTSH(4, 3);							/*value -> TMP2*/ \
	PPCE_LOAD(3, tmp);							/* restore TMP*/ \
	PPCC_ADDI(rm, rm, 2);						 \
	PPCC_BL(jit_macw); \


#define SH2JIT_MULL			/* MUL.L Rm,Rn  0000nnnnmmmm0111 */ \
	PPCC_MULLW(3, rn, rm);				 \
	PPCE_SAVE(3, macl);					 \


#define SH2JIT_MULS			/* MULS Rm,Rn  0010nnnnmmmm1111 */ \
	PPCC_EXTSH(3, rn);					/* (s16) Rn  */ \
	PPCC_EXTSH(4, rm);				/* (s16) Rm  */ \
	PPCC_MULLW(3, 3, 4);		/* Rn * Rm -> MACL */ \
	PPCE_SAVE(3, macl);				 \


#define SH2JIT_MULU			/* MULU Rm,Rn  0010nnnnmmmm1110 */ \
	PPCC_ANDI(3, rn, 0xFFFF);			/* (u16) Rn  */ \
	PPCC_ANDI(4, rm, 0xFFFF);			/* (u16) Rm  */ \
	PPCC_MULLW(3, 3, 4);	/* Rn * Rm -> MACL */ \
	PPCE_SAVE(3, macl);				 \



/*Set and Clear*/
#define SH2JIT_CLRMAC /* CLRMAC  0000000000101000 */ \
	PPCC_ADDI(3, 0, 0x0); 	/*Clear MACH/MACL*/ \
	PPCE_SAVE(3, mach);			 \
	PPCE_SAVE(3, macl);			 \


#define SH2JIT_CLRT /* CLRT  0000000000001000 */ \
	PPCC_ANDI(GP_SR, GP_SR, 0xFFFE);


#define SH2JIT_SETT /* SETT  0000000000011000 */ \
	PPCC_ORI(GP_SR, GP_SR, 0x0001);



/*Compare*/
#define SH2JIT_CMPEQ		/* CMP_EQ Rm,Rn  0011nnnnmmmm0000 */ \
	if (rn == rm) {					\
	SH2JIT_SETT;				\
	} else {						\
	PPCC_CMP(0, rn, rm); 					/*Compare rn and rm*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 3, 31, 31); 	/*Store EQ in T*/ \
	}

#define SH2JIT_CMPGE		/* CMP_GE Rm,Rn  0011nnnnmmmm0011 */ \
	if (rn == rm) {					\
	SH2JIT_SETT;					\
	} else {						\
	PPCC_CMP(0, rn, rm); 					/*Compare rn and rm*/ \
	PPCC_CROR(1, 1, 2);						/*OR the GT and EQ*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 2, 31, 31); 	/*Store GT/EQ in T*/ \
	}


#define SH2JIT_CMPGT		/* CMP_GT Rm,Rn  0011nnnnmmmm0111 */ \
	if (rn == rm) {					\
	SH2JIT_CLRT;					\
	} else {						\
	PPCC_CMP(0, rn, rm); 					/*Compare rn and rm*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 2, 31, 31); 	/*Store GT in T*/ \
	}


#define SH2JIT_CMPHI		/* CMP_HI Rm,Rn  0011nnnnmmmm0110 */ \
	if (rn == rm) {					\
	SH2JIT_CLRT;					\
	} else {						\
	PPCC_CMPL(0, rn, rm); 					/*Compare Unsigned rn and rm*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 2, 31, 31); 	/*Store GT in T*/ \
	}


#define SH2JIT_CMPHS		/* CMP_HS Rm,Rn  0011nnnnmmmm0010 */ \
	if (rn == rm) {					\
	SH2JIT_SETT;					\
	} else {						\
	PPCC_CMPL(0, rn, rm); 					/*Compare Unsigned rn and rm*/ \
	PPCC_CROR(1, 1, 2);						/*OR the GT and EQ*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 2, 31, 31); 	/*Store GT/EQ in T*/ \
	}

#define SH2JIT_CMPPL		/* CMP_PL Rn  0100nnnn00010101 */ \
	PPCC_NEG(GP_TMP, rn);					/*Negate value*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 1, 31, 31); 	/*Store MSB of ~Rn in T*/


#define SH2JIT_CMPPZ		/* CMP_PZ Rn  0100nnnn00010001 */ \
	PPCC_RLWIMI(GP_SR, rn, 1, 31, 31); 		/*Store MSB in T*/ \
	PPCC_XORI(GP_SR, GP_SR, 1); 			/*negate T*/

#define SH2JIT_CMPSTR		/* CMP_STR Rm,Rn  0010nnnnmmmm1100 */ \
	if (rn == rm) {					\
	SH2JIT_SETT;					\
	} else {						\
	PPCC_XOR(GP_TMP, rn, rm); 				/*Rn ^ Rm*/ \
	PPCC_ADDIS(3, 0, (0x01010101 >> 16));	/*Set high imm 16 bits */ \
	PPCC_ORI(3, 3, 0x01010101);				/*Set low imm 16 bits */ \
	PPCC_SUBF(4, 3, GP_TMP);				/* ((Rn ^ Rm) - 0x01010101) & ~(Rn ^ Rm) -> tmp */ \
	PPCC_ANDC(GP_TMP, 4, GP_TMP);			 \
	PPCC_RLWINM(GP_TMP, GP_TMP, 1, 0, 31);	 \
	PPCC_ANDp(GP_TMP, GP_TMP, 3);			/* (tmp <<< 1) & 0x01010101 > 0 then we have a match */ \
	PPCC_MFCR(GP_TMP); 						/*Load CR0 to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 2, 31, 31); 	/*Store CR0[GT] (is greater than zero) in T*/ \
	}

#define SH2JIT_CMPIM		/* CMP_EQ #imm,R0  10001000iiiiiiii */ \
	PPCC_CMPI(0, GP_R0, EXT_IMM8(imm)); 	/*Compare rn to EXT(imm)*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 3, 31, 31); 	/*Store EQ in T*/


/*Load and Stores*/
#define SH2JIT_LDCSR		/* LDC Rm,SR  0100mmmm00001110 */ \
	PPCC_ANDI(GP_SR, rn, 0x03F3);


#define SH2JIT_LDCGBR		/* LDC Rm,GBR  0100mmmm00011110 */ \
	PPCE_SAVE(rn, gbr);			/*Rn -> Save GBR*/ \


#define SH2JIT_LDCVBR		/* LDC Rm,VBR  0100mmmm00101110 */ \
	PPCE_SAVE(rn, vbr);			/*Rn -> Save VBR*/ \


#define SH2JIT_LDCMSR /* LDC.L @Rm+,SR  0100mmmm00000111 */ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	SETA_READ32;		/*Read addr*/ \
	PPCC_ANDI(GP_SR, 3, 0x0FFF);	/*value -> SR*/ \
	PPCC_ADDI(rn, rn, 4);		/*Move address four bytes*/


#define SH2JIT_LDCMGBR /* LDC.L @Rm+,GBR  0100mmmm00010111 */ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	 SETA_READ32; 		/*Read addr*/ \
	/* PPCC_ORI(GP_GBR, 3, 0x0); */	/*value -> GBR*/ \
	PPCE_SAVE(3, gbr);			 \
	PPCC_ADDI(rn, rn, 4);		/*Move address four bytes*/


#define SH2JIT_LDCMVBR /* LDC.L @Rm+,VBR  0100mmmm00100111 */ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	SETA_READ32;		/*Read addr*/ \
	/* PPCC_ORI(GP_VBR, 3, 0x0); */	/*value -> VBR*/ \
	PPCE_SAVE(3, vbr);			 \
	PPCC_ADDI(rn, rn, 4);		/*Move address four bytes*/


#define SH2JIT_LDSMACH /* LDS Rm,MACH  0100mmmm00001010 */ \
	/* PPCC_ORI(GP_MACH, rn, 0x0); */	 \
	PPCE_SAVE(rn, mach);				 \


#define SH2JIT_LDSMACL /* LDS Rm,MACL  0100mmmm00011010 */ \
	/* PPCC_ORI(GP_MACL, rn, 0x0); */	 \
	PPCE_SAVE(rn, macl);				 \


#define SH2JIT_LDSPR /* LDS Rm,PR  0100mmmm00101010 */ \
	/* PPCC_ORI(GP_PR, rn, 0x0); */		 \
	PPCE_SAVE(rn, pr);					 \


#define SH2JIT_LDSMMACH /* LDS.L @Rm+,MACH  0100mmmm00000110 */ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	SETA_READ32;		/*Read addr*/ \
	/* PPCC_ORI(GP_MACH, 3, 0x0); */	/*value -> MACH*/ \
	PPCE_SAVE(3, mach);			 \
	PPCC_ADDI(rn, rn, 4);		/*Move address four bytes*/


#define SH2JIT_LDSMMACL /* LDS.L @Rm+,MACL  0100mmmm00010110 */ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	SETA_READ32;		/*Read addr*/ \
	/* PPCC_ORI(GP_MACL, 3, 0x0); */	/*value -> MACL*/ \
	PPCE_SAVE(3, macl);			 \
	PPCC_ADDI(rn, rn, 4);		/*Move address four bytes*/


#define SH2JIT_LDSMPR /* LDS.L @Rm+,PR  0100mmmm00100110 */ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	SETA_READ32;		/*Read addr*/ \
	/* PPCC_ORI(GP_PR, 3, 0x0); */	/*value -> PR*/ \
	PPCE_SAVE(3, pr);			 \
	PPCC_ADDI(rn, rn, 4);		/*Move address four bytes*/



#define SH2JIT_STCSR /* STC SR,Rn  0000nnnn00000010 */ \
	PPCC_ORI(rn, GP_SR, 0x0);


#define SH2JIT_STCGBR /* STC GBR,Rn  0000nnnn00010010 */ \
	/* PPCC_ORI(rn, GP_GBR, 0x0); */	 \
	PPCE_LOAD(rn, gbr);

#define SH2JIT_STCVBR /* STC VBR,Rn  0000nnnn00100010 */ \
	/* PPCC_ORI(rn, GP_VBR, 0x0); */	 \
	PPCE_LOAD(rn, vbr);

#define SH2JIT_STCMSR /* STC.L SR,@-Rn  0100nnnn00000011 */ \
	PPCC_ADDI(rn, rn, -4);		/*Move address four bytes*/ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	PPCC_ORI(4, GP_SR, 0x0);	/*SR -> value*/ \
	PPCC_BL(SETA_W32);		/*Write SR*/


#define SH2JIT_STCMGBR /* STC.L GBR,@-Rn  0100nnnn00010011 */ \
	PPCC_ADDI(rn, rn, -4);		/*Move address four bytes*/ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	/* PPCC_ORI(4, GP_GBR, 0x0); */	/*SR -> value*/ \
	PPCE_LOAD(4, gbr);			 \
	PPCC_BL(SETA_W32);		/*Write GBR*/


#define SH2JIT_STCMVBR /* STC.L VBR,@-Rn  0100nnnn00100011 */ \
	PPCC_ADDI(rn, rn, -4);		/*Move address four bytes*/ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	/* PPCC_ORI(4, GP_VBR, 0x0); */	/*SR -> value*/ \
	PPCE_LOAD(4, vbr);			 \
	PPCC_BL(SETA_W32);		/*Write VBR*/


#define SH2JIT_STSMACH /* STS MACH,Rn  0000nnnn00001010 */ \
	/* PPCC_ORI(rn, GP_MACH, 0x0); */	\
	PPCE_LOAD(rn, mach);


#define SH2JIT_STSMACL /* STS MACL,Rn  0000nnnn00011010 */ \
	/* PPCC_ORI(rn, GP_MACL, 0x0); */		\
	PPCE_LOAD(rn, macl);


#define SH2JIT_STSPR /* STS PR,Rn  0000nnnn00101010 */ \
	/* PPCC_ORI(rn, GP_PR, 0x0); */			\
	PPCE_LOAD(rn, pr);


#define SH2JIT_STSMMACH /* STS.L MACH,@–Rn  0100nnnn00000010 */ \
	PPCC_ADDI(rn, rn, -4);		/*Move address four bytes*/ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	/* PPCC_ORI(4, GP_MACH, 0x0); */	/*MACH -> value*/ \
	PPCE_LOAD(4, mach);			 \
	PPCC_BL(SETA_W32);		/*Write MACH*/


#define SH2JIT_STSMMACL /* STS.L MACL,@–Rn  0100nnnn00010010 */ \
	PPCC_ADDI(rn, rn, -4);		/*Move address four bytes*/ \
	PPCC_MOV(3, rn);			/*Rn -> address*/ \
	/* PPCC_MOV(4, GP_MACL); */		/*MACL -> value*/ \
	PPCE_LOAD(4, macl);			 \
	PPCC_BL(SETA_W32);		/*Write MACL*/


#define SH2JIT_STSMPR /* STS.L PR,@–Rn  0100nnnn00100010 */ \
	PPCC_ADDI(rn, rn, -4);		/*Move address four bytes*/ \
	PPCC_MOV(3, rn);			/*Rn -> address*/ \
	/* PPCC_MOV(4, GP_PR); */			/*PR -> value*/ \
	PPCE_LOAD(4, pr);			 \
	PPCC_BL(SETA_W32);		/*Write PR*/


/*Move Data*/
#define SH2JIT_MOV \
	PPCC_ORI(rn, rm, 0x0);


#define SH2JIT_MOVBS \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	PPCC_ANDI(4, rm, 0xFF);		/*Rm -> value*/ \
	PPCC_BL(SETA_W8);		/*Write byte*/


#define SH2JIT_MOVWS \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	PPCC_ANDI(4, rm, 0xFFFF);		/*Rm -> value*/ \
	PPCC_BL(SETA_W16);		/*Write 16 bit value*/


#define SH2JIT_MOVLS \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	PPCC_ORI(4, rm, 0x0);		/*Rm -> value*/ \
	PPCC_BL(SETA_W32);		/*Write 32 bit value*/


#define SH2JIT_MOVBL \
	PPCC_ORI(3, rm, 0x0);		/*Rm -> address*/ \
	SETA_READ8;			/*Read 8 bit value*/ \
	PPCC_EXTSB(rn, 3);			/*EXT8(read value) -> Rn*/


#define SH2JIT_MOVWL \
	PPCC_ORI(3, rm, 0x0);		/*Rm -> address*/ \
	SETA_READ16;		/*Read 16 bit value*/ \
	PPCC_EXTSH(rn, 3);			/*EXT16(read value) -> Rn*/


#define SH2JIT_MOVLL \
	PPCC_ORI(3, rm, 0x0);		/*Rm -> address*/ \
	SETA_READ32;		/*Read 32 bit value*/ \
	PPCC_ORI(rn, 3, 0x0);		/*read value -> Rn*/


#define SH2JIT_MOVBM \
	PPCC_ANDI(4, rm, 0xFF);		/*Rm -> value*/ \
	PPCC_ADDI(rn, rn, -1);		/*Move address a byte*/ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	PPCC_BL(SETA_W8);		/*Write byte*/


#define SH2JIT_MOVWM \
	PPCC_ANDI(4, rm, 0xFFFF);		/*Rm -> value*/ \
	PPCC_ADDI(rn, rn, -2);		/*Move address two bytes*/ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	PPCC_BL(SETA_W16);		/*Write 16 bit value*/


#define SH2JIT_MOVLM \
	PPCC_ORI(4, rm, 0x0);		/*Rm -> value*/ \
	PPCC_ADDI(rn, rn, -4);		/*Move address four bytes*/ \
	PPCC_ORI(3, rn, 0x0);		/*Rn -> address*/ \
	PPCC_BL(SETA_W32);		/*Write 32 bit value*/


#define SH2JIT_MOVBP \
	PPCC_ORI(3, rm, 0x0);		/*Rm -> address*/ \
	SETA_READ8;		/*Read 8 bit value*/ \
	PPCC_EXTSB(rn, 3);			/*EXT8(read value) -> Rn*/ \
	if (rn != rm) { PPCC_ADDI(rm, rm, 1); }		/*increment 4 to Rn*/


#define SH2JIT_MOVWP \
	PPCC_ORI(3, rm, 0x0);		/*Rm -> address*/ \
	SETA_READ16;		/*Read 16 bit value*/ \
	PPCC_EXTSH(rn, 3);			/*EXT16(read value) -> Rn*/ \
	if (rn != rm) { PPCC_ADDI(rm, rm, 2); }		/*increment 4 to Rn*/


#define SH2JIT_MOVLP  \
	PPCC_ORI(3, rm, 0x0);		/*Rm -> address*/ \
	SETA_READ32;		/*Read 32 bit value*/ \
	PPCC_MOV(rn, 3);			/*read value -> Rn*/ \
	if (rn != rm) { PPCC_ADDI(rm, rm, 4); }		/*increment 4 to Rn*/


#define SH2JIT_MOVBS0 \
	PPCC_ADD(3, rn, GP_R0);		/*R0+Rn -> address*/ \
	PPCC_ANDI(4, rm, 0xFF);			/*Rm -> value*/ \
	PPCC_BL(SETA_W8);		/*Write byte*/


#define SH2JIT_MOVWS0 \
	PPCC_ADD(3, rn, GP_R0);		/*R0+Rn -> address*/ \
	PPCC_ANDI(4, rm, 0xFFFF);			/*Rm -> value*/ \
	PPCC_BL(SETA_W16);		/*Write 16 bit value*/


#define SH2JIT_MOVLS0 \
	PPCC_ADD(3, rn, GP_R0);		/*R0+Rn -> address*/ \
	PPCC_MOV(4, rm);			/*Rm -> value*/ \
	PPCC_BL(SETA_W32);		/*Write 32 bit value*/


#define SH2JIT_MOVBL0 \
	PPCC_ADD(3, rm, GP_R0);		/*R0+Rm -> address*/ \
	SETA_READ8;			/*Read 8 bit value*/ \
	PPCC_EXTSB(rn, 3);			/*EXT8(read value) -> Rn*/


#define SH2JIT_MOVWL0 \
	PPCC_ADD(3, rm, GP_R0);		/*R0+Rm -> address*/ \
	SETA_READ16;		/*Read 16 bit value*/ \
	PPCC_EXTSH(rn, 3);			/*EXT16(read value) -> Rn*/


#define SH2JIT_MOVLL0 \
	PPCC_ADD(3, rm, GP_R0);		/*R0+Rm -> address*/ \
	SETA_READ32;		/*Read 32 bit value*/ \
	PPCC_MOV(rn, 3);			/*read value -> Rn*/


#define SH2JIT_MOVI /* MOV #imm,Rn  1110nnnniiiiiiii */ \
	PPCC_ADDI(rn, 0, EXT_IMM8(imm));	//NOTE: Must sign extend immidiate


/* Literals are data, not compile-time constants or pointers into the decoder's
 * temporary snapshot. Read them on execution, including mutable RAM literals. */
#define SH2JIT_MOVWI \
 if(ifc_array[i] & IFC_IS_DELAY) { \
  PPCE_LOAD(3, pc); PPCC_ADDI(3, 3, 2+((disp&255)<<1)); \
 } else { \
  u32 iaddr=curr_pc+4+((disp&255)<<1); \
  PPCC_ADDIS(3,0,iaddr>>16); PPCC_ORI(3,3,iaddr); \
 } \
 SETA_READ16; PPCC_EXTSH(rn,3);

#define SH2JIT_MOVLI \
 if(ifc_array[i] & IFC_IS_DELAY) { \
  PPCE_LOAD(3,pc); PPCC_ADDI(3,3,2); PPCC_RLWINM(3,3,0,0,29); PPCC_ADDI(3,3,(disp&255)<<2); \
 } else { \
  u32 iaddr=((curr_pc+4)&~3u)+((disp&255)<<2); \
  PPCC_ADDIS(3,0,iaddr>>16); PPCC_ORI(3,3,iaddr); \
 } \
 SETA_READ32; PPCC_MOV(rn,3);

#define SH2JIT_MOVBLG /* MOV.B @(disp,GBR),R0  11000100dddddddd */ \
	PPCE_LOAD(GP_GBR, gbr);						 \
	PPCC_ADDI(3, GP_GBR, disp & 0xFF);	/*Set GBR+disp -> addr */ \
	SETA_READ8;					/*Read 8 bit value*/ \
	PPCC_EXTSB(GP_R0, 3);				/* Extend s8  -> R0*/


#define SH2JIT_MOVWLG /* MOV.W @(disp,GBR),R0  11000101dddddddd */ \
	PPCE_LOAD(GP_GBR, gbr);						 \
	PPCC_ADDI(3, GP_GBR, (disp & 0xFF) << 1);	/*Set GBR+disp -> addr */ \
	SETA_READ16;						/*Read 16 bit value*/ \
	PPCC_EXTSH(GP_R0, 3);						/* Extend s16 -> R0*/


#define SH2JIT_MOVLLG /* MOV.L @(disp,GBR),R0  11000110dddddddd */ \
	PPCE_LOAD(GP_GBR, gbr);						 \
	PPCC_ADDI(3, GP_GBR, (disp & 0xFF) << 2);	/*Set GBR+disp -> addr */ \
	SETA_READ32;						/*Read 32 bit value*/ \
	PPCC_MOV(GP_R0, 3);							/* Move to R0 */


#define SH2JIT_MOVBSG /* MOV.B R0,@(disp,GBR)  11000000dddddddd */ \
	PPCE_LOAD(GP_GBR, gbr);				 \
	PPCC_ADDI(3, GP_GBR, disp & 0xFF);	/*GBR+disp -> address*/ \
	PPCC_ANDI(4, GP_R0, 0xFF);					/*R0 -> value*/ \
	PPCC_BL(SETA_W8);				/*Write 8 bit value*/


#define SH2JIT_MOVWSG /* MOV.W R0,@(disp,GBR)  11000001dddddddd */ \
	PPCE_LOAD(GP_GBR, gbr);						 \
	PPCC_ADDI(3, GP_GBR, (disp & 0xFF) << 1);	/*GBR+(disp*2) -> address*/ \
	PPCC_ANDI(4, GP_R0, 0xFFFF);							/*R0 -> value*/ \
	PPCC_BL(SETA_W16);						/*Write 16 bit value*/


#define SH2JIT_MOVLSG /* MOV.L R0,@(disp,GBR)  11000010dddddddd */ \
	PPCE_LOAD(GP_GBR, gbr);						 \
	PPCC_ADDI(3, GP_GBR, (disp & 0xFF) << 2);	/*GBR+(disp*4) -> address*/ \
	PPCC_MOV(4, GP_R0);							/*R0 -> value*/ \
	PPCC_BL(SETA_W32);						/*Write 32 bit value*/


#define SH2JIT_MOVBS4 /* MOV.B R0,@(disp,Rn)  10000000nnnndddd */ \
	PPCC_ADDI(3, rm, disp & 0xF);	/*Rn+disp -> address*/ \
	PPCC_ANDI(4, GP_R0, 0xFF);				/*R0 -> value*/ \
	PPCC_BL(SETA_W8);			/*Write 8 bit value*/


#define SH2JIT_MOVWS4 /* MOV.W R0,@(disp,Rn)  10000001nnnndddd */ \
	PPCC_ADDI(3, rm, (disp & 0xF) << 1);	/*Rn+(disp*2) -> address*/ \
	PPCC_ANDI(4, GP_R0, 0xFFFF);			/*R0 -> value*/ \
	PPCC_BL(SETA_W16);					/*Write 16 bit value*/


#define SH2JIT_MOVLS4 /* MOV.L Rm,@(disp,Rn)  0001nnnnmmmmdddd */ \
	PPCC_ADDI(3, rn, (disp & 0xF) << 2);	/*Rn+(disp*4) -> address*/ \
	PPCC_MOV(4, rm);						/*Rm -> value*/ \
	PPCC_BL(SETA_W32);					/*Write 32 bit value*/


#define SH2JIT_MOVBL4 /* MOV.B @(disp,Rm),R0  10000100mmmmdddd */ \
	PPCC_ADDI(3, rm, disp & 0xF);	/*Rm+disp -> address*/ \
	SETA_READ8;				/*Read 8 bit value*/ \
	PPCC_EXTSB(GP_R0, 3);			/*Extend s8 -> R0*/


#define SH2JIT_MOVWL4 /* MOV.W @(disp,Rm),R0  10000101mmmmdddd */ \
	PPCC_ADDI(3, rm, (disp & 0xF) << 1);	/*Rm+(disp*2) -> address*/ \
	SETA_READ16;					/*Read 16 bit value*/ \
	PPCC_EXTSH(GP_R0, 3);					/*Extend s16  -> R0*/


#define SH2JIT_MOVLL4 /* MOV.L @(disp,Rm),Rn  0101nnnnmmmmdddd */ \
	PPCC_ADDI(3, rm, (disp & 0xF) << 2);	/*Rm+(disp*4) -> address*/ \
	SETA_READ32;					/*Read 32 bit value*/ \
	PPCC_MOV(rn, 3);						/*Result -> R0*/



#define SH2JIT_MOVA \
 if(ifc_array[i] & IFC_IS_DELAY) { \
  PPCE_LOAD(GP_R0,pc); PPCC_ADDI(GP_R0,GP_R0,2); \
  PPCC_RLWINM(GP_R0,GP_R0,0,0,29); PPCC_ADDI(GP_R0,GP_R0,(disp&255)<<2); \
 } else { \
  u32 iaddr=((curr_pc+4)&~3u)+((disp&255)<<2); \
  PPCC_ADDIS(GP_R0,0,iaddr>>16); PPCC_ORI(GP_R0,GP_R0,iaddr); \
 }


#define SH2JIT_MOVT /* MOVT Rn  0000nnnn00101001 */ \
	PPCC_ANDI(rn, GP_SR, 0x0001);


/*Branch and Jumps*/
#define SH2JIT_BF			/* BF disp  10001011dddddddd */ \
	u32 offset = (EXT_IMM8(disp) << 1) + 2; 	\
	PPCC_ADDIS(GP_PC, 0, (curr_pc+2) >> 16);	/*Set high imm 16 bits */ \
	PPCC_ORI(GP_PC, GP_PC, curr_pc+2);			/*Set low imm 16 bits */ \
	PPCC_ANDI(GP_TMP, GP_SR, 0x0001);			/*Get T bit */ \
	PPCC_BCT(2, SETA_KNOWN_SKIP); 							/*Branch if true (T==0) */ \
	{ \
		u32 dst_addr = curr_pc+2; \
		u32 sector = ((dst_addr >> 23) & 0xC) | ((dst_addr >> 20) & 0x2); \
		sector = (((0x8FF5 << sector) << 5) & 0x180000); \
		u32 drc_indx = ((dst_addr >> 1) & 0x7FFFF) | sector; \
		u32 blk_address = (u32) &drc_blocks[drc_indx]; /* TODO: Can use the initial drc_indx since it can't be that far */ \
		PPCE_SAVE(GP_PC, pc);						/* Save PC */ \
		PPCC_ADDIS(4, 0, (blk_address) >> 16);	/*Set high imm 16 bits */ \
		PPCC_ORI(4, 4, blk_address);			/*Set low imm 16 bits */ \
		PPCC_ADDI(3, 0, curr_cycles + 1); 			/*Return cycles in block*/ \
		SETA_KNOWN_END /*End block with known jump address*/ \
	} \
	PPCC_ADDI(GP_PC, GP_PC, offset);			/*Mask off offset */ \
	PPCE_SAVE(GP_PC, pc);						/* Save PC */ \


#define SH2JIT_BFS		/* BFS disp  10001111dddddddd */ \
	u32 offset = (EXT_IMM8(disp) << 1) + 2; 	\
	PPCC_ADDIS(GP_PC, 0, (curr_pc+2) >> 16);	/*Set high imm 16 bits */ \
	PPCC_ORI(GP_PC, GP_PC, curr_pc+2);			/*Set low imm 16 bits */ \
	PPCC_ANDI(GP_TMP, GP_SR, 0x0001);			/*Get T bit */ \
	PPCC_BCT(2, SETA_KNOWN_SKIP); 							/*Branch if true (T==0) */ \
	{ \
		u32 dst_addr = curr_pc+2; \
		u32 sector = ((dst_addr >> 23) & 0xC) | ((dst_addr >> 20) & 0x2); \
		sector = (((0x8FF5 << sector) << 5) & 0x180000); \
		u32 drc_indx = ((dst_addr >> 1) & 0x7FFFF) | sector; \
		u32 blk_address = (u32) &drc_blocks[drc_indx]; /* TODO: Can use the initial drc_indx since it can't be that far */ \
		PPCE_SAVE(GP_PC, pc);						/* Save PC */ \
		PPCC_ADDIS(4, 0, (blk_address) >> 16);	/*Set high imm 16 bits */ \
		PPCC_ORI(4, 4, blk_address);			/*Set low imm 16 bits */ \
		PPCC_ADDI(3, 0, curr_cycles + 1); 			/*Return cycles in block*/ \
		SETA_KNOWN_END /*End block with known jump address*/ \
	} \
	PPCC_ADDI(GP_PC, GP_PC, offset);			/*Mask off offset */ \
	PPCE_SAVE(GP_PC, pc);						/* Save PC */ \


#define SH2JIT_BRA			/* BRA disp  1010dddddddddddd */ \
	u32 new_pc = curr_pc + (EXT_IMM12(disp) << 1) + 4; \
	PPCC_ADDIS(GP_PC, 0, new_pc >> 16);	/*Set high imm 16 bits */ \
	PPCC_ORI(GP_PC, GP_PC, new_pc);		/*Set low imm 16 bits */ \
	PPCE_SAVE(GP_PC, pc);					/* Save PC */ \

#define SH2JIT_BRAF						/* BRAF Rm  0000mmmm00100011 */ \
	u32 new_pc = curr_pc + 4; 				\
	PPCC_ADDIS(GP_PC, 0, new_pc >> 16);	/*Set high imm 16 bits */ \
	PPCC_ORI(GP_PC, GP_PC, new_pc);		/*Set low imm 16 bits */ \
	PPCC_ADD(GP_PC, GP_PC, rn)				/*Add Rn to PC */ \
	PPCE_SAVE(GP_PC, pc);					/* Save PC */ \


#define SH2JIT_BSR			/* BSR disp  1011dddddddddddd */ \
	u32 new_pc = curr_pc + 4; 				\
	u32 offset = (EXT_IMM12(disp) << 1);    \
	PPCC_ADDIS(GP_TMP, 0, new_pc >> 16);	/*Set high imm 16 bits */ \
	PPCC_ORI(GP_TMP, GP_TMP, new_pc);		/*Set low imm 16 bits (PR <- PC) */ \
	PPCE_SAVE(GP_TMP, pr);					/* Save PR */ \
	PPCC_ADDI(GP_TMP, GP_TMP, offset);		/* PC <- PC + Ext(offset)*/ \
	PPCE_SAVE(GP_TMP, pc);					/* Save PC */ \


#define SH2JIT_BSRF			/* BSRF Rm  0000mmmm00000011 */ \
	u32 new_pc = curr_pc + 4; 				\
	PPCC_ADDIS(GP_TMP, 0, new_pc >> 16);	/*Set high imm 16 bits */ \
	PPCC_ORI(GP_TMP, GP_TMP, new_pc);		/*Set low imm 16 bits (PR <- PC) */ \
	PPCE_SAVE(GP_TMP, pr);					/* Save PR */ \
	PPCC_ADD(GP_TMP, GP_TMP, rn)			/* PC <- Rn + PC */ \
	PPCE_SAVE(GP_TMP, pc);					/* Save PC */ \


#define SH2JIT_BT			/* BT disp  10001001dddddddd */ \
	u32 offset = (EXT_IMM8(disp) << 1) + 2; \
	PPCC_ADDIS(GP_PC, 0, (curr_pc+2) >> 16);	/*Set high imm 16 bits */ \
	PPCC_ORI(GP_PC, GP_PC, curr_pc+2);			/*Set low imm 16 bits */ \
	PPCC_ANDI(GP_TMP, GP_SR, 0x0001);			/*Get T bit */ \
	PPCC_BCF(2, SETA_KNOWN_SKIP); 							/*Branch if false (T!=0) */ \
	{ \
		u32 dst_addr = curr_pc+2; \
		u32 sector = ((dst_addr >> 23) & 0xC) | ((dst_addr >> 20) & 0x2); \
		sector = (((0x8FF5 << sector) << 5) & 0x180000); \
		u32 drc_indx = ((dst_addr >> 1) & 0x7FFFF) | sector; \
		u32 blk_address = (u32) &drc_blocks[drc_indx]; /* TODO: Can use the initial drc_indx since it can't be that far */ \
		PPCE_SAVE(GP_PC, pc);						/* Save PC */ \
		PPCC_ADDIS(4, 0, (blk_address) >> 16);	/*Set high imm 16 bits */ \
		PPCC_ORI(4, 4, blk_address);			/*Set low imm 16 bits */ \
		PPCC_ADDI(3, 0, curr_cycles + 1); 			/*Return cycles in block*/ \
		SETA_KNOWN_END /*End block with known jump address*/ \
	} \
	PPCC_ADDI(GP_PC, GP_PC, offset);			/*Mask off offset */ \
	PPCE_SAVE(GP_PC, pc);						/* Save PC */ \


#define SH2JIT_BTS			/* BTS disp  10001101dddddddd */ \
	u32 offset = (EXT_IMM8(disp) << 1) + 2; 		\
	PPCC_ADDIS(GP_PC, 0, (curr_pc+2) >> 16);	/*Set high imm 16 bits */ \
	PPCC_ORI(GP_PC, GP_PC, curr_pc+2);			/*Set low imm 16 bits */ \
	PPCC_ANDI(GP_TMP, GP_SR, 0x0001);			/*Get T bit */ \
	PPCC_BCF(2, SETA_KNOWN_SKIP); 							/*Branch if false (T!=0) */ \
	{ \
		u32 dst_addr = curr_pc+2; \
		u32 sector = ((dst_addr >> 23) & 0xC) | ((dst_addr >> 20) & 0x2); \
		sector = (((0x8FF5 << sector) << 5) & 0x180000); \
		u32 drc_indx = ((dst_addr >> 1) & 0x7FFFF) | sector; \
		u32 blk_address = (u32) &drc_blocks[drc_indx]; /* TODO: Can use the initial drc_indx since it can't be that far */ \
		PPCE_SAVE(GP_PC, pc);						/* Save PC */ \
		PPCC_ADDIS(4, 0, (blk_address) >> 16);	/*Set high imm 16 bits */ \
		PPCC_ORI(4, 4, blk_address);			/*Set low imm 16 bits */ \
		PPCC_ADDI(3, 0, curr_cycles + 1); 			/*Return cycles in block*/ \
		SETA_KNOWN_END /*End block with known jump address*/ \
	} \
	PPCC_ADDI(GP_PC, GP_PC, offset);			/*Mask off offset */ \
	PPCE_SAVE(GP_PC, pc);						/* Save PC */ \


#define SH2JIT_JMP			/* JMP @Rm  0100mmmm00101011 */ \
	PPCE_SAVE(rn, pc);			/* Rm(Rn here) -> Save PC */


#define SH2JIT_JSR			/* JSR @Rm  0100mmmm00001011 */ \
	u32 new_pc = curr_pc + 4;  \
	PPCC_ADDIS(GP_TMP, 0, new_pc >> 16);	/*Set high imm 16 bits (PR = PC)*/ \
	PPCC_ORI(GP_TMP, GP_TMP, new_pc);		/*Set low imm 16 bits (PR = PC)*/ \
	PPCE_SAVE(GP_TMP, pr);					/* Save PR = PC */ \
	PPCE_SAVE(rn, pc);						/* Rm(Rn here) -> Save PC */


#define SH2JIT_RTE 			/* RTE  0000000000101011 */ \
	PPCC_MOV(3, GP_R(15));					/*R15 -> address*/ \
	SETA_READ32;					/*Read 32 bit value*/ \
	PPCE_SAVE(3, pc);						/* @(R15) -> Save PC */ \
	PPCC_ADDI(3, GP_R(15), 0x4);			/*R15 + 4 -> address*/ \
	SETA_READ32;					/*Read 32 bit value*/ \
	PPCC_ANDI(GP_SR, 3, 0x3F3);				/*Result & 0x03F3 -> SR*/ \
	PPCC_ADDI(GP_R(15), GP_R(15), 0x8);		/*R15 + 4 -> address*/


#define SH2JIT_RTS 			/* RTS  0000000000001011 */ \
	PPCE_LOAD(GP_TMP, pr);				/* Loas PR */ \
	PPCE_SAVE(GP_TMP, pc);				/* PR -> Save PC */


/*Other*/
#define SH2JIT_NOP 			/* NOP  0000000000001001 */
	/*Does nothing*/


#define SH2JIT_SLEEP 		/* SLEEP  0000000000011011 */ \
	PPCC_ADDIS(GP_PC, 0, curr_pc >> 16);		/*Set high imm 16 bits */ \
	PPCC_ORI(GP_PC, GP_PC, curr_pc);			/*Set low imm 16 bits */ \
	PPCE_SAVE(GP_PC, pc);						/* Save PC */ \
	PPCE_LOAD(GP_TMP, flags);					/* Get sh2 flags */ \
	PPCC_ORI(GP_TMP, GP_TMP, SH2_FLAG_SLEEPING); \
	PPCE_SAVE(GP_TMP, flags);					/* Save sh2 flags */
	/*TODO: Does nothing else ?...*/


#define SH2JIT_SWAPB 		/* SWAP.B Rm,Rn  0110nnnnmmmm1000 */ \
	PPCC_MOV(GP_TMP, rm);					/*Store in temporal reg */ \
	PPCC_RLWIMI(GP_TMP, rm, 8, 16, 24);		/*shift to left lower 8 bits*/ \
	PPCC_RLWIMI(GP_TMP, rm, 32-8, 24, 31);	/*shift to right higher 8 bits*/ \
	PPCC_MOV(rn, GP_TMP); \


#define SH2JIT_SWAPW 		/* SWAP.W Rm,Rn  0110nnnnmmmm1001 */ \
	PPCC_RLWINM(rn, rm, 16, 0, 31);


#define SH2JIT_TAS 			/* TAS.B @Rn  0100nnnn00011011 */ \
	PPCC_MOV(3, rn);						/* -> address*/ \
	SETA_READ8;						/*Read addr*/ \
	PPCC_CNTLZW(GP_TMP, 3);					/*Compare to zero (32 if is zero)*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 27, 31, 31); /*Rotate left to Store bit 5 in T*/ \
	PPCC_ORI(4, 3, 0x80);					/*(TMP | 0x80) -> value*/ \
	PPCC_MOV(3, rn);						/* -> address*/ \
	PPCC_BL(SETA_W8);					/*Write 8bit value */


#define SH2JIT_TRAPA 		/* TRAPA #imm  11000011iiiiiiii */ \
	u32 dispimm = (imm & 0xFF) << 2;		\
	PPCC_ADDI(3, GP_R(15), -4);				/*R15 - 4 -> address*/ \
	PPCC_MOV(4, GP_SR);						/*SR -> value*/ \
	PPCC_BL(SETA_W32);					/*Write 32bit value*/ \
	PPCC_ADDI(3, GP_R(15), -8);				/*R15 - 8 -> address*/ \
	PPCC_ADDIS(4, 0, (curr_pc+2) >> 16);	/*Load PC-2 immediate -> value*/ \
	PPCC_ORI(4, 4, curr_pc+2);		 		\
	PPCC_BL(SETA_W32);					/*Write 32 bit value*/ \
	PPCC_ADDI(GP_R(15), GP_R(15), -8);		/*R15 - 8 -> address*/ \
	PPCE_LOAD(GP_VBR, vbr);					 \
	PPCC_ADDI(3, GP_VBR, dispimm);			/* VBR + dispimm -> address*/ \
	SETA_READ32;					/*Read addr*/ \
	/* PPCC_MOV(GP_PC, 3); */				/*Result -> PC*/ \
	PPCE_SAVE(3, pc);						/* Save PC */

#define SH2JIT_TST			/* TST Rm,Rn  0010nnnnmmmm1000 */ \
	PPCC_ANDp(GP_TMP, rn, rm);					/*Rn AND Rm and check if zero*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 3, 31, 31); 	/*Store CR0[EQ] (Zero) in T*/


#define SH2JIT_TSTI			/* TEST #imm,R0  11001000iiiiiiii */ \
	PPCC_ANDI(GP_TMP, GP_R0, imm & 0xFF);	/*R0 AND imm and check if zero*/ \
	PPCC_MFCR(GP_TMP); 						/*Load CR to TMP*/ \
	PPCC_RLWIMI(GP_SR, GP_TMP, 3, 31, 31); 	/*Store EQ (Zero) in T*/


#define SH2JIT_TSTM			/* TST.B #imm,@(R0,GBR)  11001100iiiiiiii */ \
	PPCE_LOAD(GP_GBR, gbr);					/* Fetch GBR */ \
	PPCC_ADD(3, GP_R0, GP_GBR);				/*GBR+R0 -> addr (Reg3)*/ \
	SETA_READ8;						/*Read byte from addr (Reg3) -> byte in Reg3*/ \
	PPCC_ANDI(3, 3, imm & 0xFF);			/*Reg3 AND imm and check if zero*/ \
	PPCC_MFCR(3); 							/*Load CR0 to Reg3*/ \
	PPCC_RLWIMI(GP_SR, 3, 3, 31, 31); 		/*Store CR0[EQ] (Zero) in T*/
	//NOTE: Uses Reg3 for TMP

#define SH2JIT_XTRCT		/* XTRCT Rm,Rn  0010nnnnmmmm1101 */ \
	PPCC_RLWINM(GP_TMP, rn, 16, 16, 31); 	/*Shift Rn*/ \
	PPCC_RLWIMI(GP_TMP, rm, 16, 0, 15); 	/*Store shifted Rm in Rn*/ \
	PPCC_MOV(rn, GP_TMP); 	/*Store shifted Rm in Rn*/
	//XXX: Maybe could be done in two instructions.

#define SH2JIT_ILLEGAL		/* Illegal instruciton handler */ \
	u32 vector = (4 + ((ifc_array[i] & IFC_ILGL_BRANCH) >> 8)) << 2;	/*4 if only illegal 6 if branch value*/	\
	PPCC_ADDI(3, GP_R(15), -4);			/*R15 - 4 -> address*/ \
	PPCC_MOV(4, GP_SR);					/*SR -> value*/ \
	PPCC_BL(SETA_W32);				/*Write 32bit value*/ \
	PPCC_ADDI(3, GP_R(15), -8);			/*R15 - 8 -> address*/ \
	PPCC_ADDIS(4, 0, (curr_pc+2) >> 16);	/*Load PC+2 immediate -> value*/ \
	PPCC_ORI(4, 4, curr_pc+2);		 	\
	PPCC_BL(SETA_W32);				/*Write 32 bit value*/ \
	PPCC_ADDI(GP_R(15), GP_R(15), -8);	/*R15 - 8 -> address*/ \
	PPCE_LOAD(3, vbr);				 \
	PPCC_ADDI(3, 3, vector);		/* VBR + dispimm -> address*/ \
	SETA_READ32;				/*Read addr*/ \
	/* PPCC_MOV(GP_PC, 3); */			/*Result -> PC*/ \
	PPCE_SAVE(3, pc);				/* Save PC */ \



#define BSTATE_END			0
#define BSTATE_CONT			1
#define BSTATE_IN_DELAY		2
#define BSTATE_SET_DELAY	3

#define REG_NUM_R(n)		(1 << (n))
#define REG_NUM_PR			(1 << 17)
#define REG_NUM_GBR			(1 << 18)
#define REG_NUM_VBR			(1 << 19)
#define REG_NUM_MACH		(1 << 20)
#define REG_NUM_MACL		(1 << 21)
#define REG_NUM_SR			(1 << 22)

struct BlockData {
	u32 ld_regs;
	u32 st_regs;
	u32 instr_count;
	u32 cycle_count;
	u32 entry_addr;
	u32 dest_addr; //If constant address we set it at end of block
	u32 jump_reg; //If we jump to the address of a register value here we put the reg in question (5th bit if active)
} block_data;

u32 bios_entries[1024];
u32 bios_entries_num = 0;

#define DEST_ADDR(inst) (curr_pc + ((EXT_IMM8(inst) << 1) + 4))

#define IFC_SET_ENTRY(ofs) if((curr_pc+(ofs)) > addr) { entry_addr = (curr_pc+(ofs)); }

//This function generates block of metadata for subsequent passes
u16* _jit_GenIFCBlock(u32 addr)
{
	seta_linear=0;
#ifdef MERCURYGX2_SETA_LDC_IRQ
	seta_ldc=0;
#endif
	u32 bstate = BSTATE_CONT;
	u32 curr_pc = addr;
	//Pass 0, check instructions and decode one by one:
	u16 *inst_ptr = (u16*) sh2_GetPCAddr(curr_pc);
	u16 *ret_ptr = inst_ptr;
	//u32 last_t_mod = 0; // check the last modified t value
	u32 instr_count = 0;
	u32 ld_regs = REG_NUM_SR;	// Allways have SR loaded
	u32 st_regs = REG_NUM_SR;	// Allways have SR loaded
	//simple idle check
	u32 dst_addr = ~0;
	block_data.dest_addr = 0;
	block_data.jump_reg = 0;
	u32 has_write = 0;
	u32 dt_used = 0;
	u32 last_t = 0;
	while (bstate != BSTATE_END) {
        if (instr_count >= 128 && bstate != BSTATE_IN_DELAY) {seta_linear=1;break;}
		u16 inst = seta_fetch(curr_pc);
        *(inst_ptr++) = inst;
		u32 ifc = 0;
		_jit_opcode = inst;

		switch ((inst >> 12) & 0xF) {
			case 0b0000: {
			switch(inst) { //Constant instructions
				case 0x0008: {ifc = IFC_CLRT; } break;
				case 0x0018: {ifc = IFC_SETT; } break;
				case 0x0028: {ifc = IFC_CLRMAC; } break;
				case 0x0009: {ifc = IFC_NOP; } break;
				case 0x0019: {ifc = IFC_DIV0U; } break;
				case 0x000B: {ifc = IFC_RTS; if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break;
				case 0x001B: {ifc = IFC_SLEEP; bstate = BSTATE_END;} break; //Waits for interrupt
				case 0x002B: {ifc = IFC_RTE | IFC_RLS(RLS_S15); if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break;
				default:
				switch (inst & 0xF) {
					case 0b0100: {ifc = IFC_MOVBS0 | IFC_RLS(RLS_LNM0); has_write++;} break;
					case 0b0101: {ifc = IFC_MOVWS0 | IFC_RLS(RLS_LNM0); has_write++;} break;
					case 0b0110: {ifc = IFC_MOVLS0 | IFC_RLS(RLS_LNM0); has_write++;} break;
					case 0b0111: {ifc = IFC_MULL   | IFC_RLS(RLS_LNM);  } break;
					case 0b1100: {ifc = IFC_MOVBL0 | IFC_RLS(RLS_LM0_SN); } break;
					case 0b1101: {ifc = IFC_MOVWL0 | IFC_RLS(RLS_LM0_SN); } break;
					case 0b1110: {ifc = IFC_MOVLL0 | IFC_RLS(RLS_LM0_SN); } break;
					case 0b1111: {ifc = IFC_MACL   | IFC_RLS(RLS_SNM); } break;
					default:
					switch (inst & 0x3F) {
						case 0b000010: {ifc = IFC_STCSR   | IFC_RLS(RLS_SN); } break;
						case 0b010010: {ifc = IFC_STCGBR  | IFC_RLS(RLS_SN); } break;
						case 0b000011: {ifc = IFC_BSRF    | IFC_RLS(RLS_LN); block_data.jump_reg = 0x10 | ((inst >> 8) & 0xF); if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break;
						case 0b100010: {ifc = IFC_STCVBR  | IFC_RLS(RLS_SN); } break;
						case 0b100011: {ifc = IFC_BRAF    | IFC_RLS(RLS_LN); block_data.jump_reg = 0x10 | ((inst >> 8) & 0xF); if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break;
						case 0b101001: {ifc = IFC_MOVT    | IFC_RLS(RLS_SN); } break;
						case 0b001010: {ifc = IFC_STSMACH | IFC_RLS(RLS_SN); } break;
						case 0b011010: {ifc = IFC_STSMACL | IFC_RLS(RLS_SN); } break;
						case 0b101010: {ifc = IFC_STSPR   | IFC_RLS(RLS_SN); } break;
						default:       {ifc = IFC_ILLEGAL | IFC_RLS(RLS_S15); bstate = BSTATE_END;} break;
					} break;
				} break;
			}} break;
			case 0b0001: { // MOV.L Rn Rm disp
				ifc = IFC_MOVLS4 | IFC_RLS(RLS_LNM); has_write++;
			} break;
			case 0b0010: {
			switch (inst & 0xF) { // 0010_NNNN_MMMM_XXXX
				case 0b0000: {ifc = IFC_MOVBS   | IFC_RLS(RLS_LNM); has_write++;} break;
				case 0b0001: {ifc = IFC_MOVWS   | IFC_RLS(RLS_LNM); has_write++;} break;
				case 0b0010: {ifc = IFC_MOVLS   | IFC_RLS(RLS_LNM); has_write++;} break;
				case 0b0011: {ifc = IFC_ILLEGAL | IFC_RLS(RLS_S15); bstate = BSTATE_END;} break;
				case 0b0100: {ifc = IFC_MOVBM   | IFC_RLS(RLS_LM_SN); } break;
				case 0b0101: {ifc = IFC_MOVWM   | IFC_RLS(RLS_LM_SN); } break;
				case 0b0110: {ifc = IFC_MOVLM   | IFC_RLS(RLS_LM_SN); } break;
				case 0b0111: {ifc = IFC_DIV0S   | IFC_RLS(RLS_LNM); } break;
				case 0b1000: {ifc = IFC_TST     | IFC_RLS(RLS_LNM); } break;
				case 0b1001: {ifc = IFC_AND     | IFC_RLS(RLS_LM_SN); } break;
				case 0b1010: {ifc = IFC_XOR     | IFC_RLS(RLS_LM_SN); } break;
				case 0b1011: {ifc = IFC_OR      | IFC_RLS(RLS_LM_SN); } break;
				case 0b1100: {ifc = IFC_CMPSTR  | IFC_RLS(RLS_LNM); } break;
				case 0b1101: {ifc = IFC_XTRCT   | IFC_RLS(RLS_LM_SN); } break;
				case 0b1110: {ifc = IFC_MULU    | IFC_RLS(RLS_LNM); } break;
				case 0b1111: {ifc = IFC_MULS    | IFC_RLS(RLS_LNM); } break;
			}} break;
			case 0b0011: {
			switch (inst & 0xF) { // 0011_NNNN_MMMM_XXXX
				case 0b0000: {ifc = IFC_CMPEQ   | IFC_RLS(RLS_LNM); } break;
				case 0b0010: {ifc = IFC_CMPHS   | IFC_RLS(RLS_LNM); } break;
				case 0b0011: {ifc = IFC_CMPGE   | IFC_RLS(RLS_LNM); } break;
				case 0b0100: {ifc = IFC_DIV1    | IFC_RLS(RLS_LM_SN); } break;
				case 0b0101: {ifc = IFC_DMULU   | IFC_RLS(RLS_LNM); } break;
				case 0b0110: {ifc = IFC_CMPHI   | IFC_RLS(RLS_LNM); } break;
				case 0b0111: {ifc = IFC_CMPGT   | IFC_RLS(RLS_LNM); } break;
				case 0b1000: {ifc = IFC_SUB     | IFC_RLS(RLS_LM_SN); } break;
				case 0b1010: {ifc = IFC_SUBC    | IFC_RLS(RLS_LM_SN); } break;
				case 0b1011: {ifc = IFC_SUBV    | IFC_RLS(RLS_LM_SN); } break;
				case 0b1100: {ifc = IFC_ADD     | IFC_RLS(RLS_LM_SN); } break;
				case 0b1101: {ifc = IFC_DMULS   | IFC_RLS(RLS_LNM); } break;
				case 0b1110: {ifc = IFC_ADDC    | IFC_RLS(RLS_LM_SN); } break;
				case 0b1111: {ifc = IFC_ADDV    | IFC_RLS(RLS_LM_SN); } break;
				default:     {ifc = IFC_ILLEGAL | IFC_RLS(RLS_S15); bstate = BSTATE_END;} break;
			}} break;
			case 0b0100: {
			switch (inst & 0x3F) { // 0100_NNNN_.FX._XXXX
				case 0b000000: {ifc = IFC_SHLL     | IFC_RLS(RLS_SN); } break;
				case 0b010000: {ifc = IFC_DT       | IFC_RLS(RLS_SN); dt_used = 1;} break; //TODO: use last_t
				case 0b100000: {ifc = IFC_SHAL     | IFC_RLS(RLS_SN); } break;
				case 0b000001: {ifc = IFC_SHLR     | IFC_RLS(RLS_SN); } break;
				case 0b010001: {ifc = IFC_CMPPZ    | IFC_RLS(RLS_LN); } break;
				case 0b100001: {ifc = IFC_SHAR     | IFC_RLS(RLS_SN); } break;
				case 0b000010: {ifc = IFC_STSMMACH | IFC_RLS(RLS_SN); has_write++;} break;
				case 0b010010: {ifc = IFC_STSMMACL | IFC_RLS(RLS_SN); has_write++;} break;
				case 0b100010: {ifc = IFC_STSMPR   | IFC_RLS(RLS_SN); has_write++;} break;
				case 0b000011: {ifc = IFC_STCMSR   | IFC_RLS(RLS_SN); has_write++;} break;
				case 0b010011: {ifc = IFC_STCMGBR  | IFC_RLS(RLS_SN); has_write++;} break;
				case 0b100011: {ifc = IFC_STCMVBR  | IFC_RLS(RLS_SN); has_write++;} break;
				case 0b000100: {ifc = IFC_ROTL     | IFC_RLS(RLS_SN); } break;
				case 0b100100: {ifc = IFC_ROTCL    | IFC_RLS(RLS_SN); } break;
				case 0b000101: {ifc = IFC_ROTR     | IFC_RLS(RLS_SN); } break;
				case 0b010101: {ifc = IFC_CMPPL    | IFC_RLS(RLS_LN); } break;
				case 0b100101: {ifc = IFC_ROTCR    | IFC_RLS(RLS_SN); } break;
				case 0b000110: {ifc = IFC_LDSMMACH | IFC_RLS(RLS_SN); } break;
				case 0b010110: {ifc = IFC_LDSMMACL | IFC_RLS(RLS_SN); } break;
				case 0b100110: {ifc = IFC_LDSMPR   | IFC_RLS(RLS_SN); } break;
				case 0b000111: {ifc = IFC_LDCMSR   | IFC_RLS(RLS_SN); SETA_LDC_END} break;
				case 0b010111: {ifc = IFC_LDCMGBR  | IFC_RLS(RLS_SN); } break;
				case 0b100111: {ifc = IFC_LDCMVBR  | IFC_RLS(RLS_SN); } break;
				case 0b001000: {ifc = IFC_SHLL2    | IFC_RLS(RLS_SN); } break;
				case 0b011000: {ifc = IFC_SHLL8    | IFC_RLS(RLS_SN); } break;
				case 0b101000: {ifc = IFC_SHLL16   | IFC_RLS(RLS_SN); } break;
				case 0b001001: {ifc = IFC_SHLR2    | IFC_RLS(RLS_SN); } break;
				case 0b011001: {ifc = IFC_SHLR8    | IFC_RLS(RLS_SN); } break;
				case 0b101001: {ifc = IFC_SHLR16   | IFC_RLS(RLS_SN); } break;
				case 0b001010: {ifc = IFC_LDSMACH  | IFC_RLS(RLS_LN); } break;
				case 0b011010: {ifc = IFC_LDSMACL  | IFC_RLS(RLS_LN); } break;
				case 0b101010: {ifc = IFC_LDSPR    | IFC_RLS(RLS_LN); } break;
				case 0b001011: {ifc = IFC_JSR      | IFC_RLS(RLS_LN); block_data.jump_reg = 0x10 | ((inst >> 8) & 0xF); if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break;
				case 0b011011: {ifc = IFC_TAS      | IFC_RLS(RLS_LN); has_write++;} break;
				case 0b101011: {ifc = IFC_JMP      | IFC_RLS(RLS_LN); block_data.jump_reg = 0x10 | ((inst >> 8) & 0xF); if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break;
				case 0b001110: {ifc = IFC_LDCSR    | IFC_RLS(RLS_LN); SETA_LDC_END} break;
				case 0b011110: {ifc = IFC_LDCGBR   | IFC_RLS(RLS_LN); } break;
				case 0b101110: {ifc = IFC_LDCVBR   | IFC_RLS(RLS_LN); } break;
				case 0b001111:
				case 0b011111:
				case 0b101111:
				case 0b111111: {ifc = IFC_MACW     | IFC_RLS(RLS_SNM); } break;
				default:       {ifc = IFC_ILLEGAL  | IFC_RLS(RLS_S15); bstate = BSTATE_END;} break;
			}} break;
			case 0b0101: { ifc = IFC_MOVLL4 | IFC_RLS(RLS_LM_SN); } break;
			case 0b0110: {
			switch (inst & 0xF) { // 0100_NNNN_.FX._XXXX
				case 0b0000: {ifc = IFC_MOVBL | IFC_RLS(RLS_LM_SN); } break;
				case 0b0001: {ifc = IFC_MOVWL | IFC_RLS(RLS_LM_SN); } break;
				case 0b0010: {ifc = IFC_MOVLL | IFC_RLS(RLS_LM_SN); } break;
				case 0b0011: {ifc = IFC_MOV   | IFC_RLS(RLS_LM_SN); } break;
				case 0b0100: {ifc = IFC_MOVBP | IFC_RLS(RLS_SNM); } break;
				case 0b0101: {ifc = IFC_MOVWP | IFC_RLS(RLS_SNM); } break;
				case 0b0110: {ifc = IFC_MOVLP | IFC_RLS(RLS_SNM); } break;
				case 0b0111: {ifc = IFC_NOT   | IFC_RLS(RLS_LM_SN); } break;
				case 0b1000: {ifc = IFC_SWAPB | IFC_RLS(RLS_LM_SN); } break;
				case 0b1001: {ifc = IFC_SWAPW | IFC_RLS(RLS_LM_SN); } break;
				case 0b1010: {ifc = IFC_NEGC  | IFC_RLS(RLS_LM_SN); } break;
				case 0b1011: {ifc = IFC_NEG   | IFC_RLS(RLS_LM_SN); } break;
				case 0b1100: {ifc = IFC_EXTUB | IFC_RLS(RLS_LM_SN); } break;
				case 0b1101: {ifc = IFC_EXTUW | IFC_RLS(RLS_LM_SN); } break;
				case 0b1110: {ifc = IFC_EXTSB | IFC_RLS(RLS_LM_SN); } break;
				case 0b1111: {ifc = IFC_EXTSW | IFC_RLS(RLS_LM_SN); } break;
			}} break;
			case 0b0111: { ifc = IFC_ADDI | IFC_RLS(RLS_SN); } break;
			case 0b1000: {
			switch ((inst >> 8) & 0xF) { // 0100_XXXX_YYYY_YYYY
				case 0b0000: {ifc = IFC_MOVBS4 | IFC_RLS(RLS_LM0); has_write++;} break;
				case 0b0001: {ifc = IFC_MOVWS4 | IFC_RLS(RLS_LM0); has_write++;} break;
				case 0b0100: {ifc = IFC_MOVBL4 | IFC_RLS(RLS_LM_S0); } break;
				case 0b0101: {ifc = IFC_MOVWL4 | IFC_RLS(RLS_LM_S0); } break;
				case 0b1000: {ifc = IFC_CMPIM  | IFC_RLS(RLS_L0); } break;
				case 0b1001: {ifc = IFC_BT; dst_addr = DEST_ADDR(inst); bstate = BSTATE_END;} break; //TODO: Cycles are weird
				case 0b1011: {ifc = IFC_BF; dst_addr = DEST_ADDR(inst); bstate = BSTATE_END;} break; //TODO: Cycles are weird
				case 0b1101: {ifc = IFC_BTS; dst_addr = DEST_ADDR(inst); if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break; //TODO: Cycles are weird and Delay Slot is weird
				case 0b1111: {ifc = IFC_BFS; dst_addr = DEST_ADDR(inst);  if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break; //TODO: Cycles are weird and Delay Slot is weird
				default:     {ifc = IFC_ILLEGAL | IFC_RLS(RLS_S15); bstate = BSTATE_END;} break;
			}} break;
			case 0b1001: { ifc = IFC_MOVWI | IFC_RLS(RLS_SN); } break;
			case 0b1010: { ifc = IFC_BRA;
							dst_addr = curr_pc + (EXT_IMM12(inst) << 1) + 4;
							if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break;
			case 0b1011: { ifc = IFC_BSR;
							dst_addr = curr_pc + (EXT_IMM12(inst) << 1) + 4;
							if(bstate == BSTATE_CONT) {bstate = BSTATE_SET_DELAY;}} break;
			case 0b1100: {
			switch ((inst >> 8) & 0xF) { // 0100_XXXX_YYYY_YYYY
				case 0b0000: {ifc = IFC_MOVBSG | IFC_RLS(RLS_L0); has_write++;} break;
				case 0b0001: {ifc = IFC_MOVWSG | IFC_RLS(RLS_L0); has_write++;} break;
				case 0b0010: {ifc = IFC_MOVLSG | IFC_RLS(RLS_L0); has_write++;} break;
				case 0b0011: {ifc = IFC_TRAPA  | IFC_RLS(RLS_S15); has_write++; bstate = BSTATE_END;} break;
				case 0b0100: {ifc = IFC_MOVBLG | IFC_RLS(RLS_S0); } break;
				case 0b0101: {ifc = IFC_MOVWLG | IFC_RLS(RLS_S0); } break;
				case 0b0110: {ifc = IFC_MOVLLG | IFC_RLS(RLS_S0); } break;
				case 0b0111: {ifc = IFC_MOVA   | IFC_RLS(RLS_S0); } break;
				case 0b1000: {ifc = IFC_TSTI   | IFC_RLS(RLS_L0); } break;
				case 0b1001: {ifc = IFC_ANDI   | IFC_RLS(RLS_S0); } break;
				case 0b1010: {ifc = IFC_XORI   | IFC_RLS(RLS_S0); } break;
				case 0b1011: {ifc = IFC_ORI    | IFC_RLS(RLS_S0); } break;
				case 0b1100: {ifc = IFC_TSTM   | IFC_RLS(RLS_L0); has_write++;} break;
				case 0b1101: {ifc = IFC_ANDM   | IFC_RLS(RLS_L0); has_write++;} break;
				case 0b1110: {ifc = IFC_XORM   | IFC_RLS(RLS_L0); has_write++;} break;
				case 0b1111: {ifc = IFC_ORM    | IFC_RLS(RLS_L0); has_write++;} break;
			}} break;
			case 0b1101: { ifc = IFC_MOVLI   | IFC_RLS(RLS_SN); } break;
			case 0b1110: { ifc = IFC_MOVI    | IFC_RLS(RLS_SN); } break;
			case 0b1111: { ifc = IFC_ILLEGAL | IFC_RLS(RLS_S15); bstate = BSTATE_END;} break;
		}

#ifndef MERCURYGX2_SETA_STORE_RUNS
		if (seta_is_store(inst) && bstate == BSTATE_CONT) {bstate = BSTATE_END;seta_linear=1;}
#endif

		//Mark regs that need to be loadaed/stored
		u32 rn = REG_NUM_R((inst >> 8) & 0xF);
		u32 rm = REG_NUM_R((inst >> 4) & 0xF);
		switch (IFC_RLS_GET(ifc)) {
			case RLS_L0:     { ld_regs |= REG_NUM_R(0); } break;
			case RLS_L15:    { ld_regs |= REG_NUM_R(15); } break;
			case RLS_LN:     { ld_regs |= rn; } break;
			case RLS_LNM:    { ld_regs |= rn | rm; } break;
			case RLS_LM0:    { ld_regs |= rm | REG_NUM_R(0); } break;
			case RLS_LNM0:   { ld_regs |= rn | rm | REG_NUM_R(0); } break;
			case RLS_LM_S0:  { ld_regs |= rm                | (st_regs |= REG_NUM_R(0)); } break;
			case RLS_LM_SN:  { ld_regs |= rm                | (st_regs |= rn); } break;
			case RLS_LM0_SN: { ld_regs |= rm | REG_NUM_R(0) | (st_regs |= rn); } break;
			case RLS_S0:     { ld_regs |=                     (st_regs |= REG_NUM_R(0)); } break;
			case RLS_S15:    { ld_regs |=                     (st_regs |= REG_NUM_R(15)); } break;
			case RLS_SN:     { ld_regs |=                     (st_regs |= rn); } break;
			case RLS_SNM:    { ld_regs |=                     (st_regs |= rn | rm); } break;
		}

		//End the block if it was in delay state
		switch (bstate) {
			case BSTATE_SET_DELAY: {bstate = BSTATE_IN_DELAY;} break;
			case BSTATE_IN_DELAY: {
				if (ifc >= IFC_BF && ifc <= IFC_RTS) { //Illegal branch in delay slot
					ifc = IFC_ILLEGAL | IFC_RLS(RLS_S15) | IFC_ILGL_BRANCH;
				}
				bstate = BSTATE_END;
				ifc |= IFC_IS_DELAY;} break;
		}

		ifc_array[instr_count] = ifc;
		++instr_count;
		curr_pc += 2;
	}

	//basic loop idle: there are no writes to memory and the destination address is the start of the block
	if (0 && !has_write && !dt_used && addr == dst_addr) {
		block_data.entry_addr = 1;
	} else {
		block_data.entry_addr = 0;
	}

	//Set values
	block_data.st_regs = st_regs;
	block_data.ld_regs = ld_regs;
	block_data.instr_count = instr_count;
	block_data.dest_addr = (dst_addr < ~0 ? dst_addr : 0);
	return ret_ptr;
}


u32 _jit_check_idleloop(u32 addr)
{
	u32 *instr_ptr = (u32*) sh2_GetPCAddr(addr);
	//Test for idle_loop0
	if (instr_ptr[0] == 0xC6F3400b &&
		instr_ptr[1] == 0x0009C413 &&
		instr_ptr[2] == 0x401189F9) {
		return (u32) jit_idle_loop0;
	}


	return 0;
}

#ifdef MERCURYGX2_MATCH_TRACE
#include "core/integration/match_trace.h"
static u32 match_generate_block(u32 addr);
u32 _jit_GenBlock(u32 addr) {
    uint64_t start=mgx_match_clock();
    u32 result=match_generate_block(addr);
    mgx_match_cost(MGX_MATCH_COMPILE,start);
    return result;
}
static u32 match_generate_block(u32 addr)
#else
u32 _jit_GenBlock(u32 addr)
#endif
{
	//Pass 0, check instructions and decode one by one:
	u32 blk;
	/* MercuryGX2 0.4.1: a block outside the compiled areas (VDP1 RAM code)
	   ends the slice here; seta_core.c interprets it (runtime.h) */
	if (!seta_fetchable(addr)) {
		seta_foreign = 1;
		return (u32) jit_exit;
	}
	pc_prev_unreached = addr;
	u32 curr_cycles = 0;
	u32 curr_pc = addr;
	u32 sector =  ((addr >> 23) & 0xC) | ((addr >> 20) & 0x2);
	sector = (((0x8FF5 << sector) << 5) & 0x180000);
	u32 drc_indx = ((addr >> 1) & 0x7FFFF) | sector;

	if (0 && (blk = _jit_check_idleloop(addr))) {
		drc_blocks[drc_indx] = blk;
		return blk;
	}

#ifdef MERCURYGX2_SETA_VERSIONS
	{	/* See seta_ver above: the words in memory equal a compiled version. */
		const unsigned vk = ver_slot(drc_indx);
		if (seta_ver[vk].own && seta_ver[vk].indx == drc_indx) {
			for (u32 j = 0; j < seta_ver[vk].used; ++j) {
				const struct seta_version *v = &seta_ver[vk].v[j];
				u32 n = 0;
				if (v->addr != addr) continue;
				while (n < v->count && seta_fetch(addr + 2 * n) == v->w[n]) ++n;
				if (n == v->count) {
					seta_mark_source(addr, v->count * 2);
					drc_blocks[drc_indx] = v->blk;
					++seta_ver_hits; seta_ver[vk].stamp = ++seta_ver_clock;
					return v->blk;
				}
			}
		}
	}
#endif
	u16 *inst_ptr = _jit_GenIFCBlock(addr);
#ifdef MERCURYGX2_SETA_VERSIONS
	const u16 *const ver_words = inst_ptr;
#endif
    

#ifdef MERCURYGX2_SLAVE_CORE
	u32 *const code_pos = seta_spec_compile ? &spec_code_pos : &drc_code_pos;
	if (seta_spec_compile) {
		if (spec_code_pos + (block_data.instr_count * 64 + 64) >= DRC_CODE_SIZE - 128) {
			seta_spec_reset();
			spec_code_pos = SETA_MASTER_WORDS;
		}
	} else if (drc_code_pos + (block_data.instr_count * 64 + 64) >= SETA_MASTER_WORDS) {
		HashClearAll();
	}
#else
	u32 *const code_pos = &drc_code_pos;
	if (drc_code_pos + (block_data.instr_count * 64 + 64) >= DRC_CODE_SIZE - 128) {
		HashClearAll();
	}
#endif
#ifdef MERCURYGX2_SETA_REUSE
	/* See seta_reuse above: emit into this index's free region, or give an
	 * index that was invalidated before a worst-case region at the end. */
	u32 reuse_pos = 0, reuse_slot_k = SETA_REUSE_SLOTS, reuse_cap = 0;
	u32 *const emit_pos = &reuse_pos;
#ifdef MERCURYGX2_SETA_VERSIONS
	unsigned ver_k = SETA_VER_SLOTS, ver_j = 0, ver_grow = 0, ver_end = 0;
	u32 ver_cap = 0;
#endif
	{
		const unsigned k = reuse_slot(drc_indx);
		const u32 need = block_data.instr_count * 64 + 64;
#ifdef MERCURYGX2_SETA_VERSIONS
		const unsigned vk = ver_slot(drc_indx);
		if (seta_ver[vk].own && seta_ver[vk].indx == drc_indx && block_data.instr_count <= SETA_VER_WORDS) {
			ver_k = vk;
			if (seta_ver[vk].used < SETA_VER_N) { ver_j = seta_ver[vk].used; ver_grow = 1; }
			else { ver_j = seta_ver[vk].victim; seta_ver[vk].victim = (ver_j + 1) % SETA_VER_N; }
			if (!ver_grow && seta_ver[vk].v[ver_j].cap >= need) { reuse_pos = seta_ver[vk].v[ver_j].pos; ver_cap = seta_ver[vk].v[ver_j].cap; }
			else { reuse_pos = *code_pos; ver_cap = need; ver_end = 1; }
		} else
#endif
		if (seta_reuse[k].indx == drc_indx && seta_reuse[k].state == 3 && seta_reuse[k].cap >= need) {
			reuse_pos = seta_reuse[k].pos; reuse_slot_k = k; ++seta_reuse_hits;
		} else if (seta_reuse[k].indx == drc_indx && seta_reuse[k].state != 2 && seta_reuse[k].state != 0) {
			/* the region (if any) is too small: a new worst-case one at the end */
			reuse_pos = *code_pos; reuse_cap = need; reuse_slot_k = k; ++seta_reuse_slack;
		} else {
			reuse_pos = *code_pos;
		}
	}
#define code_pos emit_pos
#endif

	u32 *icache_ptr = &drc_code[*code_pos];
    u32 *emission_start = icache_ptr;
#if defined(MERCURYGX2_SETA_DCACHE) && defined(MERCURYGX2_SLAVE_CORE)
#error SLAVE_CORE does not model the SH-2 cache (SETA_DCACHE)
#endif
#ifdef MERCURYGX2_SETA_DCACHE
	/* MercuryGX2: instruction fetch through the SH-2 cache, once per block
	 * entry for the 16-byte lines the block occupies (seta_core.c). */
	{extern int seta_ifetch_on;extern void seta_ifetch_hook(u32,u32);
	 if (seta_ifetch_on) {
		PPCC_ADDIS(3, 0, (addr + 0x8000) >> 16);
		PPCC_ADDI(3, 3, (s16)(addr & 0xFFFF));
		PPCC_ADDI(4, 0, block_data.instr_count * 2);
		PPCC_BL(seta_ifetch_hook);
	 }}
#endif
	//u32 *iblock_arr = iblock;

	u32 reg_count = 1;
	for (u32 i = 0; i < 16; ++i) {
		if ((block_data.ld_regs >> i) & 1) {
			reg_count++;
		}
	}

	for (u32 i = 0; i < block_data.instr_count; ++i) {
		u16 inst = *(inst_ptr++);
		_jit_opcode = inst;
		rn = GP_R((inst >> 8) & 0xF);
		rm = GP_R((inst >> 4) & 0xF);
		//*iblock_arr = (u32) icache_ptr;
		//iblock_arr++;

		switch (ifc_array[i] & 0xFF) {
		//Algebraic/Logical
			case IFC_ILLEGAL:{SH2JIT_ILLEGAL; pc_breakpoint_val = 3;} break;
			case IFC_ADD:    {SH2JIT_ADD;} break;
			case IFC_ADDI:   {SH2JIT_ADDI;} break;
			case IFC_ADDC:   {SH2JIT_ADDC;} break;
			case IFC_ADDV:   {SH2JIT_ADDV;} break;
			case IFC_SUB:    {SH2JIT_SUB;} break;
			case IFC_SUBC:   {SH2JIT_SUBC;} break;
			case IFC_SUBV:   {SH2JIT_SUBV;} break;
			case IFC_AND:    {SH2JIT_AND;} break;
			case IFC_ANDI:   {SH2JIT_ANDI;} break;
			case IFC_ANDM:   {SH2JIT_ANDM; curr_cycles+=2;} break;
			case IFC_OR:     {SH2JIT_OR;} break;
			case IFC_ORI:    {SH2JIT_ORI;} break;
			case IFC_ORM:    {SH2JIT_ORM; curr_cycles+=2;} break;
			case IFC_XOR:    {SH2JIT_XOR;} break;
			case IFC_XORI:   {SH2JIT_XORI;} break;
			case IFC_XORM:   {SH2JIT_XORM; curr_cycles+=2;} break;
			case IFC_ROTCL:  {SH2JIT_ROTCL;} break;
			case IFC_ROTCR:  {SH2JIT_ROTCR;} break;
			case IFC_ROTL:   {SH2JIT_ROTL;} break;
			case IFC_ROTR:   {SH2JIT_ROTR;} break;
			case IFC_SHAL:   {SH2JIT_SHAL;} break;
			case IFC_SHAR:   {SH2JIT_SHAR;} break;
			case IFC_SHLL:   {SH2JIT_SHLL;} break;
			case IFC_SHLL2:  {SH2JIT_SHLL2;} break;
			case IFC_SHLL8:  {SH2JIT_SHLL8;} break;
			case IFC_SHLL16: {SH2JIT_SHLL16;} break;
			case IFC_SHLR:   {SH2JIT_SHLR;} break;
			case IFC_SHLR2:  {SH2JIT_SHLR2;} break;
			case IFC_SHLR8:  {SH2JIT_SHLR8;} break;
			case IFC_SHLR16: {SH2JIT_SHLR16;} break;
			case IFC_NOT:    {SH2JIT_NOT;} break;
			case IFC_NEG:    {SH2JIT_NEG;} break;
			case IFC_NEGC:   {SH2JIT_NEGC;} break;
			case IFC_DT:     {SH2JIT_DT;} break;
			case IFC_EXTSB:  {SH2JIT_EXTSB;} break;
			case IFC_EXTSW:  {SH2JIT_EXTSW;} break;
			case IFC_EXTUB:  {SH2JIT_EXTUB;} break;
			case IFC_EXTUW:  {SH2JIT_EXTUW;} break;
		//Mult and Division
			case IFC_DIV0S: {SH2JIT_DIV0S;} break;
			case IFC_DIV0U: {SH2JIT_DIV0U;} break;
			case IFC_DIV1:  {SH2JIT_DIV1;} break;
			case IFC_DMULS: {SH2JIT_DMULS; curr_cycles++;} break;
			case IFC_DMULU: {SH2JIT_DMULU; curr_cycles++;} break;
			case IFC_MACL:  {SH2JIT_MACL; curr_cycles+=SETA_CYC_MAC;} break;
			case IFC_MACW:  {SH2JIT_MACW; curr_cycles+=SETA_CYC_MAC;} break;
			case IFC_MULL:  {SH2JIT_MULL; curr_cycles++;} break;
			case IFC_MULS:  {SH2JIT_MULS;} break;
			case IFC_MULU:  {SH2JIT_MULU;} break;
		//Set and Clear
			case IFC_CLRMAC: {SH2JIT_CLRMAC;} break;
			case IFC_CLRT:   {SH2JIT_CLRT;} break;
			case IFC_SETT:   {SH2JIT_SETT;} break;
		//Compare
			case IFC_CMPEQ:  {SH2JIT_CMPEQ;} break;
			case IFC_CMPGE:  {SH2JIT_CMPGE;} break;
			case IFC_CMPGT:  {SH2JIT_CMPGT;} break;
			case IFC_CMPHI:  {SH2JIT_CMPHI;} break;
			case IFC_CMPHS:  {SH2JIT_CMPHS;} break;
			case IFC_CMPPL:  {SH2JIT_CMPPL;} break;
			case IFC_CMPPZ:  {SH2JIT_CMPPZ;} break;
			case IFC_CMPSTR: {SH2JIT_CMPSTR;} break;
			case IFC_CMPIM:  {SH2JIT_CMPIM;} break;
		//Load and Store
			case IFC_LDCSR:    {SH2JIT_LDCSR;} break;
			case IFC_LDCGBR:   {SH2JIT_LDCGBR;} break;
			case IFC_LDCVBR:   {SH2JIT_LDCVBR;} break;
			case IFC_LDCMSR:   {SH2JIT_LDCMSR; curr_cycles+=2;} break;
			case IFC_LDCMGBR:  {SH2JIT_LDCMGBR; curr_cycles+=2;} break;
			case IFC_LDCMVBR:  {SH2JIT_LDCMVBR; curr_cycles+=2;} break;
			case IFC_LDSMACH:  {SH2JIT_LDSMACH;} break;
			case IFC_LDSMACL:  {SH2JIT_LDSMACL;} break;
			case IFC_LDSPR:    {SH2JIT_LDSPR;} break;
			case IFC_LDSMMACH: {SH2JIT_LDSMMACH;} break;
			case IFC_LDSMMACL: {SH2JIT_LDSMMACL;} break;
			case IFC_LDSMPR:   {SH2JIT_LDSMPR;} break;
			case IFC_STCSR:    {SH2JIT_STCSR;} break;
			case IFC_STCGBR:   {SH2JIT_STCGBR;} break;
			case IFC_STCVBR:   {SH2JIT_STCVBR;} break;
			case IFC_STCMSR:   {SH2JIT_STCMSR;  curr_cycles++;} break;
			case IFC_STCMGBR:  {SH2JIT_STCMGBR; curr_cycles++;} break;
			case IFC_STCMVBR:  {SH2JIT_STCMVBR; curr_cycles++;} break;
			case IFC_STSMACH:  {SH2JIT_STSMACH;} break;
			case IFC_STSMACL:  {SH2JIT_STSMACL;} break;
			case IFC_STSPR:    {SH2JIT_STSPR;} break;
			case IFC_STSMMACH: {SH2JIT_STSMMACH;} break;
			case IFC_STSMMACL: {SH2JIT_STSMMACL;} break;
			case IFC_STSMPR:   {SH2JIT_STSMPR;} break;
		//Move Data
			case IFC_MOV:    {SH2JIT_MOV;} break;
			case IFC_MOVBS:  {SH2JIT_MOVBS;} break;
			case IFC_MOVWS:  {SH2JIT_MOVWS;} break;
			case IFC_MOVLS:  {SH2JIT_MOVLS;} break;
			case IFC_MOVBL:  {SH2JIT_MOVBL;} break;
			case IFC_MOVWL:  {SH2JIT_MOVWL;} break;
			case IFC_MOVLL:  {SH2JIT_MOVLL;} break;
			case IFC_MOVBM:  {SH2JIT_MOVBM;} break;
			case IFC_MOVWM:  {SH2JIT_MOVWM;} break;
			case IFC_MOVLM:  {SH2JIT_MOVLM;} break;
			case IFC_MOVBP:  {SH2JIT_MOVBP;} break;
			case IFC_MOVWP:  {SH2JIT_MOVWP;} break;
			case IFC_MOVLP:  {SH2JIT_MOVLP;} break;
			case IFC_MOVBS0: {SH2JIT_MOVBS0;} break;
			case IFC_MOVWS0: {SH2JIT_MOVWS0;} break;
			case IFC_MOVLS0: {SH2JIT_MOVLS0;} break;
			case IFC_MOVBL0: {SH2JIT_MOVBL0;} break;
			case IFC_MOVWL0: {SH2JIT_MOVWL0;} break;
			case IFC_MOVLL0: {SH2JIT_MOVLL0;} break;
			case IFC_MOVI:   {SH2JIT_MOVI;} break;
			case IFC_MOVWI:  {SH2JIT_MOVWI;} break;
			case IFC_MOVLI:  {SH2JIT_MOVLI;} break;
			case IFC_MOVBLG: {SH2JIT_MOVBLG;} break;
			case IFC_MOVWLG: {SH2JIT_MOVWLG;} break;
			case IFC_MOVLLG: {SH2JIT_MOVLLG;} break;
			case IFC_MOVBSG: {SH2JIT_MOVBSG;} break;
			case IFC_MOVWSG: {SH2JIT_MOVWSG;} break;
			case IFC_MOVLSG: {SH2JIT_MOVLSG;} break;
			case IFC_MOVBS4: {SH2JIT_MOVBS4;} break;
			case IFC_MOVWS4: {SH2JIT_MOVWS4;} break;
			case IFC_MOVLS4: {SH2JIT_MOVLS4;} break;
			case IFC_MOVBL4: {SH2JIT_MOVBL4;} break;
			case IFC_MOVWL4: {SH2JIT_MOVWL4;} break;
			case IFC_MOVLL4: {SH2JIT_MOVLL4;} break;
			case IFC_MOVA:   {SH2JIT_MOVA;} break;
			case IFC_MOVT:   {SH2JIT_MOVT;} break;
		//Branch and Jumps
			case IFC_BF:	{SH2JIT_BF;  curr_cycles+=2;} break; //cycles for branch not taken are calculated inside
			case IFC_BFS:	{SH2JIT_BFS; curr_cycles+=1;} break; //cycles for branch not taken are calculated inside
			case IFC_BRA:	{SH2JIT_BRA; curr_cycles++;} break;
			case IFC_BRAF:	{SH2JIT_BRAF; curr_cycles++;} break;
			case IFC_BSR:	{SH2JIT_BSR;  curr_cycles++;} break;
			case IFC_BSRF:	{SH2JIT_BSRF; curr_cycles++;} break;
			case IFC_BT:	{SH2JIT_BT;  curr_cycles+=2;} break; //cycles for branch not taken are calculated inside
			case IFC_BTS:	{SH2JIT_BTS; curr_cycles+=1;} break; //cycles for branch not taken are calculated inside
			case IFC_JMP:	{SH2JIT_JMP; curr_cycles++;} break;
			case IFC_JSR:	{SH2JIT_JSR; curr_cycles++;} break;
			case IFC_RTE:	{SH2JIT_RTE; curr_cycles+=3;} break;
			case IFC_RTS:	{SH2JIT_RTS; curr_cycles++;} break;
		//Other
			case IFC_NOP:	{SH2JIT_NOP;} break;
			case IFC_SLEEP:	{SH2JIT_SLEEP; curr_cycles+=2;} break;
			case IFC_SWAPB:	{SH2JIT_SWAPB;} break;
			case IFC_SWAPW:	{SH2JIT_SWAPW;} break;
			case IFC_TAS:	{SH2JIT_TAS; curr_cycles+=SETA_CYC_TAS;} break;
			case IFC_TRAPA:	{SH2JIT_TRAPA; curr_cycles+=SETA_CYC_TRAPA;} break;
			case IFC_TST:	{SH2JIT_TST;} break;
			case IFC_TSTI:	{SH2JIT_TSTI;} break;
			case IFC_TSTM:	{SH2JIT_TSTM; curr_cycles+=2;} break;
			case IFC_XTRCT:	{SH2JIT_XTRCT;} break;
		}
#ifdef MERCURYGX2_SETA_STORE_RUNS
		/* Blocks continue past stores. A store that invalidated compiled code
		 * (runtime.c sets smc_exit) leaves at the next instruction with this
		 * instruction's cycles, as the former store boundary did. Delay slots
		 * and the last instruction end the block anyway. */
		if (seta_is_store(inst) && !(ifc_array[i] & IFC_IS_DELAY) && i + 1 < block_data.instr_count) {
			const u32 next_pc = curr_pc + 2;
			PPCC_LWZ(GP_TMP, GP_CTX, offsetof(SH2, smc_exit));
			PPCC_CMPI(0, GP_TMP, 0);
			PPCC_BCT(2, 8);										/* flag clear: skip the 7-word exit */
			PPCC_ADDI(GP_TMP, 0, 0);
			PPCC_STW(GP_TMP, GP_CTX, offsetof(SH2, smc_exit));
			PPCC_ADDIS(GP_PC, 0, next_pc >> 16);
			PPCC_ORI(GP_PC, GP_PC, next_pc);
			PPCE_SAVE(GP_PC, pc);
			PPCC_ADDI(3, 0, curr_cycles + 1);
			PPCC_B(SETA_END_TEST);
		}
#endif
		curr_pc += 2;
		++curr_cycles;	//At least one cycle
	}

    if(seta_linear) {PPCC_ADDIS(GP_PC,0,curr_pc>>16);PPCC_ORI(GP_PC,GP_PC,curr_pc);PPCE_SAVE(GP_PC,pc);}
#ifdef MERCURYGX2_SETA_LDC_IRQ
	if (seta_ldc) {
		/* PC (curr_pc) was stored above; never linked, see seta_ldc. */
		PPCC_ADDI(3, 0, curr_cycles);
		PPCC_B(SETA_LDC_TEST);
	} else
#endif
#if 1
	if (block_data.entry_addr) {
#else
	if (0) {
#endif
		//block is idle then set cycles to zero and return
		PPCC_ADDI(GP_TMP, 0, 0);
		PPCE_SAVE(GP_TMP, cycles);
		PPCC_B(jit_exit); //Stop excecution
	} else if (block_data.dest_addr) {
		//Block jumps to a known address (TODO: loops back for now, should apply to all PC relative jumps)
		u32 sector = ((block_data.dest_addr >> 23) & 0xC) | ((block_data.dest_addr >> 20) & 0x2);
		sector = (((0x8FF5 << sector) << 5) & 0x180000);
		u32 drc_indx = ((block_data.dest_addr >> 1) & 0x7FFFF) | sector;
		u32 blk_address = (u32) &drc_blocks[drc_indx];
		PPCC_ADDIS(4, 0, (blk_address) >> 16);	/*Set high imm 16 bits */ \
		PPCC_ORI(4, 4, blk_address);			/*Set low imm 16 bits */ \
		PPCC_ADDI(3, 0, curr_cycles); //Return cycles in block
		SETA_KNOWN_END //End block with known jump address
	}
#ifdef MERCURYGX2_SETA_LINKS
	else if (seta_linear) {
		/* The PC just stored is curr_pc: link to its index like a known jump. */
		u32 sector = ((curr_pc >> 23) & 0xC) | ((curr_pc >> 20) & 0x2);
		sector = (((0x8FF5 << sector) << 5) & 0x180000);
		u32 drc_indx = ((curr_pc >> 1) & 0x7FFFF) | sector;
		u32 blk_address = (u32) &drc_blocks[drc_indx];
		PPCC_ADDIS(4, 0, (blk_address) >> 16);
		PPCC_ORI(4, 4, blk_address);
		PPCC_ADDI(3, 0, curr_cycles);
		SETA_KNOWN_END
	}
#endif
	else {
		PPCC_ADDI(3, 0, curr_cycles); //Return cycles in block
		PPCC_B(SETA_END_TEST); //End block
	}



	/* Fill block code */
	blk = (u32) &drc_code[*code_pos];
	s32 len = ((u8*) icache_ptr - (u8*) blk);
	u32 iblock_pos = ((u32) blk) & ~0x1F;
	(void)iblock_pos;
#ifdef MERCURYGX2_SETA_REUSE
	if (reuse_slot_k < SETA_REUSE_SLOTS && (u32)(len >> 2) > (reuse_cap ? reuse_cap : seta_reuse[reuse_slot_k].cap)) {
		/* Never expected (the size is the arena's own worst case): the code
		 * ran past its region in the mirror, so start a clean arena and
		 * compile again without reuse. */
		++seta_reuse_overflow;
		HashClearAll();
		return _jit_GenBlock(addr);
	}
#ifdef MERCURYGX2_SETA_VERSIONS
	if (ver_k < SETA_VER_SLOTS && (u32)(len >> 2) > ver_cap) { /* same guard for a version region */
		++seta_reuse_overflow;
		HashClearAll();
		return _jit_GenBlock(addr);
	}
#endif
#endif
    if (!seta_publish(emission_start, (unsigned)len)) return (u32)jit_exit;
    blk = seta_rx(emission_start);
#ifdef MERCURYGX2_SLAVE_CORE
    if (seta_spec_compile) {extern void seta_spec_mark_source(u32,unsigned);seta_spec_mark_source(addr, block_data.instr_count * 2);}
    else
#endif
    seta_mark_source(addr, block_data.instr_count * 2);
	drc_blocks[drc_indx] = blk;
#ifdef MERCURYGX2_SETA_REUSE
#undef code_pos
#ifdef MERCURYGX2_SETA_VERSIONS
	if (ver_k < SETA_VER_SLOTS) {
		struct seta_version *v = &seta_ver[ver_k].v[ver_j];
		if (ver_end) { v->pos = drc_code_pos; v->cap = ver_cap; drc_code_pos += ver_cap; }
		v->blk = blk; v->addr = addr; v->count = block_data.instr_count;
		memcpy(v->w, ver_words, block_data.instr_count * 2);
		if (ver_grow) ++seta_ver[ver_k].used;
		++seta_ver_stores; seta_ver[ver_k].stamp = ++seta_ver_clock;
	} else
#endif
	if (reuse_slot_k < SETA_REUSE_SLOTS) {
		if (reuse_cap) { /* new region at the end of the arena, worst-case size */
			seta_reuse[reuse_slot_k].pos = drc_code_pos; seta_reuse[reuse_slot_k].cap = reuse_cap;
			drc_code_pos += reuse_cap;
		}
		seta_reuse[reuse_slot_k].state = 2;
	} else {
		drc_code_pos += len >> 2;
	}
#else
	*code_pos += len >> 2;
#endif

	return blk;
}


void sh2_DrcInit(void)
{
	if (!drc_code) {
		drc_code = seta_code_buffer();
	}
	if (!drc_blocks) {
		drc_blocks = seta_block_table();
	}
	HashClearAll();
}

void sh2_DrcReset(void)
{
	//Clears all hash code
	HashClearAll();
}

inline void HashWRAMClearKey16(u32 addr)
{
	drc_blocks[addr >> 1] = (u32) _jit_GenBlock;
}

inline void HashWRAMClearKey32(u32 addr)
{
	u32 i = addr >> 1;
	drc_blocks[i+1] = (drc_blocks[i] = (u32) _jit_GenBlock);
}

u32 HashGet(u32 addr)
{
	//DEBUG..
//	pc_prev[pc_prev_pos] = addr;
//	pc_prev_pos = (pc_prev_pos+1) & (MAX_PREV-1);
//
//	if (addr == 0x060C0252) {
//		pc_breakpoint_val = addr;
//	}
//test bios entries
	//u32 addr_prev = pc_prev[(pc_prev_pos-1) & (MAX_PREV-1)];
	//address is in bios but previous is not
	//if (((key & 0x0FFFFFFF) <= 0x000FFFFF)
	//	&& ((addr_prev & 0x0FFFFFFF) > 0x000FFFFF)) {
	//	bios_entries[bios_entries_num] = key;
	//	bios_entries_num++;
	//}

	//if (key == 0x000002ac) {
	//if (key == pc_breakpoint) {
	//	pc_breakpoint_val = 0xF;
	//}
	//if (key == 0x000050ea) {
	//	//800308c4
	//	HashClearAll();
	//}
	//u32 sector = 0;
	//switch ((addr >> 21) & 0x31) {
	//	case 0x01: sector = 0x080000; break;
	//	case 0x10: sector = 0x100000; break;
	//	case 0x30: sector = 0x180000; break;
	//	case 0x31: sector = 0x180000; break;
	//}
	//u32 sector = (0x30240000 >> 1) >> ((((addr >> 21) & 1) | ((addr >> 24) & 6)) << 1);
	u32 sector =  ((addr >> 23) & 0xC) | ((addr >> 20) & 0x2);
	sector = (((0x8FF5 << sector) << 5) & 0x180000);
	u32 i = ((addr >> 1) & 0x7FFFF) | sector;
	//u32 i = (((key >> 1) & 0x7FFFF) | ((key >> 6) & 0x180000)) & (BLOCK_ARR_SIZE - 1);
//
	//if (drc_blocks[i] & 1) { // consider not compiled block
	//	return (u32) _jit_GenBlock;
	//	//pc_breakpoint_val = key;
	//}
	//drc_code_pos = 0;
	return seta_lookup(addr, i);
}

void HashClearRange(u32 start_addr, u32 len)
{
	if((start_addr&0xDFF00000)!=0x200000&&(start_addr&0xDE000000)!=0x6000000) return;

	//u32 i;
	//u32 real_len = ((start_addr & 0xFFFF) + len) >> 1;
	//start_addr &= ~0xFFFF;
	u32 end_addr = start_addr + len;
	// Ignore non-RAM regions
	//Don't need to check 2nd byte
	//u32 str = (((start_addr >> 1) & 0x7FFFF) | ((start_addr >> 6) & 0x180000)) & (BLOCK_ARR_SIZE - 1);
	////u32 end = (((end_addr >> 1) & 0x7FFFF) | ((end_addr >> 6) & 0x180000)) & (BLOCK_ARR_SIZE - 1);
	//u32 *bs = (u32*) &drc_blocks[str];
	//u32 *be = (u32*) &drc_blocks[str + real_len];
	//do {
	//	*bs = (u32) _jit_GenBlock;
	//	bs++;
	//} while (bs < be);
	//	u32 sector = 0;
	//	switch ((start_addr >> 21) & 0x31) {
	//		case 0x01: sector = 0x080000; break;
	//		case 0x10: sector = 0x100000; break;
	//		case 0x30: sector = 0x180000; break;
	//		case 0x31: sector = 0x180000; break;
	//	}
	u32 sector =  ((start_addr >> 23) & 0xC) | ((start_addr >> 20) & 0x2);
	sector = (((0x8FF5 << sector) << 5) & 0x180000);
	for (u32 addr = start_addr; addr <= end_addr; addr+=2) {
		//u32 sector = (0x30240000 >> 1) >> ((((addr >> 21) & 1) | ((addr >> 24) & 6)) << 1);
		u32 i = ((addr >> 1) & 0x7FFFF) | sector;
		drc_blocks[i] = (u32) _jit_GenBlock;
	}
}

void HashClearAll(void)
{
#ifdef MERCURYGX2_SLAVE_CORE
	/* Always the master table (drc_blocks is the speculative one while a
	 * speculative block compiles); seta_clear_sources resets the speculative
	 * table and sources, whose code region starts over too. */
	u32 *const master = seta_block_table();
	for (u32 i = 0; i < BLOCK_ARR_SIZE; ++i) {
		master[i] = (u32) _jit_GenBlock;
	}
	spec_code_pos = SETA_MASTER_WORDS;
#else
	for (u32 i = 0; i < BLOCK_ARR_SIZE; ++i) {
		drc_blocks[i] = (u32) _jit_GenBlock;
	}
#endif
	drc_code_pos = 0;
#ifdef MERCURYGX2_SETA_REUSE
	seta_reuse_clear();
#endif
#ifdef MERCURYGX2_SETA_VERSIONS
	seta_ver_clear();
#endif
    seta_clear_sources();
}
#ifdef MERCURYGX2_SLAVE_CORE
/* Main (codegen) thread, while the slave worker is idle. */
u32 seta_spec_compile_block(u32 pc)
{
	u32 *const saved = drc_blocks;
	drc_blocks = seta_spec_table;seta_spec_compile = 1;
	const u32 block = _jit_GenBlock(pc);
	seta_spec_compile = 0;drc_blocks = saved;
	return block;
}
#endif



// BIOS CODE PPC TO SSH
//Wrong between drc_code_pos
//Wrong after 0x0600977e SH2
// between  0x0601C6DA last new addr befor error
// PPC 80b124f4 -> SH2 060034ac

//Both the interpreter and the dynarec
//reach teh 06000952 PC address
