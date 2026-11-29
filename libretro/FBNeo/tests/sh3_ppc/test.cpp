// Execute emitted PPC instructions and compare them with the SH3 interpreter.
// No ROMs are needed. Run with run.py under a 32-bit big-endian PowerPC ABI.

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "../../src/cpu/sh4/sh4.cpp"
UINT8 serflash_io_read(){return 0;}
static INT32 quiet(INT32,TCHAR*,...){return 0;}
INT32 (__cdecl *bprintf)(INT32,TCHAR*,...)=quiet;
static INT32 scan_stub(BurnArea*) {return 0;}
INT32 (__cdecl *BurnAcb)(BurnArea*)=scan_stub;
void CpuCheatRegister(INT32,cpu_core_config*){}
static unsigned seed=0x62123456, calls;
static UINT32 rnd(){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
static UINT8 read8(UINT32 a){calls++;return a^0xa5;}
static UINT16 read16(UINT32 a){calls++;return a^0x5aa5;}
static UINT32 read32(UINT32 a){calls++;return a^0x84212345;}
static void write8(UINT32,UINT8){calls++;}
static void write16(UINT32,UINT16){calls++;}
static void write32(UINT32,UINT32){calls++;}
static UINT8 *ram,*saved,*actual;
static void step() {
 UINT16 op;
 if(m_delay){op=sh3_cpu_readop16(m_delay&AM);m_delay=0;m_ppc=m_pc;}
 else {op=sh3_cpu_readop16(m_pc&AM);m_pc+=2;m_ppc=m_pc;}
 execute_one(op);EAT(1);
}
static UINT8 mirror8(UINT32 a){return ram[a&65535];}
static UINT16 mirror16(UINT32 a){return *(UINT16*)(ram+(a&65534));}
static UINT32 mirror32(UINT32 a){if(a==0x0c004000){calls++;EAT(5);}return *(UINT32*)(ram+(a&65532));}
static UINT32 service_ram=0x0c004000, service_pc, service_burn;
static UINT32 service32(UINT32 a) {
 ++calls;
 UINT32 pc=Sh3GetPC(-1);
 if(a==service_ram && (pc==service_pc || pc==service_pc+2))Sh3BurnCycles(service_burn);
 // Include the real handler-visible PC in the read result as well as cycles.
 return *(UINT32*)(ram+(a&65532))^pc;
}
static UINT32 device32(UINT32 a) {
 ++calls;Sh3BurnCycles(service_burn);
 return a^Sh3GetPC(-1); // detect wrong alias masking / delay-slot prologue
}
static unsigned cases,compiled,fallback;
static void check(bool verbose=false) {
 Sh3PpcState before=sh3_ppc_state;
 memcpy(saved,ram,0x10000);
 calls=0;
 bool ran=sh3_drc_run();
 if(ran)compiled++;else fallback++;
 // The public dispatch contract: a guarded partial block requests exactly
 // one interpreted instruction at its updated PC.
 if(!ran)step();
 Sh3PpcState got=sh3_ppc_state;
 unsigned actual_calls=calls;
 memcpy(actual,ram,0x10000);
 sh3_ppc_state=before;memcpy(ram,saved,0x10000);calls=0;
 unsigned watchdog=0;
 while(m_sh4_icount>got.icount && watchdog++<1000)step();
 bool eq=memcmp(&sh3_ppc_state,&got,sizeof(got))==0 && memcmp(ram,actual,0x10000)==0 && calls==actual_calls;
 if(!eq) {
  fprintf(stderr,"FAIL case %u op %04x start %08x consumed %d ran %d calls %u/%u\n",cases,*(UINT16*)(saved+(before.pc&65535)),before.pc,before.icount-got.icount,ran,calls,actual_calls);
  UINT32 *a=(UINT32*)&sh3_ppc_state,*b=(UINT32*)&got,*init=(UINT32*)&before;
  for(unsigned i=0;i<sizeof(got)/4;i++)if(a[i]!=b[i])fprintf(stderr,"word %u before %08x expected %08x got %08x\n",i,init[i],a[i],b[i]);
  for(unsigned i=0;i<0x10000;i++)if(ram[i]!=actual[i]){fprintf(stderr,"RAM %04x expected %02x got %02x\n",i,ram[i],actual[i]);break;}
  FILE *f=fopen("failed-code.bin","wb");fwrite(Sh3Ppc::code,4,Sh3Ppc::used,f);fclose(f);exit(1);
 }
 cases++;
}
static void state(int mode) {
 for(int i=0;i<16;i++)m_r[i]=rnd();
 m_pc=0x0c000100;m_ppc=rnd();m_sr=rnd();m_pr=rnd();m_gbr=0x0c005000;m_mach=rnd();m_macl=rnd();m_ea=rnd();m_delay=0;
 m_sh4_icount=500;sh3_total_cycles=rnd()&0x3fffffff;
 if(mode)for(int i=0;i<16;i++)m_r[i]=(mode==1?0x0c004200:mode==2?0x8c004200:mode==3?0x0c000200:0x10000400)+(rnd()&0xfc);
}
int main() {
 setbuf(stdout,NULL);
 ram=(UINT8*)calloc(1,0x10000);saved=(UINT8*)calloc(1,0x10000);actual=(UINT8*)calloc(1,0x10000);
 Sh3Init(0,102400000,0,0,0,0,0,1,0,1,0);
 // Random addresses must not write real timer/DMA/internal registers: their
 // device state is outside this instruction-level snapshot. Count callbacks
 // throughout the synthetic address space; the game test covers real devices.
 Sh3MapHandler(0,0,0xffffffffu,MAP_READ|MAP_WRITE);
 Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_RAM);
 Sh3MapMemory(ram,0,0xffff,MAP_ROM);
 Sh3SetReadByteHandler(0,read8);Sh3SetReadWordHandler(0,read16);Sh3SetReadLongHandler(0,read32);
 Sh3SetWriteByteHandler(0,write8);Sh3SetWriteWordHandler(0,write16);Sh3SetWriteLongHandler(0,write32);
 Sh3Reset();Sh3Ppc::allocate();
 for(int mode=0;mode<5;mode++) {
  for(unsigned op=0;op<65536;op++) {
   // Only invoke supported opcodes; an arbitrary unsupported instruction
   // may switch banks, trap, read unmapped internal memory or touch the FPU.
   state(mode);UINT16 *p=(UINT16*)(ram+0x100);p[0]=op;p[1]=0xffff;
   Sh3Ppc::Block probe;Sh3Ppc::compile(probe,m_pc,p);
   if(!probe.entry)continue;
   check();
  }
  printf("MODE %d cases %u compiled %u fallback %u\n",mode,cases,compiled,fallback);
 }
 // Independent stack-transfer oracle as well as full interpreter comparison.
 // Exact budgets prove both instructions actually execute natively and keep
 // their distinct 2/3-cycle costs, EA, stack pointer and unchanged SR.
 unsigned gbr_cases=0;
 const UINT32 gbr_values[]={0,1,0x7fffffff,0x80000000,0xffffffff,0xac005000};
 for(int direct=0;direct<2;direct++) {
  if(direct && Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000))return 33;
  for(int n=0;n<16;n++)for(int wr=0;wr<2;wr++)for(unsigned v=0;v<sizeof(gbr_values)/4;v++) {
   state(1);UINT16 *p=(UINT16*)(ram+0x100);
   p[0]=0x4000|(n<<8)|(wr?0x13:0x17);p[1]=0xffff;
   UINT32 old_gbr=gbr_values[v],old_sr=m_sr,old_cycles=sh3_total_cycles;
   m_gbr=old_gbr;m_r[n]=0xac005004;
   UINT32 value=gbr_values[(v+1)%(sizeof(gbr_values)/4)];
   *(UINT32*)(ram+0x5004)=value;
   m_sh4_icount=wr?2:3;unsigned was_compiled=compiled;
   check();++gbr_cases;
   if(compiled!=was_compiled+1 || m_sh4_icount!=0 || m_sr!=old_sr ||
      sh3_total_cycles!=old_cycles+(wr?2:3) || m_ea!=(wr?0xac005000:0xac005004) ||
      m_r[n]!=(wr?0xac005000:0xac005008) || m_gbr!=(wr?old_gbr:value) ||
      (wr && *(UINT32*)(ram+0x5000)!=old_gbr))return 34;
  }
  // Dirty GBR/address slots, all RAM aliases and internal/handler addresses,
  // misalignment, self-modification, delay slots and short cycle admission.
  const UINT32 stacks[]={0x0c005004,0x2c005004,0x4c005004,0x6c005004,
   0x8c005004,0xac005004,0xcc005004,0xec005004,0x10000504,0x0c000108};
  for(int n=0;n<16;n++)for(int wr=0;wr<2;wr++)
  for(unsigned a=0;a<sizeof(stacks)/4;a++)for(int dirty=0;dirty<2;dirty++)
  for(int slot=0;slot<2;slot++)for(int unaligned=0;unaligned<2;unaligned++) {
   state(1);UINT16 *p=(UINT16*)(ram+0x100);
   p[0]=dirty?0x441e:0x0009; // LDC R4,GBR
   p[1]=dirty?(0x7000|(n<<8)|4):0x0009;
   p[2]=slot?0xa008:0x0009;p[3]=0x4000|(n<<8)|(wr?0x13:0x17);
   p[4]=0x0512;p[5]=0xffff; // STC GBR,R5 consumer
   m_r[n]=stacks[a]+unaligned;m_sh4_icount=1+(n+a+wr+dirty+slot+unaligned)%9;
   check();++gbr_cases;
  }
  if(direct)Sh3SetDrcRam(NULL,0,0,0);
 }
 printf("EDGE native GBR stack / independent state and cycles / all registers / dirty slots / aliases / guarded delays PASS cases=%u\n",gbr_cases);
 const UINT16 ops[]={0xe010,0x7001,0x71ff,0x6013,0x6233,0x6323,0x301c,0x3218,0x2129,0x212a,0x212b,0x6018,0x6219,0x3210,0x3212,0x3213,0x3216,0x3217,0x4010,0x4211,0x4215,0x4200,0x4201,0x4208,0x4229,0x0207,0x212f,0x431c,0x431d,0x6432,0x2432,0x7434,0x2436,0x6346,0x0346,0x600c,0x642e,0x0009,0x0018,0x0008,0x6833,0x69a3,0x6bc3,0x6dc3,0x6ed3,0x3e8c,0x8bf0,0x8df0,0xaffe,0xa010,0x402b,0x000b};
 for(int i=0;i<40000;i++) {
  state(i%5);
  if(i%7==0){m_r[0]=0;m_r[1]=0;m_r[2]=0xffffffff;m_r[3]=0x80000000;}
  for(int j=0;j<128;j++)((UINT16*)(ram+0x100))[j]=0xffff;
  int len=1+rnd()%32;
  for(int j=0;j<len;j++)((UINT16*)(ram+0x100))[j]=ops[rnd()%(sizeof(ops)/2)];
  m_sh4_icount=1+rnd()%100;
  check();
 }



 const UINT32 limits[]={0,1,0x7fffffff,0x80000000,0xffffffff,0xffff,0x10000,0x80000001};
 for(int i=0;i<24000;i++){
  state(0);int n=rnd()%16,m=i%2?n:rnd()%16;
  m_r[n]=i%3?rnd():limits[rnd()%8];m_r[m]=i%3?rnd():limits[rnd()%8];
  m_sr=(rnd()&~0x301)|((i%8&3)<<8)|((i%8)>>2);
  UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x3004|(n<<8)|(m<<4);p[1]=0x4000|(n<<8)|(i%2?0x24:0x25);p[2]=0xffff;
  check();
 }
 // All register pairs and signed/unsigned boundary products, independently
 // checked with a 64-bit mathematical oracle as well as the interpreter.
 unsigned dmul_cases=0;
 for(int sign=0;sign<2;sign++)for(int n=0;n<16;n++)for(int m=0;m<16;m++)
 for(unsigned ni=0;ni<8;ni++)for(unsigned mi=0;mi<8;mi++) {
  state(0);m_r[n]=limits[ni];m_r[m]=limits[mi];
  UINT64 product=sign?(UINT64)((INT64)(INT32)m_r[n]*(INT64)(INT32)m_r[m]):
                       (UINT64)m_r[n]*(UINT64)m_r[m];
  UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x3000|(n<<8)|(m<<4)|(sign?13:5);p[1]=0xffff;
  m_sh4_icount=2;check();++dmul_cases;
  if(m_mach!=(UINT32)(product>>32) || m_macl!=(UINT32)product)return 31;
 }
 // Carry dirty accumulator values through guards, STS dependencies, branch
 // slots, short budgets and source operand updates on both sides of DMUL.
 for(int i=0;i<12000;i++) {
  state(i%5);int n=rnd()%16,m=i&1?n:rnd()%16;
  UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x400a|(n<<8);p[1]=0x401a|(m<<8);
  p[2]=i&2?0xa005:0x0009;p[3]=0x3000|(n<<8)|(m<<4)|(i&4?13:5);
  p[4]=0x051a;p[5]=0x060a;p[6]=0x2132;p[7]=0xffff;
  m_sh4_icount=1+rnd()%14;check();++dmul_cases;
 }
 printf("EDGE signed/unsigned long multiply / all operand pairs / accumulators / delay and budgets PASS cases=%u\n",dmul_cases);
 // Independent wide arithmetic oracle: carry/borrow may come from either
 // stage, and only T may change in SR. Include all source/destination aliases.
 unsigned carry_cases=0;
 for(int add=0;add<2;add++)for(int n=0;n<16;n++)for(int m=0;m<16;m++)
 for(unsigned ni=0;ni<8;ni++)for(unsigned mi=0;mi<8;mi++)for(int t=0;t<2;t++) {
  state(0);m_r[n]=limits[ni];m_r[m]=limits[mi];m_sr=(m_sr&~T)|t;
  UINT64 left=m_r[n],right=m_r[m],wide=add?left+right+t:left-right-t;
  UINT32 expected_sr=(m_sr&~T)|(add?(UINT32)(wide>>32):(left<right+t));
  UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x3000|(n<<8)|(m<<4)|(add?14:10);p[1]=0xffff;
  m_sh4_icount=1;check();++carry_cases;
  if(m_r[n]!=(UINT32)wide || m_sr!=expected_sr)return 32;
 }
 // Dirty T and register slots, chained carry propagation, branch consumers,
 // MOVT and taken delay slots all use the same native arithmetic path.
 for(int i=0;i<24000;i++) {
  state(i%5);int n=rnd()%16,m=i&1?n:rnd()%16;
  UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=i&2?0x0018:0x0008;p[1]=i&4?0xa005:0x0009;
  p[2]=0x3000|(n<<8)|(m<<4)|(i&8?14:10);
  p[3]=0x3000|(m<<8)|(n<<4)|(i&16?14:10);p[4]=0x0529;
  p[5]=i&32?0x8904:0x8b04;p[6]=0x2132;p[7]=0xffff;
  m_sh4_icount=1+rnd()%12;check();++carry_cases;
 }
 printf("EDGE native carry/borrow / independent arithmetic / all aliases / dirty T / chained and delayed consumers PASS cases=%u\n",carry_cases);
 for(int i=0;i<10000;i++) {
  state(1);m_r[1]=0x0c004000;m_r[2]=0x0c005000;m_r[3]=1+rnd()%70;
  UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=0x6014;p[1]=0x2200;p[2]=0x7201;p[3]=0x4310;p[4]=0x8ffa;p[5]=0x0009;p[6]=0xffff;
  m_sh4_icount=1+rnd()%400;
  check();
 }

 // Every supported ordinary opcode in a taken branch's delay slot. These
 // exercise PR dependencies, overwritten jump registers, T changes and
 // guards after the branch has committed (including MMIO and code writes).
 const UINT16 branches[]={0xa005,0xb005,0x400b,0x402b,0x0323,0x0303,0x000b,0x8d05,0x8f05};
 for(unsigned op=0;op<65536;op++) {
  state(op%5);UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=branches[op%(sizeof(branches)/2)];p[1]=op;p[2]=0xffff;
  if((p[0]&0xff00)==0x8d00)m_sr|=T;
  if((p[0]&0xff00)==0x8f00)m_sr&=~T;
  Sh3Ppc::Block probe;Sh3Ppc::compile(probe,m_pc,p);
  if(probe.words==2)check();
 }
 for(int i=0;i<20000;i++) {
  state(i%5);UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=0x7001;p[1]=branches[rnd()%(sizeof(branches)/2)];
  p[2]=ops[rnd()%(sizeof(ops)/2)];p[3]=0xffff;
  m_sh4_icount=1+rnd()%12;
  check();
 }
 // BF/S copy loops with a non-NOP slot stay native, but must leave exactly
 // the same registers, PC, pending delay slot and cycles at a short budget.
 for(int i=0;i<10000;i++) {
  state(1);m_r[1]=0x0c004000;m_r[2]=0x0c005000;m_r[3]=1+rnd()%70;
  UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=0x6014;p[1]=0x2200;p[2]=0x4310;p[3]=0x8ffb;p[4]=0x7201;p[5]=0xffff;
  m_sh4_icount=1+rnd()%300;
  check();
 }
 printf("EDGE compiled delay slots / branch dependencies / guarded slots PASS\n");
 // A conditional side exit and the following memory guard have adjacent
 // PCs but different snapshots and destinations. They must never share an
 // exit, for either branch polarity, taken state or guard failure reason.
 for(int mode=0;mode<5;mode++)for(int t=0;t<2;t++)for(int bf=0;bf<2;bf++) {
  state(mode);m_sr=(m_sr&~T)|t;
  UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=0x0009;p[1]=bf?0x8b04:0x8904;p[2]=0x2132;p[3]=0x6212;p[4]=0x7001;p[5]=0xffff;
  check();
 }
 // The last instruction's taken cost can exceed the fallthrough cost.
 // Test budgets on both sides of that boundary, including a full block.
 for(int len=1;len<=32;len++)for(int budget=1;budget<=36;budget++) {
  state(1);UINT16 *p=(UINT16*)(ram+0x100);
  for(int i=0;i<len-1;i++)p[i]=0x7001;
  p[len-1]=0x8905;p[len]=0xffff;m_sr=(m_sr&~T)|(budget&1);
  m_sh4_icount=budget;check();
 }
 printf("EDGE conditional fallthrough / adjacent guards / cycle budgets PASS\n");
 // Same-block code writes through both physical and cached RAM aliases.
 for(int alias=0;alias<2;alias++)for(int width=0;width<3;width++){
  state(1);UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=0xe205;p[1]=0x7001;p[2]=0x2130+width;p[3]=0xe409;p[4]=0xffff;
  m_r[1]=(alias?0x8c000106:0x0c000106);m_r[3]=0xe477e509;
  if(width==2)m_r[1]+=2;
  check();check();
 }
 // Store widths straddling the start/end of code, including a block that
 // starts halfway through a longword. Nearby data outside the source span
 // can stay native; an overlapping store must exit before modifying code.
 for(int align=0;align<2;align++)for(int alias=0;alias<2;alias++)
 for(int width=0;width<3;width++)for(int off=-8;off<=16;off++) {
  state(1);m_pc+=align*2;UINT16 *p=(UINT16*)(ram+(m_pc&65535));
  p[0]=0x2130+width;p[1]=0xe477;p[2]=0x7001;p[3]=0xffff;
  m_r[1]=((m_pc+off)&~((1u<<width)-1))|(alias?0x80000000:0);
  m_r[3]=0x12345678;check();
 }
 state(1);{
  UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x2132;p[1]=0x7001;p[2]=0xffff;
  m_r[1]=0x8c000800;m_r[3]=0x12345678;
  unsigned count=compiled;check();if(compiled!=count+1)return 10;
 }
 // Protect the DT lookahead even though it is not a compiled instruction.
 state(1);{
  UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x2131;p[1]=0x7001;p[2]=0x4410;p[3]=0xffff;
  m_r[1]=0x8c000106;m_r[3]=0x8bfd;m_r[4]=3;check();check();
 }
 state(1);{
  UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x2131;p[1]=0x7001;p[2]=0x4410;p[3]=0xffff;p[4]=0x0009;
  m_r[1]=0x8c000106;m_r[3]=0x8ffd;m_r[4]=3;check();check();
 }
 state(1);{
  UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x2131;p[1]=0x7001;p[2]=0x4410;p[3]=0xffff;p[4]=0x0009;
  m_r[1]=0x8c000106;m_r[3]=0x8ffc;m_r[4]=3;check();check();
 }
 printf("EDGE precise code-write ranges / aliases / DT lookahead PASS\n");

 // Repeat every translated opcode with the verified RAM window enabled.
 // Random, ordinary, cached-alias, code and MMIO addresses still use the
 // original interpreter as the oracle, including guarded partial blocks.
 if(Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000))return 11;
 for(int mode=0;mode<5;mode++) {
  for(unsigned op=0;op<65536;op++) {
   state(mode);UINT16 *p=(UINT16*)(ram+0x100);p[0]=op;p[1]=0xffff;
   Sh3Ppc::Block probe;Sh3Ppc::compile(probe,m_pc,p);
   if(probe.entry)check();
  }
 }
 // External aliases use the same RAM; the internal high-address area must
 // not pass the RAM tag check. Signed byte/word loads are included.
 const UINT32 aliases[]={0x0c000000,0x2c000000,0x4c000000,0x6c000000,
                          0x8c000000,0xac000000,0xcc000000,0xec000000};
 for(int a=0;a<8;a++)for(int width=0;width<3;width++)for(int wr=0;wr<2;wr++) {
  state(1);UINT16 *p=(UINT16*)(ram+0x100);p[0]=(wr?0x2130:0x6210)+width;p[1]=0xffff;
  m_r[1]=aliases[a]+0x5000;check();
 }
 // Cold/dirty destinations, address/destination aliases, R0 indexing and
 // postincrement must survive both successful guards and handler exits.
 // The oracle checks the full architectural state, RAM and handler counts.
 const UINT16 memory_operands[]={0x6210,0x6211,0x6212,0x6112,0x6214,0x6215,
  0x6216,0x6116,0x021c,0x021d,0x021e,0x011e,0x5213,0x5113,0x2132,0x2136};
 unsigned operand_cases=0;
 for(unsigned op=0;op<sizeof(memory_operands)/2;op++)
 for(int alias=0;alias<8;alias++)for(int dirty=0;dirty<2;dirty++)
 for(int slot=0;slot<2;slot++)for(int misalign=0;misalign<2;misalign++) {
  state(1);UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=dirty?0xe277:0x0009;p[1]=slot?0xa005:0x0009;
  p[2]=memory_operands[op];p[3]=0xffff;
  m_r[0]=0;m_r[1]=aliases[alias]+0x5000+misalign;
  m_sh4_icount=slot?4:3;check();++operand_cases;
 }
 printf("EDGE memory operands / dirty destinations / aliased addresses / guarded delay slots PASS cases=%u\n",operand_cases);
 // Cached PC-relative loads read literal data on every execution.
 for(int i=0;i<10;i++) {
  state(1);UINT16 *p=(UINT16*)(ram+0x100);p[0]=0xd27f;p[1]=0xffff;
  *(UINT32*)(ram+0x300)=rnd();check();
 }
 // Registration validates every read/write page. A mapping change must
 // revoke embedded host pointers before the next compiled block is used.
 UINT8 *other_ram=(UINT8*)calloc(1,0x10000);
 *(UINT32*)(other_ram+0x5000)=0xaabbccdd;
 Sh3MapMemory(other_ram,0x0c000000,0x0c00ffff,MAP_READ);
 if(Sh3Ppc::ram_window.base || Sh3Ppc::used > Sh3Ppc::TRAMPOLINE_WORDS)return 12;
 if(!Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000))return 13;
 state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x6212;p[1]=0xffff;m_r[1]=0x0c005000;check();}
 Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_READ);free(other_ram);
 if(Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000))return 14;
 Sh3MapHandler(0,0x0c000000,0x0c00ffff,MAP_WRITE);
 if(Sh3Ppc::ram_window.base || Sh3Ppc::used > Sh3Ppc::TRAMPOLINE_WORDS)return 15;
 state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x2132;p[1]=0xffff;m_r[1]=0x0c005000;check();}
 Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_WRITE);
 if(!Sh3SetDrcRam(ram,0x0c000001,0x10000,0x10000) ||
    !Sh3SetDrcRam(ram,0x0c000000,0x30000,0x10000) ||
    !Sh3SetDrcRam(ram,0x0c000000,0x10000,0x20000))return 16;
 printf("EDGE direct RAM / literal reads / aliases / mapping invalidation PASS\n");

 Sh3MapHandler(1,0x0c000000,0x0c00ffff,MAP_READ);
 Sh3SetReadByteHandler(1,mirror8);Sh3SetReadWordHandler(1,mirror16);Sh3SetReadLongHandler(1,mirror32);
 Sh3SetDrcReadMirror(ram,0x0c000000,0x0c004000,1);
 for(int i=0;i<10000;i++){
  state(1);UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x7001;p[1]=0x6210+(i%3);p[2]=0xe655;p[3]=0xffff;
  m_r[1]=(i%2?0x8c004000:0x0c004000)+(i%4==0?0:4);m_sh4_icount=4;
  check();
 }
 Sh3SetReadByteHandler(1,mirror8);if(sh3_ppc_state.read_mirror)return 8;

 // The smaller CV1000 board mirrors its backing RAM within a larger
 // physical span. Only the real watched longword uses the idle handler;
 // the same offset in the second mirror remains an ordinary RAM read.
 Sh3SetDrcReadMirror(ram,0x0c000000,0x0c004000,1);
 Sh3MapMemory(ram,0x0c010000,0x0c01ffff,MAP_RAM);
 if(Sh3SetDrcRam(ram,0x0c000000,0x20000,0x10000))return 17;
 for(int i=0;i<10000;i++) {
  state(1);UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=0x7001;p[1]=0x6210+(i%3);p[2]=0xe655;p[3]=0xffff;
  m_r[1]=(i&1?0x8c000000:0x0c000000)+(i&2?0x10000:0)+(i&4?0x4000:0x5000);
  m_sh4_icount=4;check();
 }
 Sh3SetReadLongHandler(1,read32);
 if(Sh3Ppc::ram_window.base || sh3_ppc_state.read_mirror || Sh3Ppc::used > Sh3Ppc::TRAMPOLINE_WORDS)return 18;
 state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x6212;p[1]=0xffff;m_r[1]=0x0c005000;check();}
 Sh3SetReadLongHandler(1,mirror32);
 printf("EDGE mirrored direct RAM / watched reads / handler invalidation PASS\n");
 Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_READ);
 Sh3SetDrcReadMirror(NULL,0,0,0);
 if(Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000))return 19;
 // Source mutation from DMA/direct RAM writes and remapped instruction pages.
 state(1);((UINT16*)(ram+0x100))[0]=0xe155;((UINT16*)(ram+0x100))[1]=0xffff;check();
 state(1);((UINT16*)(ram+0x100))[0]=0xe177;check();
 UINT8 *alternate=(UINT8*)calloc(1,0x10000);memcpy(alternate,ram,0x10000);
 ((UINT16*)(alternate+0x100))[0]=0xe199;
 Sh3MapMemory(alternate,0x0c000000,0x0c00ffff,MAP_FETCHOP);
 state(1);check();Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_FETCHOP);free(alternate);
 // Guest page and unaligned host-page endings must not read a second page.
 for(int i=0;i<16;i++) {
  state(1);m_pc=0x0c00fffe - i*2;
  for(unsigned off=m_pc&65535;off<65536;off+=2)*(UINT16*)(ram+off)=0x7001;
  check();
 }
 // Lifecycle clears lookup entries, but keeps CPU registers and mapped RAM.
 sh3_drc_reset();if(Sh3Ppc::used > Sh3Ppc::TRAMPOLINE_WORDS) return 6;
 state(1);((UINT16*)(ram+0x100))[0]=0xe333;((UINT16*)(ram+0x100))[1]=0xffff;check();
 Sh3Scan(ACB_WRITE|ACB_DRIVER_DATA);if(Sh3Ppc::used > Sh3Ppc::TRAMPOLINE_WORDS)return 7;
 state(1);check();
 // Tiny time slices, pending interrupts and delayed slots take the original
 // dispatch path; the full game test also exercises these in normal runs.
 printf("EDGE lifecycle / self-modification / remap / page boundary PASS\n");
 // Native emitter -> tagged watched-load edge -> real RL/ReadLong handler.
 // Compare with execute_one, including all Rm/Rn pairs, aliases, live idle PC,
 // positive/zero burns, negative remaining budget and branch delay slots.
 Sh3MapHandler(1,0x0c000000,0x0c00ffff,MAP_READ);
 Sh3SetReadLongHandler(1,service32);
 Sh3SetDrcReadMirror(ram,0x0c000000,service_ram,1);
 Sh3SetDrcIdleWatch(&service_ram,&service_pc);
 const UINT32 service_alias[]={0x0c000000,0x8c000000,0xac000000,0xcc000000};
 unsigned service_cases=0;
 for(unsigned variant=0;variant<32;++variant)for(unsigned n=0;n<16;++n)for(unsigned m=0;m<16;++m) {
  state(1); UINT16 *p=(UINT16*)(ram+0x100);
  unsigned op=0x6002|(n<<8)|(m<<4);
  bool slot=(variant&1)!=0;
  p[0]=slot?0xa00e:(UINT16)op;p[1]=slot?(UINT16)op:0xffff;
  p[2]=0xffff; *(UINT16*)(ram+0x120)=0xffff;
  service_pc=slot?0x0c000120:0x0c000102;
  if(variant&2)service_pc+=0x40; // guarded rejection keeps original fallback
  service_burn=variant&4?1024:0;
  m_r[m]=service_alias[(variant>>3)&3]+(service_ram&65535);
  m_sh4_icount=(variant&8)?3:500;
  *(UINT32*)(ram+0x4000)=rnd();
  check(); ++service_cases;
 }
 // Direct RAM emitter has a separate watched-address guard: exercise it too.
 if(Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000))return 24;
 for(unsigned i=0;i<4096;++i) {
  state(1);UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=0xa00e;p[1]=0x6022;p[2]=0xffff;*(UINT16*)(ram+0x120)=0xffff;
  service_pc=0x0c000120;service_burn=i&1?1024:0;
  m_r[2]=service_alias[(i>>1)&3]+0x4000;
  m_sh4_icount=3;check();++service_cases;
 }
 // Counted and ordinary variants must execute the same semantic service.
 state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0xa00e;p[1]=0x6022;}
 m_r[2]=service_ram;service_pc=0x0c000120;service_burn=1024;m_sh4_icount=3;
 sh3_drc_work.clear();calls=0;
 if(!sh3_drc_dispatch_impl<false,true>() || calls!=1 || m_delay ||
    m_pc!=service_pc || m_ppc!=service_pc || m_ea!=service_ram ||
    m_sh4_icount!=-1024 || sh3_drc_work.movll_services!=1 ||
    sh3_drc_work.interpreter_steps || sh3_drc_work.exit_partial)return 25;
 if(sh3_drc_work.movll_service_cycles!=1025 || sh3_drc_work.idle_candidates.matching!=1)return 26;
 // Source edits must invalidate a cached opcode/operand even on service edges.
 for(unsigned i=0;i<256;++i) {
  state(1);UINT16 *p=(UINT16*)(ram+0x100);
  p[0]=0xa00e;p[1]=0x6002|((i&15)<<4);p[2]=0xffff;
  service_pc=0x0c000120;service_burn=1024;m_r[i&15]=service_ram;
  m_sh4_icount=3;check();++service_cases;
 }
 Sh3SetDrcIdleWatch(NULL,NULL);
 state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0xa00e;p[1]=0x6022;}
 m_r[2]=service_ram;service_pc=0x0c000120;service_burn=1024;check();++service_cases;
 printf("EDGE compiled watched MOV.L service / delay / live PC / exact handler and burn / validation PASS cases=%u\n",service_cases);
 // Board-declared device reads use the same tagged contract in both the
 // direct-RAM range guard and generic map guard. The callback stays real RL.
 const UINT32 devices[]={0x18000010,0x0400002c};
 const UINT32 device_alias[]={0,0x80000000u,0xa0000000u,0xc0000000u};
 pSh3ReadLongHandler original_lower=ReadLong[7];unsigned device_cases=0;
 for(unsigned direct=0;direct<2;++direct)for(unsigned slot=0;slot<2;++slot) {
  unsigned handler=slot?7:0;
  Sh3SetDrcRam(NULL,0,0,0);
  if(direct && Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000))return 27;
  Sh3MapHandler(handler,devices[slot]&~65535u,(devices[slot]&~65535u)+65535u,MAP_READ);
  Sh3SetReadLongHandler(handler,device32);Sh3SetDrcDeviceRead(slot,devices[slot],handler);
  if(Sh3Ppc::used > Sh3Ppc::TRAMPOLINE_WORDS)return 28;
  for(unsigned v=0;v<16;++v)for(unsigned n=0;n<16;++n)for(unsigned m=0;m<16;++m) {
   state(1);UINT16 *p=(UINT16*)(ram+0x100);unsigned op=0x6002|(n<<8)|(m<<4);
   p[0]=v&1?0xa00e:(UINT16)op;p[1]=v&1?(UINT16)op:0xffff;
   p[2]=0xffff;*(UINT16*)(ram+0x120)=0xffff;
   m_r[m]=devices[slot]|device_alias[(v>>2)&3];
   service_burn=v&2?1024:0;m_sh4_icount=v&2?3:500;
   check();++device_cases;
  }
  state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0xa00e;p[1]=0x6012;}
  m_r[1]=devices[slot]|0xa0000000u;service_burn=1024;m_sh4_icount=3;
  sh3_drc_work.clear();calls=0;
  if(!sh3_drc_dispatch_impl<false,true>() || calls!=1 || m_delay || m_pc!=0xc000120 ||
     m_sh4_icount!=-1024 || sh3_drc_work.device_services[slot]!=1 ||
     sh3_drc_work.device_service_cycles[slot]!=1025 || sh3_drc_work.exit_partial ||
     sh3_drc_work.idle_candidates.watched_movll)return 29;
  // Changed callbacks, remapped data and explicit revocation must reject a
  // stale tag and preserve interpreter behavior. Re-registration flushes it.
  Sh3SetReadLongHandler(handler,read32);
  state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x6012;p[1]=0xffff;}
  m_r[1]=devices[slot];check();++device_cases;
  Sh3MapMemory(ram,devices[slot]&~65535u,(devices[slot]&~65535u)+65535u,MAP_READ);
  state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x6012;p[1]=0xffff;}
  m_r[1]=devices[slot];check();++device_cases;
  Sh3MapHandler(handler,devices[slot]&~65535u,(devices[slot]&~65535u)+65535u,MAP_READ);
  Sh3SetReadLongHandler(handler,device32);
  Sh3SetDrcDeviceRead(slot,0,-1);if(Sh3Ppc::used > Sh3Ppc::TRAMPOLINE_WORDS || sh3_device_reads[slot].callback)return 30;
  state(1);{UINT16 *p=(UINT16*)(ram+0x100);p[0]=0x6012;p[1]=0xffff;}
  m_r[1]=devices[slot];check();++device_cases;
  Sh3SetReadLongHandler(handler,slot?original_lower:read32);
 }
 Sh3SetDrcRam(NULL,0,0,0);
 printf("EDGE compiled device MOV.L / all operands / aliases / delay / callback and mapping revocation PASS cases=%u\n",device_cases);

 // On-chip peripheral fast service (TMU TCR1 read/write and registered lower internal regs)
 Sh3MapHandler(SH3_MAXHANDLER - 1, SH3_LOWER_REGBASE, SH3_LOWER_REGEND, MAP_READ | MAP_WRITE);
 Sh3MapHandler(SH3_MAXHANDLER - 2, SH3_UPPER_REGBASE, SH3_UPPER_REGEND, MAP_READ | MAP_WRITE);
 Sh3SetReadWordHandler(SH3_MAXHANDLER - 2, Sh3UpperReadWord);
 Sh3SetWriteWordHandler(SH3_MAXHANDLER - 2, Sh3UpperWriteWord);
 Sh3SetReadLongHandler(SH3_MAXHANDLER - 1, Sh3LowerReadLong);
 Sh3SetDrcDeviceRead(1, 0x04000000, SH3_MAXHANDLER - 1);

 unsigned onchip_cases = 0;
 // Test 1: MOV.W R0, @R1 (0x2101) writing TMU TCR1 at 0xFFFFFEA8
 state(1); { UINT16 *p=(UINT16*)(ram+0x100); p[0]=0x2101; p[1]=0xffff; }
 m_r[0]=0x0020; m_r[1]=0xfffffea8u; m_sh4_icount=10;
 sh3_drc_work.clear(); calls=0;
 if (!sh3_drc_dispatch_impl<false, true>() || m_delay || m_pc != 0x0c000102 ||
     sh3_drc_work.movll_services != 1 || sh3_drc_work.exit_partial) return 34;
 ++onchip_cases;

 // Test 2: MOV.W @R1, R0 (0x6011) reading TMU TCR1 at 0xFFFFFEA8
 state(1); { UINT16 *p=(UINT16*)(ram+0x100); p[0]=0x6011; p[1]=0xffff; }
 m_r[0]=0; m_r[1]=0xfffffea8u; m_sh4_icount=10;
 sh3_drc_work.clear(); calls=0;
 if (!sh3_drc_dispatch_impl<false, true>() || m_delay || m_pc != 0x0c000102 ||
     (m_r[0] & 0xffff) != 0x0020 || sh3_drc_work.movll_services != 1 || sh3_drc_work.exit_partial) return 35;
 ++onchip_cases;

 // Test 3: MOV.L @R1, R0 (0x6012) reading 0xA4000000 (INTEVT2) via registered device read
 state(1); { UINT16 *p=(UINT16*)(ram+0x100); p[0]=0x6012; p[1]=0xffff; }
 m_r[0]=0; m_r[1]=0xa4000000u; m_sh4_icount=10;
 sh3_drc_work.clear(); calls=0;
 if (!sh3_drc_dispatch_impl<false, true>() || m_delay || m_pc != 0x0c000102 ||
     sh3_drc_work.movll_services != 1 || sh3_drc_work.exit_partial) return 36;
 ++onchip_cases;

 Sh3SetDrcDeviceRead(1, 0, -1);
 // Restore synthetic handlers
 Sh3MapHandler(0, SH3_LOWER_REGBASE, SH3_LOWER_REGEND, MAP_READ | MAP_WRITE);
 Sh3MapHandler(0, SH3_UPPER_REGBASE, SH3_UPPER_REGEND, MAP_READ | MAP_WRITE);
 printf("EDGE on-chip peripheral fast service / TMU TCR1 read/write / lower regs PASS cases=%u\n", onchip_cases);
 // Observe before executing the real MOVLL/RL/handler path: diagnostic
 // calls must change only counters, never registers, cycles, RAM or callbacks.
 Sh3MapHandler(1,0x0c000000,0x0c00ffff,MAP_READ);
 Sh3SetReadLongHandler(1,mirror32);
 Sh3SetDrcReadMirror(ram,0x0c000000,0x0c004000,1);
 UINT32 idle_ram=0x0c004000,idle_pc=0x0c000200;
 Sh3SetDrcIdleWatch(&idle_ram,&idle_pc);
 for(unsigned i=0;i<4096;++i) {
  state(1);m_r[2]=(i&1?0xac000000u:0x0c000000u)+0x4000;
  bool delayed=(i&2)!=0; m_pc=(i&4)?idle_pc:idle_pc+0x40;
  if(!delayed)m_pc-=2;
  m_delay=delayed?0x0c000104:0;
  UINT16 opcode=0x6022;
  sh3_drc_work.clear(); sh3_drc_work.fallback.last_origin=SH3_FB_PARTIAL;
  Sh3PpcState unchanged=sh3_ppc_state; unsigned old_calls=calls;
  sh3_work_fallback_observe(opcode,delayed?m_delay:m_pc,delayed);
  if(memcmp(&unchanged,&sh3_ppc_state,sizeof(unchanged)) || calls!=old_calls)return 20;
  const Sh3IdleCandidates &obs=sh3_drc_work.idle_candidates;
  if(obs.watched_movll!=1 || obs.matching!=((i&4)?1u:0u))return 21;
  if(delayed)m_delay=0;else m_pc+=2;
  m_ppc=m_pc; MOVLL(opcode); EAT(1);
  if(obs.sites[0].handler_pc!=Sh3GetPC(-1))return 22;
  idle_pc+=2; // live pointer metadata must reflect driver changes
 }
 Sh3SetDrcReadMirror(ram,0x0c000000,idle_ram,1);
 if(sh3_idle_watch_ram || sh3_idle_watch_pc)return 23;
 printf("EDGE sampled idle candidates / live metadata / handler PC / no state mutation PASS\n");
 // Verify AOT Precompilation
 if(Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000))return 31;
 {
  UINT16 *p=(UINT16*)(ram+0x200);
  p[0]=0x2fe6; // mov.l r14, @-r15 (prologue)
  p[1]=0x7005; // add #5, r0
  p[2]=0x8b02; // bf .+6 (to 0x208)
  p[3]=0x7001; // add #1, r0
  p[4]=0x000b; // rts
  p[5]=0x0009; // nop
 }
 unsigned precompiled_used_before = Sh3Ppc::used;
 Sh3DrcPrecompile(0x0c000000, 0x10000);
 if(Sh3Ppc::used <= precompiled_used_before)return 32;
 printf("EDGE AOT precompilation / BFS control flow traversal PASS\n");
 {
  UINT16 *p=(UINT16*)(ram+0x300);
  p[0]=0x0009; // nop
  p[1]=0xa000; // bra 0x0c000306 (pc=0x302+4+0=0x306)
  p[2]=0x0009; // nop
  p[3]=0x7001; // add #1, r0
  p[4]=0xaffb; // bra 0x0c000300 (pc=0x308+4-10=0x302? -5*2=-10 -> 0x30c-10=0x302; -6*2=-12 -> 0x30c-12=0x300)
  p[4]=0xaffa; // bra 0x0c000300
  p[5]=0x0009; // nop
  state(1); m_pc=0x0c000300; m_r[0]=0; m_sh4_icount=4;
  if(!sh3_drc_dispatch_impl<true,false>()) return 33;
  m_sh4_icount=4;
  if(!sh3_drc_dispatch_impl<true,false>()) return 34;
  m_r[0]=0; m_sh4_icount=20;
  sh3_drc_work.clear();
  if(!sh3_drc_dispatch_impl<true,false>()) return 35;
  if(m_r[0] < 2) return 36;
  printf("EDGE stamp-chain / direct block chaining PASS\n");
 }
 {
  // Long-branch idiom: BT/BF skipping NOP + BRA target + delay slot
  for (int taken = 0; taken < 2; ++taken) {
   UINT16 *p = (UINT16*)(ram + 0x400);
   p[0] = 0x8902; // bt 0x0c000408
   p[1] = 0x0009; // nop
   p[2] = 0xa004; // bra 0x0c000410
   p[3] = 0x76ff; // add #-1, r6 (delay slot, caches r6 in cold path)
   p[4] = 0x7605; // add #5, r6 (must reload r6 cleanly on taken path!)
   p[5] = 0xffff;
   p[8] = 0x760a; // add #10, r6 (at 0x410)
   p[9] = 0xffff;
   state(1); m_pc = 0x0c000400; m_r[6] = 100; m_sr = taken ? (m_sr | T) : (m_sr & ~T);
   m_sh4_icount = 20;
   check();
  }
  printf("EDGE long-branch idiom PASS\n");
 }
 {
  // Distinct unreachable entries make opcode and range filtering observable.
  Sh3SetDrcRam(NULL,0,0,0);
  memset(ram,0xff,0x10000);
  const UINT32 base=0x0c000000;
  const Sh3AotSeed checks[]={{base+0xe000,0x7001},{base+0xe100,0x7002},
                             {base+0xe201,0x7001},{base+0x10000,0x7001}};
  for(unsigned i=0;i<3;++i) {
   UINT16 *words=(UINT16*)(ram+0xe000+0x100*i);
   words[0]=0x7001; words[1]=0x000b; words[2]=0x0009;
  }
  if(Sh3SetDrcRam(ram,base,0x10000,0x10000))return 37;
  Sh3DrcPrecompile(base,0x10000,0,checks,4);
  for(unsigned i=0;i<4;++i) {
   UINT32 pc=checks[i].pc;
   unsigned index=((pc>>1)^(pc>>11)^(pc>>21))&(Sh3Ppc::CACHE_SETS-1);
   bool found=false;
   for(unsigned way=0;way<Sh3Ppc::WAYS;++way) {
    const Sh3Ppc::Block &b=Sh3Ppc::blocks[index*Sh3Ppc::WAYS+way];
    if(b.pc==pc && b.entry)found=true;
   }
   if(found!=(i==0))return 38;
  }
  printf("EDGE AOT priority seed accepted / wrong opcode, odd and out-of-range rejected PASS\n");
 }
 Sh3SetDrcRam(NULL,0,0,0);
 printf("PASS %u cases compiled %u fallback %u\n",cases,compiled,fallback);
 Sh3Exit();return 0;
}
