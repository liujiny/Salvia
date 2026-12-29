static UINT32 opINCB(void) /* TRUSTED */
{
	UINT8 appb;
	modAdd=PC+1;
	modDim=0;

	amLength1=ReadAMAddress();

	if (amFlag)
		appb=(UINT8)v60.reg[amOut];
	else
		appb=MemRead8(amOut);

	ADDB(appb, 1);

	if (amFlag)
		SETREG8(v60.reg[amOut], appb);
	else
		MemWrite8(amOut, appb);

	return amLength1+1;
}

static UINT32 opINCH(void) /* TRUSTED */
{
	UINT16 apph;
	modAdd=PC+1;
	modDim=1;

	amLength1=ReadAMAddress();

	if (amFlag)
		apph=(UINT16)v60.reg[amOut];
	else
		apph=MemRead16(amOut);

	ADDW(apph, 1);

	if (amFlag)
		SETREG16(v60.reg[amOut], apph);
	else
		MemWrite16(amOut, apph);

	return amLength1+1;
}

static UINT32 opINCW(void) /* TRUSTED */
{
	UINT32 appw;
	modAdd=PC+1;
	modDim=2;

	amLength1=ReadAMAddress();

	if (amFlag)
		appw=v60.reg[amOut];
	else
		appw=MemRead32(amOut);

	ADDL(appw, 1);

	if (amFlag)
		v60.reg[amOut]=appw;
	else
		MemWrite32(amOut,appw);

	return amLength1+1;
}

static UINT32 opDECB(void) /* TRUSTED */
{
	UINT8 appb;
	modAdd=PC+1;
	modDim=0;

	amLength1=ReadAMAddress();

	if (amFlag)
		appb=(UINT8)v60.reg[amOut];
	else
		appb=MemRead8(amOut);

	SUBB(appb, 1);

	if (amFlag)
		SETREG8(v60.reg[amOut], appb);
	else
		MemWrite8(amOut, appb);

	return amLength1+1;
}

static UINT32 opDECH(void) /* TRUSTED */
{
	UINT16 apph;
	modAdd=PC+1;
	modDim=1;

	amLength1=ReadAMAddress();

	if (amFlag)
		apph=(UINT16)v60.reg[amOut];
	else
		apph=MemRead16(amOut);

	SUBW(apph, 1);

	if (amFlag)
		SETREG16(v60.reg[amOut], apph);
	else
		MemWrite16(amOut, apph);

	return amLength1+1;
}

static UINT32 opDECW(void) /* TRUSTED */
{
	UINT32 appw;
	modAdd=PC+1;
	modDim=2;

	amLength1=ReadAMAddress();

	if (amFlag)
		appw=v60.reg[amOut];
	else
		appw=MemRead32(amOut);

	SUBL(appw, 1);

	if (amFlag)
		v60.reg[amOut]=appw;
	else
		MemWrite32(amOut,appw);

	return amLength1+1;
}

static UINT32 opJMP(void) /* TRUSTED */
{
	modAdd=PC+1;
	modDim=0;

	// Read the address of the operand
	ReadAMAddress();

	// It cannot be a register!!
	assert(amFlag==0);

	// Jump there
	PC=amOut;
	ChangePC(PC);

	return 0;
}

static UINT32 opJSR(void) /* TRUSTED */
{
	modAdd=PC + 1;
	modDim=0;

	// Read the address of the operand
	amLength1=ReadAMAddress();

	// It cannot be a register!!
	assert(amFlag==0);

	// Save NextPC into the stack
	SP -= 4;
	MemWrite32(SP, PC + amLength1 + 1);

	// Jump there
	PC=amOut;
	ChangePC(PC);

	return 0;
}

static UINT32 opPREPARE(void)	/* somewhat TRUSTED */
{
	modAdd=PC+1;
	modDim=2;

	// Read the operand
	amLength1=ReadAM();

	// step 1: save frame pointer on the stack
	SP -= 4;
	MemWrite32(SP, FP);

	// step 2: FP = new SP
	FP = SP;

	// step 3: SP -= operand
	SP -= amOut;

	return amLength1 + 1;
}

static UINT32 opRET(void) /* TRUSTED */
{
	modAdd=PC + 1;
	modDim=2;

	// Read the operand
	ReadAM();

	// Read return address from stack
	PC=MemRead32(SP);
	SP+=4;
	ChangePC(PC);

	// Restore AP from stack
	AP=MemRead32(SP);
	SP+=4;

	// Skip stack frame
	SP += amOut;

	return 0;
}

static UINT32 opTRAP(void)
{
	UINT32 oldPSW;

	modAdd=PC + 1;
	modDim=0;

	// Read the operand
	amLength1=ReadAM();

	// Normalize the flags
	NORMALIZEFLAGS();

	switch ((amOut >> 4) & 0xF)
	{
	case 0:
		if (!_OV) return amLength1+1;
		else break;
	case 1:
		if (_OV) return amLength1+1;
		else break;
	case 2:
		if (!_CY) return amLength1+1;
		else break;
	case 3:
		if (_CY) return amLength1+1;
		else break;
	case 4:
		if (!_Z) return amLength1+1;
		else break;
	case 5:
		if (_Z) return amLength1+1;
		else break;
	case 6:
		if (!(_CY | _Z)) return amLength1+1;
		else break;
	case 7:
		if ((_CY | _Z)) return amLength1+1;
		else break;
	case 8:
		if (!_S) return amLength1+1;
		else break;
	case 9:
		if (_S) return amLength1+1;
		else break;
	case 10:
		break;
	case 11:
		return amLength1+1;
	case 12:
		if (!(_S^_OV)) return amLength1+1;
		else break;
	case 13:
		if ((_S^_OV)) return amLength1+1;
		else break;
	case 14:
		if (!((_S^_OV)|_Z)) return amLength1+1;
		else break;
	case 15:
		if (((_S^_OV)|_Z)) return amLength1+1;
		else break;
	}

	oldPSW = v60_update_psw_for_exception(0, 0);

	// Issue the software trap with interrupts
	SP -= 4;
	MemWrite32(SP, EXCEPTION_CODE_AND_SIZE(0x3000 + 0x100 * (amOut&0xF), 4));

	SP -= 4;
	MemWrite32(SP, oldPSW);

	SP -= 4;
	MemWrite32(SP, PC + amLength1 + 1);

	PC = GETINTVECT(48 + (amOut&0xF));
	ChangePC(PC);

	return 0;
}

static UINT32 opRETIU(void) /* TRUSTED */
{
	UINT32 newPSW;
	modAdd=PC + 1;
	modDim=1;

	// Read the operand
	ReadAM();

	// Restore PC and PSW from stack
	PC = MemRead32(SP);
	SP += 4;
	ChangePC(PC);

	newPSW = MemRead32(SP);
	SP += 4;

	// Destroy stack frame
	SP += amOut;

	v60WritePSW(newPSW);

	return 0;
}

static UINT32 opRETIS(void)
{
	UINT32 newPSW;

	modAdd=PC + 1;
	modDim=1;

	// Read the operand
	ReadAM();

	// Restore PC and PSW from stack
	PC = MemRead32(SP);
	SP += 4;
	ChangePC(PC);

	newPSW = MemRead32(SP);
	SP += 4;

	// Destroy stack frame
	SP += amOut;

	v60WritePSW(newPSW);

	return 0;
}

static UINT32 opSTTASK(void)
{
	int i;
	UINT32 adr;

	modAdd=PC + 1;
	modDim=2;

	amLength1 = ReadAM();

	adr = TR;

	v60WritePSW(v60ReadPSW() | 0x10000000);
	v60SaveStack();

	MemWrite32(adr, TKCW);
	adr += 4;
	if(SYCW & 0x100) {
		MemWrite32(adr, L0SP);
		adr += 4;
	}
	if(SYCW & 0x200) {
		MemWrite32(adr, L1SP);
		adr += 4;
	}
	if(SYCW & 0x400) {
		MemWrite32(adr, L2SP);
		adr += 4;
	}
	if(SYCW & 0x800) {
		MemWrite32(adr, L3SP);
		adr += 4;
	}

	// 31 registers supported, _not_ 32
	for(i=0; i<31; i++)
		if(amOut & (1<<i)) {
			MemWrite32(adr, v60.reg[i]);
			adr += 4;
		}

	// #### Ignore the virtual addressing crap.

	return amLength1 + 1;
}

static UINT32 opGETPSW(void)
{
	modAdd=PC + 1;
	modDim=2;
	modWriteValW=v60ReadPSW();

	// Write PSW to the operand
	amLength1=WriteAM();

	return amLength1 + 1;
}

static UINT32 opTASI(void)
{
	UINT8 appb;
	modAdd=PC + 1;
	modDim=0;

	// Load the address of the operand
	amLength1=ReadAMAddress();

	// Load UINT8 from the address
	if (amFlag)
		appb=(UINT8)v60.reg[amOut&0x1F];
	else
		appb=MemRead8(amOut);

	// Set the flags for SUB appb,FF
	SUBB(appb, 0xff);

	// Write FF in the operand
	if (amFlag)
		SETREG8(v60.reg[amOut&0x1F], 0xFF);
	else
		MemWrite8(amOut,0xFF);

	return amLength1 + 1;
}

static UINT32 opCLRTLB(void)
{
	modAdd=PC+1;
	modDim=2;

	// Read the operand
	amLength1=ReadAM();

	// @@@ TLB not yet emulated

	return amLength1 + 1;
}

static UINT32 opPOPM(void)
{
	int i;

	modAdd=PC+1;
	modDim=2;

	// Read the bit register list
	amLength1=ReadAM();

	for (i=0;i<31;i++)
		if (amOut & (1<<i))
		{
			v60.reg[i] = MemRead32(SP);
			SP += 4;
		}

	if (amOut & (1<<31))
	{
		v60WritePSW((v60ReadPSW() & 0xffff0000) | MemRead16(SP));
		SP += 4;
	}

	return amLength1 + 1;
}

static UINT32 opPUSHM(void)
{
	int i;

	modAdd=PC+1;
	modDim=2;

	// Read the bit register list
	amLength1=ReadAM();

	if (amOut & (1<<31))
	{
		SP -= 4;
		MemWrite32(SP,v60ReadPSW());
	}

	for (i=0;i<31;i++)
		if (amOut & (1<<(30-i)))
		{
			SP -= 4;
			MemWrite32(SP,v60.reg[(30-i)]);
		}


	return amLength1 + 1;
}

#if defined(_XBOX) || defined(__PS3__) || defined(__PSL1GHT__)
#ifndef page_shift
#define page_shift 11
#endif
static int v60SkipTestWaitLoop(void)
{
	UINT32 pc, offset, page, next_off, addr, sz;
	const UINT8 *code;
	UINT8 bop, mv;
	int taken;

	if (modM != 0 || v60_ICount < 16 || v60.end_run || v60.irq_line != CLEAR_LINE)
		return 0;
	if ((address_mask & page_mask) != page_mask)
		return 0;
	pc = PC & address_mask;
	offset = pc & page_mask;
	page = pc >> page_shift;
	code = mem[0][page];
	next_off = 1u + amLength1;
	if (!code || code != mem[2][page] || offset + next_off + 2u > page_mask)
		return 0;
	code += offset;

	/* Following instruction must be a 2-byte Bcond8 jumping directly back to PC. */
	bop = code[next_off];
	if ((bop & 0xf0u) != 0x60u)
		return 0;
	if ((INT8)code[next_off + 1u] != -(INT8)next_off)
		return 0;

	/* TESTB/H/W always clears _CY and _OV; verify the branch is actually taken. */
	taken = 0;
	switch (bop) {
		case 0x64: taken = (_Z != 0); break;             /* BE8  */
		case 0x65: taken = (_Z == 0); break;             /* BNE8 */
		case 0x66: taken = (_Z != 0); break;             /* BNH8 (_CY==0) */
		case 0x67: taken = (_Z == 0); break;             /* BH8  (_CY==0) */
		case 0x68: taken = (_S != 0); break;             /* BN8  */
		case 0x69: taken = (_S == 0); break;             /* BP8  */
		case 0x6c: taken = (_S != 0); break;             /* BLT8 (_OV==0) */
		case 0x6d: taken = (_S == 0); break;             /* BGE8 (_OV==0) */
		case 0x6e: taken = ((_S | _Z) != 0); break;      /* BLE8 (_OV==0) */
		case 0x6f: taken = ((_S | _Z) == 0); break;      /* BGT8 (_OV==0) */
		default: return 0;
	}
	if (!taken)
		return 0;

	/* Recompute operand address for pure read-only modM==0 addressing modes. */
	addr = 0;
	mv = code[1];
	switch (mv >> 5) {
		case 0: /* disp8[reg] */
			if (amLength1 != 2u) return 0;
			addr = v60.reg[mv & 31u] + (INT32)(INT8)code[2];
			break;
		case 1: /* disp16[reg] */
			if (amLength1 != 3u) return 0;
			addr = v60.reg[mv & 31u] + (INT32)(INT16)((UINT16)code[2] | ((UINT16)code[3] << 8));
			break;
		case 2: /* disp32[reg] */
			if (amLength1 != 5u) return 0;
			addr = v60.reg[mv & 31u] + ((UINT32)code[2] | ((UINT32)code[3] << 8) | ((UINT32)code[4] << 16) | ((UINT32)code[5] << 24));
			break;
		case 3: /* [reg] */
			if (amLength1 != 1u) return 0;
			addr = v60.reg[mv & 31u];
			break;
		case 7:
			if (mv == 0xf3 && amLength1 == 5u) { /* Direct Address [abs32] */
				addr = (UINT32)code[2] | ((UINT32)code[3] << 8) | ((UINT32)code[4] << 16) | ((UINT32)code[5] << 24);
				break;
			}
			return 0;
		default:
			return 0;
	}

	sz = (1u << modDim) - 1u;
	addr &= address_mask;
	if (addr < idle_loop_start || addr > idle_loop_end ||
		idle_loop_end - addr < sz || (addr & page_mask) > page_mask - sz ||
		!mem[0][addr >> page_shift])
		return 0;

	v60_ICount -= v60_ICount & ~15;
	return 1;
}
#endif

static UINT32 opTESTB(void) /* TRUSTED */
{
	modAdd=PC+1;
	modDim=0;

	// Read the operand
	amLength1=ReadAM();

	_Z = (amOut == 0);
	_S = ((amOut & 0x80) != 0);
	_CY = 0;
	_OV = 0;

#if defined(_XBOX) || defined(__PS3__) || defined(__PSL1GHT__)
	if (idle_loop_start <= idle_loop_end)
		v60SkipTestWaitLoop();
#endif

	return amLength1 + 1;
}

static UINT32 opTESTH(void) /* TRUSTED */
{
	modAdd=PC+1;
	modDim=1;

	// Read the operand
	amLength1=ReadAM();

	_Z = (amOut == 0);
	_S = ((amOut & 0x8000) != 0);
	_CY = 0;
	_OV = 0;

#if defined(_XBOX) || defined(__PS3__) || defined(__PSL1GHT__)
	if (idle_loop_start <= idle_loop_end)
		v60SkipTestWaitLoop();
#endif

	return amLength1 + 1;
}

static UINT32 opTESTW(void) /* TRUSTED */
{
	modAdd=PC+1;
	modDim=2;

	// Read the operand
	amLength1=ReadAM();

	_Z = (amOut == 0);
	_S = ((amOut & 0x80000000) != 0);
	_CY = 0;
	_OV = 0;

#if defined(_XBOX) || defined(__PS3__) || defined(__PSL1GHT__)
	if (idle_loop_start <= idle_loop_end)
		v60SkipTestWaitLoop();
#endif

	return amLength1 + 1;
}

static UINT32 opPUSH(void)
{
	modAdd=PC+1;
	modDim=2;

	amLength1=ReadAM();

	SP-=4;
	MemWrite32(SP,amOut);

	return amLength1 + 1;
}

static UINT32 opPOP(void)
{
	modAdd=PC+1;
	modDim=2;
	modWriteValW=MemRead32(SP);
	SP+=4;
	amLength1=WriteAM();

	return amLength1 + 1;
}


static UINT32 opINCB_0(void) { modM=0; return opINCB(); }
static UINT32 opINCB_1(void) { modM=1; return opINCB(); }
static UINT32 opINCH_0(void) { modM=0; return opINCH(); }
static UINT32 opINCH_1(void) { modM=1; return opINCH(); }
static UINT32 opINCW_0(void) { modM=0; return opINCW(); }
static UINT32 opINCW_1(void) { modM=1; return opINCW(); }

static UINT32 opDECB_0(void) { modM=0; return opDECB(); }
static UINT32 opDECB_1(void) { modM=1; return opDECB(); }
static UINT32 opDECH_0(void) { modM=0; return opDECH(); }
static UINT32 opDECH_1(void) { modM=1; return opDECH(); }
static UINT32 opDECW_0(void) { modM=0; return opDECW(); }
static UINT32 opDECW_1(void) { modM=1; return opDECW(); }

static UINT32 opJMP_0(void) { modM=0; return opJMP(); }
static UINT32 opJMP_1(void) { modM=1; return opJMP(); }

static UINT32 opJSR_0(void) { modM=0; return opJSR(); }
static UINT32 opJSR_1(void) { modM=1; return opJSR(); }

static UINT32 opPREPARE_0(void) { modM=0; return opPREPARE(); }
static UINT32 opPREPARE_1(void) { modM=1; return opPREPARE(); }

static UINT32 opRET_0(void) { modM=0; return opRET(); }
static UINT32 opRET_1(void) { modM=1; return opRET(); }

static UINT32 opTRAP_0(void) { modM=0; return opTRAP(); }
static UINT32 opTRAP_1(void) { modM=1; return opTRAP(); }

static UINT32 opRETIU_0(void) { modM=0; return opRETIU(); }
static UINT32 opRETIU_1(void) { modM=1; return opRETIU(); }

static UINT32 opRETIS_0(void) { modM=0; return opRETIS(); }
static UINT32 opRETIS_1(void) { modM=1; return opRETIS(); }

static UINT32 opGETPSW_0(void) { modM=0; return opGETPSW(); }
static UINT32 opGETPSW_1(void) { modM=1; return opGETPSW(); }

static UINT32 opTASI_0(void) { modM=0; return opTASI(); }
static UINT32 opTASI_1(void) { modM=1; return opTASI(); }

static UINT32 opCLRTLB_0(void) { modM=0; return opCLRTLB(); }
static UINT32 opCLRTLB_1(void) { modM=1; return opCLRTLB(); }

static UINT32 opPOPM_0(void) { modM=0; return opPOPM(); }
static UINT32 opPOPM_1(void) { modM=1; return opPOPM(); }

static UINT32 opPUSHM_0(void) { modM=0; return opPUSHM(); }
static UINT32 opPUSHM_1(void) { modM=1; return opPUSHM(); }

static UINT32 opTESTB_0(void) { modM=0; return opTESTB(); }
static UINT32 opTESTB_1(void) { modM=1; return opTESTB(); }

static UINT32 opTESTH_0(void) { modM=0; return opTESTH(); }
static UINT32 opTESTH_1(void) { modM=1; return opTESTH(); }

static UINT32 opTESTW_0(void) { modM=0; return opTESTW(); }
static UINT32 opTESTW_1(void) { modM=1; return opTESTW(); }

static UINT32 opPUSH_0(void) { modM=0; return opPUSH(); }
static UINT32 opPUSH_1(void) { modM=1; return opPUSH(); }

static UINT32 opPOP_0(void) { modM=0; return opPOP(); }
static UINT32 opPOP_1(void) { modM=1; return opPOP(); }

static UINT32 opSTTASK_0(void) { modM=0; return opSTTASK(); }
static UINT32 opSTTASK_1(void) { modM=1; return opSTTASK(); }
