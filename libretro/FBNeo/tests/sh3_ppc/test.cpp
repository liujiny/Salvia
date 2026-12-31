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
 {
  // Shared emit_tail stubs + 16-entry RAS return address stack tests.
  Sh3SetDrcReadMirror(NULL,0,0,0);
  Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_RAM);
  Sh3SetDrcRam(NULL,0,0,0);
  memset(ram,0xff,0x10000);
  if(Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000)) return 39;
  if(!Sh3Ppc::shared_tail_pc || !Sh3Ppc::shared_tail_nopc || !Sh3Ppc::shared_rts_tail) return 40;
  if(Sh3Ppc::shared_tail_pc < Sh3Ppc::code || Sh3Ppc::shared_rts_tail >= Sh3Ppc::code + Sh3Ppc::TRAMPOLINE_WORDS) return 41;

  // 1) Verify shared tail eliminates per-block shadow lookup bloat.
  {
   UINT16 *p = (UINT16*)(ram + 0x500);
   p[0] = 0x000b; // rts
   p[1] = 0x0009; // nop
   unsigned before_used = Sh3Ppc::used;
   Sh3Ppc::Block probe;
   Sh3Ppc::compile(probe, 0x0c000500, p);
   if(!probe.entry || (Sh3Ppc::used - before_used) >= 16) return 42;
   sh3_drc_reset();
  }

  // Helper lambda-free chained differential check (stops on 0xffff sentinel or icount<=0).
  unsigned ras_cases = 0;
  // 2) BSR / BSRF / JSR -> RTS loop in chained mode: verifies RAS push, pop, LinkSite patching.
  {
   // Caller at 0x0c000500: loop R4 times calling 0x0c000600 via BSR, BSRF, JSR.
   // 0x500: bsr 0x600 (disp=(0x600-0x504)/2 = 0x7e -> 0xb07e)
   // 0x502: add #1, r0 (0x7001)  [delay slot]
   // 0x504: bsrf r5    (0x0503)  [r5 = 0x600 - 0x508 = 0xf8]
   // 0x506: add #2, r0 (0x7002)  [delay slot]
   // 0x508: jsr @r6    (0x460b)  [r6 = 0x0c000600]
   // 0x50a: add #3, r0 (0x7003)  [delay slot]
   // 0x50c: dt r4      (0x4410)
   // 0x50e: bf 0x500   (disp=(0x500-0x512)/2 = -9 = 0xf7 -> 0x8bf7)
   // 0x510: 0xffff (sentinel)
   // Callee at 0x0c000600:
   // 0x600: add #10, r0 (0x700a)
   // 0x602: rts         (0x000b)
   // 0x604: add #1, r1  (0x7101) [delay slot]
   UINT16 *c = (UINT16*)(ram + 0x500);
   c[0] = 0xb07e; c[1] = 0x7001;
   c[2] = 0x0503; c[3] = 0x7002;
   c[4] = 0x460b; c[5] = 0x7003;
   c[6] = 0x4410; c[7] = 0x8bf7;
   c[8] = 0xffff;
   UINT16 *f = (UINT16*)(ram + 0x600);
   f[0] = 0x700a; f[1] = 0x000b; f[2] = 0x7101;
   state(1);
   m_pc = 0x0c000500; m_r[0] = 0; m_r[1] = 0; m_r[4] = 5; m_r[5] = 0xf8; m_r[6] = 0x0c000600;
   m_sh4_icount = 400;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 2000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 43;
   if (got.pc != 0x0c000510 || got.r[0] != 5 * (1+2+3+30) || got.r[1] != 15) return 44;
   // Confirm at least one RAS LinkSite targeting a return address (0x504/0x508/0x50c) got linked.
   bool linked_ret = false;
   for (unsigned i = 1; i <= Sh3Ppc::link_site_count; ++i) {
    UINT32 t = Sh3Ppc::link_sites[i].target_pc;
    if ((t == 0x0c000504 || t == 0x0c000508 || t == 0x0c00050c) && Sh3Ppc::link_sites[i].dst_sector != 0xFF)
     linked_ret = true;
   }
   if (!linked_ret) return 45;
   ++ras_cases;
  }

  // 3) Deep recursion (depth 18 > 16 RAS entries): exercises circular wrap-around and shadow fallback.
  {
   sh3_drc_reset();
   // Recursive function at 0x0c000800:
   // 0x800: dt r4         (0x4410)
   // 0x802: bt 0x812      (disp=(0x812-0x806)/2 = 6 -> 0x8906)
   // 0x804: sts.l pr,@-r15(0x4f22)
   // 0x806: bsr 0x800     (disp=(0x800-0x80a)/2 = -5 = 0xffb -> 0xbffb)
   // 0x808: add #1, r0    (0x7001) [delay slot]
   // 0x80a: lds.l @r15+,pr(0x4f26)
   // 0x80c: add #2, r1    (0x7102)
   // 0x80e: rts           (0x000b)
   // 0x810: nop           (0x0009)
   // 0x812: rts           (0x000b) [base case]
   // 0x814: add #100, r0  (0x7064) [delay slot]
   // Driver at 0x0c000700:
   // 0x700: bsr 0x800     (disp=(0x800-0x704)/2 = 0x7e -> 0xb07e)
   // 0x702: nop           (0x0009)
   // 0x704: add #7, r2    (0x7207)
   // 0x706: 0xffff
   UINT16 *d = (UINT16*)(ram + 0x700);
   d[0] = 0xb07e; d[1] = 0x0009; d[2] = 0x7207; d[3] = 0xffff;
   UINT16 *r = (UINT16*)(ram + 0x800);
   r[0] = 0x4410; r[1] = 0x8906; r[2] = 0x4f22; r[3] = 0xbffb;
   r[4] = 0x7001; r[5] = 0x4f26; r[6] = 0x7102; r[7] = 0x000b;
   r[8] = 0x0009; r[9] = 0x000b; r[10] = 0x7064;
   state(1);
   m_pc = 0x0c000700; m_r[0] = 0; m_r[1] = 0; m_r[2] = 0; m_r[4] = 19; m_r[15] = 0x0c004800;
   m_sh4_icount = 2000;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 4000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 46;
   if (got.pc != 0x0c000706 || got.r[0] != 118 || got.r[1] != 36 || got.r[2] != 7) return 47;
   ++ras_cases;
  }

  // 4) PR tampering / RAS misprediction fallback.
  {
   sh3_drc_reset();
   // 0x900: bsr 0x920 (disp=(0x920-0x904)/2 = 0xe -> 0xb00e)
   // 0x902: nop       (0x0009)
   // 0x904: add #1,r0 (0x7001) [expected return if not tampered]
   // 0x906: 0xffff
   // 0x910: add #9,r0 (0x7009) [tampered return target]
   // 0x912: 0xffff
   // 0x920: lds r5,pr (0x452a) [overwrite PR with 0x0c000910]
   // 0x922: rts       (0x000b)
   // 0x924: nop       (0x0009)
   UINT16 *p = (UINT16*)(ram + 0x900);
   p[0] = 0xb00e; p[1] = 0x0009; p[2] = 0x7001; p[3] = 0xffff;
   p[8] = 0x7009; p[9] = 0xffff;
   p[16] = 0x452a; p[17] = 0x000b; p[18] = 0x0009;
   state(1);
   m_pc = 0x0c000900; m_r[0] = 0; m_r[5] = 0x0c000910; m_sh4_icount = 200;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 500) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 48;
   if (got.pc != 0x0c000912 || got.r[0] != 9) return 49;
   ++ras_cases;
  }

  // 5) Self-modifying code at return target PC: code_stamp must invalidate linked ras_stub.
  {
   sh3_drc_reset();
   // 0xa00: bsr 0xa20 (disp=(0xa20-0xa04)/2 = 0xe -> 0xb00e)
   // 0xa02: nop       (0x0009)
   // 0xa04: add #1,r0 (0x7001) -> overwritten on 2nd call to add #7,r0 (0x7007)
   // 0xa06: dt r4     (0x4410)
   // 0xa08: bf 0xa00  (disp=(0xa00-0xa0c)/2 = -6 = 0xfa -> 0x8bfa)
   // 0xa0a: 0xffff
   // 0xa20: tst r5,r5 (0x2558) -> first call r5=0 (T=1, skip write); second call r5=1 (T=0, write!)
   // 0xa22: bt 0xa28  (disp=(0xa28-0xa26)/2 = 1 -> 0x8901)
   // 0xa24: mov.w r7,@r6 (0x2671) [writes 0x7007 to 0x0c000a04!]
   // 0xa26: nop       (0x0009)
   // 0xa28: add #1,r5 (0x7501)
   // 0xa2a: rts       (0x000b)
   // 0xa2c: nop       (0x0009)
   UINT16 *p = (UINT16*)(ram + 0xa00);
   p[0] = 0xb00e; p[1] = 0x0009; p[2] = 0x7001; p[3] = 0x4410; p[4] = 0x8bfa; p[5] = 0xffff;
   UINT16 *c = (UINT16*)(ram + 0xa20);
   c[0] = 0x2558; c[1] = 0x8901; c[2] = 0x2671; c[3] = 0x0009; c[4] = 0x7501; c[5] = 0x000b; c[6] = 0x0009;
   state(1);
   m_pc = 0x0c000a00; m_r[0] = 0; m_r[4] = 3; m_r[5] = 0; m_r[6] = 0x0c000a04; m_r[7] = 0x7007;
   m_sh4_icount = 400;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 1000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 50;
   // Iteration 1: +1, Iteration 2: +7, Iteration 3: +7 -> total 15.
   if (got.pc != 0x0c000a0a || got.r[0] != 15) return 51;
   ++ras_cases;
  }

  // 6) Lifecycle: arena_reuse_sector(0) and sh3_drc_reset() clear ras_state cleanly.
  {
   Sh3Ppc::arena_reuse_sector(0);
   if (Sh3Ppc::ras_state.top != 0) return 52;
   for (unsigned i = 0; i < Sh3Ppc::RAS_ENTRIES; ++i)
    if (Sh3Ppc::ras_state.entries[i].pc != 0 || Sh3Ppc::ras_state.entries[i].stub != 0) return 53;
   sh3_drc_reset();
   // 7) Short icount budget sweep (1..24) across BSR -> callee -> RTS in chained & non-chained modes.
   UINT16 *p = (UINT16*)(ram + 0xb00);
   p[0] = 0xb00e; p[1] = 0x7001; p[2] = 0x7002; p[3] = 0xffff; // bsr 0xb20; add #1,r0; add #2,r0
   p[16] = 0x7004; p[17] = 0x000b; p[18] = 0x7008;            // add #4,r0; rts; add #8,r0
   for (int budget = 1; budget <= 24; ++budget) {
    state(1); m_pc = 0x0c000b00; m_r[0] = 0; m_sh4_icount = budget;
    Sh3PpcState before = sh3_ppc_state;
    memcpy(saved, ram, 0x10000);
    sh3_drc_dispatch_impl<true, false>();
    Sh3PpcState got = sh3_ppc_state;
    memcpy(actual, ram, 0x10000);
    sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
    unsigned wd = 0;
    while (m_sh4_icount > got.icount && wd++ < 500) step();
    if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 54;
    ++ras_cases;
   }
  }
  printf("EDGE shared emit_tail + 16-entry RAS / linking / recursion-18 / PR-tamper / SMC-stamp / budgets PASS cases=%u\n", ras_cases);
 }
 {
  // Verify P0-1 microcode elimination (no mfcr, no andi./andis., no and./or. Rc=1)
  // and full 256-mask differential coverage for TST #imm / AND #imm + TST / CMP/STR.
  unsigned mc_cases = 0, mfocrf_seen = 0;
  for (int direct = 0; direct < 2; ++direct) {
   Sh3SetDrcReadMirror(NULL,0,0,0);
   Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_RAM);
   Sh3SetDrcRam(NULL,0,0,0);
   if (direct && Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000)) return 55;
   UINT16 *p = (UINT16*)(ram + 0xc00);
   // Representative sequence covering TST, CMP/STR, TST/AND #imm (0, contiguous, non-contiguous),
   // NEGC, DIV1, ADDC, SUBC, CMP/EQ, aligned mem load, BT/BF/ColdLongBranch/short-forward, BSR/RTS.
   const UINT16 seq[] = {
    0x2128, // tst r2, r1
    0x212c, // cmp/str r2, r1
    0xc800, 0xc801, 0xc83c, 0xc855, 0xc8ff, // tst #imm
    0xc900, 0xc90f, 0xc93c, 0xc9aa, 0xc9ff, // and #imm
    0x612a, // negc r2, r1
    0x3124, // div1 r2, r1
    0x312e, // addc r2, r1
    0x312a, // subc r2, r1
    0x3120, // cmp/eq r2, r1
    0x6011, 0x6012, // mov.w/mov.l @r1, r0 (tests slow-path alignment when direct==0)
    0x8901, 0x7001, 0x0009, // short-forward bt +1
    0x8b02, 0x0009, 0xa003, 0x7002, // cold long branch
    0xb004, 0x0009, // bsr (emits direct_chain + ras_stub)
    0xffff
   };
   for (unsigned i = 0; i < sizeof(seq)/2; ++i) p[i] = seq[i];
   Sh3Ppc::Block blk;
   Sh3Ppc::compile(blk, 0x0c000c00, p);
   if (!blk.entry) return 56;
   for (int seg = 0; seg < 2; ++seg) {
    UINT32 *start_ptr = seg ? Sh3Ppc::last_cold_ptr : Sh3Ppc::last_hot_ptr;
    unsigned nwords   = seg ? Sh3Ppc::last_cold_words : Sh3Ppc::last_hot_words;
    for (unsigned wi = 0; wi < nwords; ++wi) {
     UINT32 insn = start_ptr[wi];
     UINT32 op6 = insn >> 26;
     if (op6 == 28u || op6 == 29u) return 57; // forbidden andi. / andis.
     if ((insn & 0xfc1007feu) == 0x7c000026u) return 58; // forbidden full mfcr (bit 11 == 0)
     if ((insn & 0xfc0007ffu) == 0x7c000039u) return 59; // forbidden and. (Rc=1)
     if ((insn & 0xfc0007ffu) == 0x7c000379u) return 60; // forbidden or. (Rc=1)
     if ((insn & 0xfc1fffffu) == 0x7c180026u) ++mfocrf_seen; // mfocrf rD, 0x80
    }
   }
   ++mc_cases;
  }
  if (!mfocrf_seen) return 61;

  // Exhaustive 256-mask differential sweep for TST #imm (0xc8xx) & AND #imm (0xc9xx),
  // plus edge patterns for TST Rm,Rn (0x2008) & CMP/STR (0x200c).
  const UINT32 vals[] = {0u, 1u, 0xffu, 0x55555555u, 0xaaaaaaaau, 0x80000000u, 0x12345678u, 0xffffffffu};
  for (unsigned m = 0; m < 256; ++m) {
   for (unsigned vi = 0; vi < sizeof(vals)/4; ++vi) {
    state(1);
    m_r[0] = vals[vi]; m_sr = (m_sr & ~T) | (vi & 1);
    UINT16 *p = (UINT16*)(ram + 0x100);
    p[0] = (UINT16)(0xc800u | m);
    p[1] = (UINT16)(0xc900u | (m ^ 0x5au));
    p[2] = 0xffff;
    check();
    ++mc_cases;
   }
  }
  for (unsigned i = 0; i < sizeof(vals)/4; ++i) {
   for (unsigned j = 0; j < sizeof(vals)/4; ++j) {
    state(1);
    m_r[1] = vals[i]; m_r[2] = vals[j];
    UINT16 *p = (UINT16*)(ram + 0x100);
    p[0] = 0x2128; // tst r2, r1
    p[1] = 0x212c; // cmp/str r2, r1
    p[2] = 0xffff;
    check();
    ++mc_cases;
   }
  }
  printf("EDGE microcode-free audit (mfocrf=%u, 0 mfcr/andi./and./or.) + 256-mask TST/AND & CMP/STR PASS cases=%u\n", mfocrf_seen, mc_cases);
 }
 {
  // 128 KiB direct-mapped DYN_IC tests: JMP @Rn / BRAF Rn / ROM target / SMC / AOT / invalidation.
  unsigned dic_cases = 0;
  Sh3SetDrcReadMirror(NULL,0,0,0);
  Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_RAM);
  Sh3SetDrcRam(NULL,0,0,0);
  memset(ram,0xff,0x10000);
  if (Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000)) return 62;
  if (((uintptr_t)&Sh3Ppc::dyn_ic[0] & 127u) != 0) return 63;

  // 1) Indirect jump-table ping-pong (JMP @R5 -> BRAF R6 -> loop) in RAM.
  {
   // 0x0c000d00: jmp @r5 (0x452b); add #1, r0 (0x7001)
   // 0x0c000d20: braf r6 (0x0623); add #2, r0 (0x7002) [r6 = 0xd40 - 0xd24 = 0x1c]
   // 0x0c000d40: dt r4   (0x4410); bf 0xd00 (disp=(0xd00-0xd46)/2 = -35 = 0xdd -> 0x8bdd); 0xffff
   UINT16 *p0 = (UINT16*)(ram + 0xd00);
   p0[0] = 0x452b; p0[1] = 0x7001;
   UINT16 *p1 = (UINT16*)(ram + 0xd20);
   p1[0] = 0x0623; p1[1] = 0x7002;
   UINT16 *p2 = (UINT16*)(ram + 0xd40);
   p2[0] = 0x4410; p2[1] = 0x8bdd; p2[2] = 0xffff;
   state(1);
   m_pc = 0x0c000d00; m_r[0] = 0; m_r[4] = 8; m_r[5] = 0x0c000d20; m_r[6] = 0x1c;
   m_sh4_icount = 400;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 2000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 64;
   if (got.pc != 0x0c000d44 || got.r[0] != 24) return 65;
   UINT32 i1 = Sh3Ppc::dyn_ic_index(0x0c000d20);
   UINT32 i2 = Sh3Ppc::dyn_ic_index(0x0c000d40);
   if (Sh3Ppc::dyn_ic[i1].pc != 0x0c000d20 || !Sh3Ppc::dyn_ic[i1].entry) return 66;
   if (Sh3Ppc::dyn_ic[i2].pc != 0x0c000d40 || !Sh3Ppc::dyn_ic[i2].entry) return 67;
   ++dic_cases;
  }

  // 2) Cross-block self-modifying code at JMP @R5 target (separate 64B stamp line):
  // native store in caller marks code_stamp dirty, forcing DYN_IC bail & recompile.
  {
   sh3_drc_reset();
   // Caller at 0x0c000e00 (stamp line 0x38):
   // 0x0c000e00: tst r8, r8      (0x2888) [iter 1: r8==0 -> T=1, skip write]
   // 0x0c000e02: bt 0x0c000e06   (0x8900) [disp=0 -> pc+4=0xe06]
   // 0x0c000e04: mov.w r7, @r6   (0x2671) [writes 0x7009 to 0x0c000e40]
   // 0x0c000e06: add #1, r8      (0x7801)
   // 0x0c000e08: jmp @r5         (0x452b)
   // 0x0c000e0a: nop             (0x0009)
   // Target at 0x0c000e40 (stamp line 0x39):
   // 0x0c000e40: add #1, r0      (0x7001) -> overwritten on iter 2 to add #9, r0 (0x7009)
   // 0x0c000e42: dt r4           (0x4410)
   // 0x0c000e44: bf 0x0c000e00   (0x8bdc) [disp=(0xe00-0xe48)/2 = -36 = 0xdc]
   // 0x0c000e46: 0xffff
   UINT16 *p0 = (UINT16*)(ram + 0xe00);
   p0[0] = 0x2888; p0[1] = 0x8900; p0[2] = 0x2671; p0[3] = 0x7801; p0[4] = 0x452b; p0[5] = 0x0009;
   UINT16 *p1 = (UINT16*)(ram + 0xe40);
   p1[0] = 0x7001; p1[1] = 0x4410; p1[2] = 0x8bdc; p1[3] = 0xffff;
   state(1);
   m_pc = 0x0c000e00; m_r[0] = 0; m_r[4] = 4; m_r[5] = 0x0c000e40;
   m_r[6] = 0x0c000e40; m_r[7] = 0x7009; m_r[8] = 0;
   m_sh4_icount = 400;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 2000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 68;
   // Iter 1: +1, Iter 2..4: +9*3 = 27 -> total 28.
   if (got.pc != 0x0c000e46 || got.r[0] != 28 || got.r[8] != 4) return 69;
   ++dic_cases;
  }

  // 3) ROM indirect jump target (separate non-RAM ROM buffer -> stamp_ok == 2 -> &dyn_ic_zero) + sector & map invalidation.
  {
   sh3_drc_reset();
   UINT8 *rom_buf = (UINT8*)calloc(1, 0x10000);
   memset(rom_buf, 0xff, 0x10000);
   // 0x00000f00 (MAP_ROM -> backed by rom_buf, MemMapW[0] == NULL, outside ram_window):
   // 0x00000f00: jmp @r5 (0x452b); nop (0x0009)
   // 0x00000f20: add #5, r0 (0x7005); dt r4 (0x4410); bf 0xf00 (disp=(0xf00-0xf28)/2 = -20 = 0xec -> 0x8bec); 0xffff
   Sh3MapMemory(rom_buf, 0x00000000, 0x0000ffff, MAP_ROM);
   UINT16 *r0 = (UINT16*)(rom_buf + 0xf00);
   r0[0] = 0x452b; r0[1] = 0x0009;
   UINT16 *r1 = (UINT16*)(rom_buf + 0xf20);
   r1[0] = 0x7005; r1[1] = 0x4410; r1[2] = 0x8bec; r1[3] = 0xffff;
   state(1);
   m_pc = 0x00000f00; m_r[0] = 0; m_r[4] = 4; m_r[5] = 0x00000f20; m_sh4_icount = 200;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 1000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) { free(rom_buf); return 70; }
   if (got.pc != 0x00000f26 || got.r[0] != 20) { free(rom_buf); return 71; }
   UINT32 ir = Sh3Ppc::dyn_ic_index(0x00000f20);
   UINT32 zaddr = (UINT32)(uintptr_t)&Sh3Ppc::dyn_ic_zero;
   if (Sh3Ppc::dyn_ic[ir].pc != 0x00000f20 || Sh3Ppc::dyn_ic[ir].stamp_addr1 != zaddr || Sh3Ppc::dyn_ic[ir].stamp_addr2 != zaddr) { free(rom_buf); return 72; }

   // Sector reuse must invalidate sector 0 entries in DYN_IC.
   Sh3Ppc::arena_reuse_sector(0);
   if (Sh3Ppc::dyn_ic[ir].pc != 0xFFFFFFFFu) { free(rom_buf); return 73; }

   // AOT precompile must populate DYN_IC directly.
   sh3_drc_reset();
   UINT16 *ap = (UINT16*)(ram + 0x1000);
   ap[0] = 0x2fe6; ap[1] = 0x7001; ap[2] = 0x000b; ap[3] = 0x0009;
   Sh3DrcPrecompile(0x0c000000, 0x10000);
   if (Sh3Ppc::dyn_ic[Sh3Ppc::dyn_ic_index(0x0c001000)].pc != 0x0c001000) { free(rom_buf); return 74; }

   // Mapping change outside RAM window must clear DYN_IC cleanly.
   Sh3MapMemory(ram, 0x00000000, 0x0000ffff, MAP_ROM);
   free(rom_buf);
   if (Sh3Ppc::dyn_ic[Sh3Ppc::dyn_ic_index(0x0c001000)].pc != 0xFFFFFFFFu) return 75;
   ++dic_cases;
  }
  printf("EDGE 128KiB DYN_IC / JMP+BRAF / SMC-stamp / ROM-zero / sector-evict / AOT / map-reset PASS cases=%u\n", dic_cases);
 }
 {
  // Enhanced JIT T COPY tests: T_CR0 direct branch, T_COPY (r9) across CR0 clobbers,
  // T_ZERO/T_ONE folding (CLRT/SETT/DIV0U/TST#0), DT/CMP.PZ, ColdLongBranch & diamond merge.
  unsigned tc_cases = 0;
  Sh3SetDrcReadMirror(NULL,0,0,0);
  Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_RAM);
  Sh3SetDrcRam(NULL,0,0,0);
  if (Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000)) return 76;

  // 1) T producers (CR0 & non-CR0 & constant) x intervening op (none / ADD / MOV.L memguard)
  //    x consumer (BT / BF / BT.S / BF.S / ColdLongBranch / short-forward diamond + trailing BT).
  const UINT16 t_prods[] = {
   0x3120, 0x3122, 0x3123, 0x3126, 0x3127, // CMP/EQ, HS, GE, HI, GT
   0x8805, 0x2128, 0xc80f, 0xc855, 0xc800, // CMP/EQ #5, TST, TST #0f/#55/#00
   0x212c, 0x4111, 0x4115,                 // CMP/STR, CMP/PZ, CMP/PL
   0x4100, 0x4101, 0x4124, 0x4125,         // SHLL, SHLR, ROTCL, ROTCR
   0x612a, 0x312e, 0x312a, 0x2127, 0x3124, // NEGC, ADDC, SUBC, DIV0S, DIV1
   0x0008, 0x0018, 0x0019                  // CLRT, SETT, DIV0U
  };
  const UINT16 mid_ops[] = { 0x0009, 0x7301, 0x6452 }; // NOP, ADD #1,R3 (CR0-clean), MOV.L @R5,R4 (CR0-clobber)
  const UINT16 br_ops[]  = { 0x8904, 0x8b04, 0x8d04, 0x8f04 }; // BT, BF, BT/S, BF/S +4
  const UINT32 t_vals[]  = { 0u, 1u, 5u, 0x7fffffffu, 0x80000000u, 0xffffffffu, 0x12345678u };
  for (unsigned pi = 0; pi < sizeof(t_prods)/2; ++pi) {
   for (unsigned mi = 0; mi < sizeof(mid_ops)/2; ++mi) {
    for (unsigned bi = 0; bi < sizeof(br_ops)/2; ++bi) {
     for (unsigned vi = 0; vi < 4; ++vi) {
      state(1);
      m_r[0] = t_vals[(pi + vi) % 7];
      m_r[1] = t_vals[(pi + vi + 1) % 7];
      m_r[2] = t_vals[(pi + vi + 2) % 7];
      m_r[5] = 0x0c004000;
      m_sr = (m_sr & ~T) | (vi & 1);
      UINT16 *p = (UINT16*)(ram + 0x100);
      p[0] = t_prods[pi];
      p[1] = mid_ops[mi];
      p[2] = 0x0629; // MOVT R6 (verifies MOVT under T_ZERO/T_ONE/T_COPY/T_CR0)
      p[3] = br_ops[bi];
      p[4] = 0x7302; // delay slot or fallthrough
      p[5] = 0x0729; // MOVT R7 after branch fallthrough (verifies inferred T_ZERO/T_ONE)
      p[6] = 0xffff;
      p[9] = 0x7309; p[10] = 0xffff; // target at +4 from p[3]
      check();
      ++tc_cases;
     }
    }
   }
  }

  // 2) Short-forward diamond merge must NOT keep stale T after inner body modifies T!
  for (int t0 = 0; t0 < 2; ++t0) {
   for (int bf = 0; bf < 2; ++bf) {
    state(1);
    m_sr = (m_sr & ~T) | t0;
    m_r[0] = 0; m_r[1] = 0;
    UINT16 *p = (UINT16*)(ram + 0x100);
    // p[0]: BT/BF +2 (skips p[1], p[2], p[3] -> lands at p[4])
    // p[1]: SETT/CLRT (flips T on not-taken path!)
    // p[2]: ADD #1, R0
    // p[3]: NOP
    // p[4]: BT +2 (consumes merged T!)
    // p[5]: ADD #10, R1
    // p[6]: 0xffff
    p[0] = bf ? 0x8b02 : 0x8902;
    p[1] = t0 ? 0x0008 : 0x0018;
    p[2] = 0x7001;
    p[3] = 0x0009;
    p[4] = 0x8904;
    p[5] = 0x710a;
    p[6] = 0x0229; // MOVT R2
    p[7] = 0xffff;
    p[10] = 0x7105;
    p[11] = 0xffff;
    check();
    ++tc_cases;
   }
  }

  // 3) ColdLongBranch with T_CR0 & T_COPY & subsequent MOVT/BT on hot path.
  for (int eq = 0; eq < 2; ++eq) {
   for (int clobber = 0; clobber < 2; ++clobber) {
    state(1);
    m_r[1] = 42; m_r[2] = eq ? 42 : 99; m_r[5] = 0x0c004000; m_r[6] = 10;
    UINT16 *p = (UINT16*)(ram + 0x100);
    p[0] = 0x3120; // cmp/eq r2, r1
    p[1] = clobber ? 0x6452 : 0x0009; // MOV.L @R5,R4 (forces T_COPY) or NOP (T_CR0)
    p[2] = 0x8902; // bt 0x10a (ColdLongBranch)
    p[3] = 0x0009; // nop
    p[4] = 0xa004; // bra 0x114
    p[5] = 0x76ff; // add #-1, r6 (delay slot)
    p[6] = 0x0729; // movt r7 (hot taken path: T must be 1)
    p[7] = 0x7605; // add #5, r6
    p[8] = 0xffff;
    p[10] = 0x760a; p[11] = 0xffff;
    check();
    ++tc_cases;
   }
  }

  // 4) DT + BF self-loop and DT + MOV.L + BF (T_COPY across CR0 clobber).
  for (int clobber = 0; clobber < 2; ++clobber) {
   for (int init = 1; init <= 5; ++init) {
    state(1);
    m_r[3] = init; m_r[0] = 0; m_r[5] = 0x0c004000;
    UINT16 *p = (UINT16*)(ram + 0x100);
    p[0] = 0x7001; // add #1, r0
    p[1] = 0x4310; // dt r3
    p[2] = clobber ? 0x6452 : 0x0009;
    p[3] = 0x8bfb; // bf 0x100 (disp = (0x100 - 0x10a)/2 = -5 = 0xfb)
    p[4] = 0xffff;
    m_sh4_icount = 80;
    check();
    ++tc_cases;
   }
  }
  printf("EDGE JIT T COPY (T_CR0 / T_COPY r9 / T_ZERO / T_ONE / ColdLongBranch / diamond-merge / DT) PASS cases=%u\n", tc_cases);
 }
 {
  // Level 1 COLD SPLIT: 32 KiB bidirectional sub-window geometry, cold-in-cold
  // SlowMemStub + BlockExit (ColdLongBranch with memory op), and multi-window rollover.
  unsigned cs_cases = 0;
  Sh3SetDrcReadMirror(NULL,0,0,0);
  Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_RAM);
  Sh3SetDrcRam(NULL,0,0,0);
  if (Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000)) return 77;
  sh3_drc_reset();

  // 1) Verify hot/cold physical separation inside the first 32 KiB sub-window.
  {
   UINT16 *p = (UINT16*)(ram + 0x100);
   p[0] = 0x6452; // mov.l @r5, r4 (emits SlowMemStub + BlockExit in cold_buf)
   p[1] = 0x8902; // bt 0x10a (ColdLongBranch -> emits cold branch in cold_buf)
   p[2] = 0x6352; // mov.l @r5, r3 (mid_op in cold_buf -> emits cold-to-cold SlowMemStub + guard!)
   p[3] = 0xa005; // bra 0x114 (pc=0x106+4+5*2=0x114)
   p[4] = 0x6252; // mov.l @r5, r2 (slot_op in cold_buf -> guarded delay slot in cold_buf!)
   p[5] = 0x7001; // add #1, r0 (hot taken path)
   p[6] = 0xffff;
   p[10] = 0x7009; p[11] = 0xffff; // target 0x114
   Sh3Ppc::Block blk;
   Sh3Ppc::compile(blk, 0x0c000100, p);
   if (!blk.entry || !Sh3Ppc::last_hot_words || !Sh3Ppc::last_cold_words) return 78;
   unsigned hoff = (unsigned)(Sh3Ppc::last_hot_ptr - Sh3Ppc::code);
   unsigned coff = (unsigned)(Sh3Ppc::last_cold_ptr - Sh3Ppc::code);
   if (hoff < Sh3Ppc::win_start || hoff >= coff || coff + Sh3Ppc::last_cold_words > Sh3Ppc::win_end) return 79;
   if ((coff - hoff) * 4u > 32764u) return 80;
   // Execute both taken (hot) and not-taken (cold-to-cold SlowMemStub: RAM, unaligned, and handler!)
   const UINT32 addrs[] = { 0x0c00a000u, 0x0c00a001u, 0x10000400u };
   for (int t = 0; t < 2; ++t) {
    for (unsigned ai = 0; ai < 3; ++ai) {
     state(1);
     m_pc = 0x0c000100; m_r[0] = 0; m_r[5] = addrs[ai];
     m_sr = (m_sr & ~T) | t;
     m_sh4_icount = 40;
     check();
     ++cs_cases;
    }
   }
  }

  // 2) Multi-window rollover test: force win_start to roll across >= 2 32 KiB sub-windows
  //    and verify chained execution + RAS + DYN_IC + guards across window boundaries.
  {
   sh3_drc_reset();
   unsigned initial_win_start = Sh3Ppc::win_start;
   // Callee at 0x0c000600: add #1, r1; rts; nop
   UINT16 *callee = (UINT16*)(ram + 0x600);
   callee[0] = 0x7101; callee[1] = 0x000b; callee[2] = 0x0009;
   // Fill RAM 0x2000..0x47ff with 320 distinct 32-byte blocks; data lives at 0x0c00a000.
   const unsigned NBLK = 320;
   for (unsigned bi = 0; bi < NBLK; ++bi) {
    UINT32 bpc = 0x0c002000u + bi * 32u;
    UINT16 *q = (UINT16*)(ram + 0x2000u + bi * 32u);
    q[0] = 0x6452; // mov.l @r5, r4 (adds SlowMemStub + guard)
    q[1] = 0x2542; // mov.l r4, @r5 (adds SlowMemStub + CodeWriteCheck + mark_store)
    q[2] = 0x3440; // cmp/eq r4, r4
    q[3] = 0x8b02; // bf +2 (conditional exit in cold_buf)
    q[4] = 0x7001; // add #1, r0
    q[5] = 0x460b; // jsr @r6 (calls 0x0c000600, emits ras_push + ras_stub in cold_buf)
    q[6] = 0x0009; // nop
    if (bi + 1 < NBLK) {
     // bra next block (bpc + 32): disp = ((bpc+32) - (bpc+14+4))/2 = 14/2 = 7 -> 0xa007
     q[7] = 0xa007; q[8] = 0x0009;
    } else {
     q[7] = 0xffff; q[8] = 0xffff;
    }
    Sh3Ppc::Block tmp;
    Sh3Ppc::compile(tmp, bpc, q);
    if (!tmp.entry) return 81;
    Sh3Ppc::Block tmp2;
    Sh3Ppc::compile(tmp2, bpc + 14u, q + 7);
    if (!tmp2.entry && bi + 1 < NBLK) return 82;
   }
   if (Sh3Ppc::win_start < initial_win_start + Sh3Ppc::WIN_WORDS * 2u) return 83;

   // Execute the entire 320-block cross-window chain (including host 4 KiB page-boundary
   // delay-slot handoffs, matching sh4.cpp's outer loop) and compare with interpreter!
   sh3_drc_reset();
   state(1);
   m_pc = 0x0c002000u; m_r[0] = 0; m_r[1] = 0; m_r[5] = 0x0c00a000u; m_r[6] = 0x0c000600u;
   m_sh4_icount = 8000;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   unsigned outer_wd = 0;
   while (m_sh4_icount > 0 && outer_wd++ < 1000 &&
          (m_delay || *(UINT16*)(ram + (m_pc & 0xffffu)) != 0xffffu)) {
    if (m_delay || !sh3_drc_dispatch_impl<true, false>()) step();
   }
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 25000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 84;
   if (got.r[0] != NBLK || got.r[1] != NBLK) return 85;
   if (Sh3Ppc::win_start < initial_win_start + Sh3Ppc::WIN_WORDS * 2u) return 86;
   ++cs_cases;
  }
  printf("EDGE Level 1 COLD SPLIT (32KiB bi-dir windows / cold-in-cold stubs / multi-window rollover) PASS cases=%u\n", cs_cases);
 }
 {
  // 3-instruction xoris/cmplwi 4-way Polymorphic Inline Cache (PIC) + megamorphic
  // degradation to DYN_IC + ROM direct jump + SMC/sector/mapping invalidation.
  unsigned pic_cases = 0;
  Sh3SetDrcReadMirror(NULL,0,0,0);
  Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_RAM);
  Sh3SetDrcRam(NULL,0,0,0);
  if (Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000)) return 87;
  sh3_drc_reset();

  // 1) 4-way polymorphic JSR @R5 + RTS learning, then 5th+6th targets degrade to megamorphic DYN_IC.
  {
   for (unsigned k = 0; k < 6; ++k) {
    UINT16 *c = (UINT16*)(ram + 0x1900u + k * 0x20u);
    c[0] = (UINT16)(0x7000u | (k + 1u));
    c[1] = 0x000b;
    c[2] = 0x0009;
   }
   UINT32 *tbl = (UINT32*)(ram + 0x4000u);
   for (unsigned i = 0; i < 8; ++i) tbl[i] = 0x0c001900u + (i & 3u) * 0x20u;
   UINT16 *p = (UINT16*)(ram + 0x1800u);
   p[0] = 0x6566; p[1] = 0x450b; p[2] = 0x0009; p[3] = 0x4410; p[4] = 0x8bfa; p[5] = 0xffff;

   state(1);
   m_pc = 0x0c001800u; m_r[0] = 0; m_r[4] = 8; m_r[6] = 0x0c004000u; m_sh4_icount = 400;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 2000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 88;
   if (got.pc != 0x0c00180au || got.r[0] != 20u) return 89;
   if (Sh3Ppc::pic_site_count != 1u) return 90;
   const Sh3Ppc::PicSite &ps = Sh3Ppc::pic_sites[1];
   if (ps.megamorphic != 0) return 91;
   for (int w = 0; w < 4; ++w) {
    UINT32 exp_pc = 0x0c001900u + (UINT32)w * 0x20u;
    if (ps.way_dst_sector[w] == 0xFF || ps.way_target_pc[w] != exp_pc) return 92;
    if (ps.way_check[w][0] != (0x6ce00000u | (exp_pc >> 16))) return 93;
    if (ps.way_check[w][1] != (0x28000000u | (exp_pc & 0xffffu))) return 94;
   }

   // Run 5th + 6th distinct targets through the SAME PIC site -> triggers megamorphic degradation to DYN_IC.
   tbl[0] = 0x0c001980u; tbl[1] = 0x0c0019a0u; tbl[2] = 0x0c001900u;
   tbl[3] = 0x0c0019a0u; tbl[4] = 0x0c001980u; tbl[5] = 0x0c001960u;
   state(1);
   m_pc = 0x0c001800u; m_r[0] = 0; m_r[4] = 6; m_r[6] = 0x0c004000u; m_sh4_icount = 400;
   before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 2000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) return 95;
   if (got.pc != 0x0c00180au || got.r[0] != 27u) return 96;
   if (ps.megamorphic != 1) return 97;
   INT32 exp_rel = (INT32)((char*)Sh3Ppc::shared_shadow_lookup - (char*)ps.miss_branch);
   if (*ps.miss_branch != (0x48000000u | ((UINT32)exp_rel & 0x03fffffcu))) return 98;

   // Single-target invalidation must reset way 0 xoris/cmplwi back to 0xFFFF sentinel.
   Sh3Ppc::pic_invalidate_target_pc(0x0c001900u);
   if (ps.way_dst_sector[0] != 0xFF || ps.way_check[0][0] != 0x6ce0ffffu || ps.way_check[0][1] != 0x2800ffffu) return 99;
   ++pic_cases;
  }

  // 2) ROM direct-jump PIC (no stamp check) + mapping-change full invalidation.
  {
   sh3_drc_reset();
   UINT8 *rom_buf = (UINT8*)calloc(1, 0x10000);
   memset(rom_buf, 0xff, 0x10000);
   Sh3MapMemory(rom_buf, 0x00000000, 0x0000ffff, MAP_ROM);
   UINT16 *r0 = (UINT16*)(rom_buf + 0x1000u);
   r0[0] = 0x452b; r0[1] = 0x0009;
   UINT16 *r1 = (UINT16*)(rom_buf + 0x1040u);
   r1[0] = 0x7003; r1[1] = 0x4410; r1[2] = 0x8bdc; r1[3] = 0xffff;
   state(1);
   m_pc = 0x00001000u; m_r[0] = 0; m_r[4] = 5; m_r[5] = 0x00001040u; m_sh4_icount = 200;
   Sh3PpcState before = sh3_ppc_state;
   memcpy(saved, ram, 0x10000);
   sh3_drc_dispatch_impl<true, false>();
   Sh3PpcState got = sh3_ppc_state;
   memcpy(actual, ram, 0x10000);
   sh3_ppc_state = before; memcpy(ram, saved, 0x10000);
   unsigned wd = 0;
   while (m_sh4_icount > got.icount && wd++ < 1000) step();
   if (memcmp(&sh3_ppc_state, &got, sizeof(got)) != 0 || memcmp(ram, actual, 0x10000) != 0) { free(rom_buf); return 100; }
   if (got.pc != 0x00001046u || got.r[0] != 15u) { free(rom_buf); return 101; }
   if (Sh3Ppc::pic_site_count != 1u || Sh3Ppc::pic_sites[1].way_target_pc[0] != 0x00001040u) { free(rom_buf); return 102; }
   Sh3MapMemory(ram, 0x00000000, 0x0000ffff, MAP_ROM);
   free(rom_buf);
   if (Sh3Ppc::pic_sites[1].way_dst_sector[0] != 0xFF || Sh3Ppc::pic_sites[1].way_check[0][0] != 0x6ce0ffffu) return 103;
   ++pic_cases;
  }
  printf("EDGE 3-insn xoris/cmplwi 4-way PIC / megamorphic->DYN_IC / ROM-direct / invalidate PASS cases=%u\n", pic_cases);
 }
 {
  // Entry dcbt code prefetch (SALVIA_CV1K_CODE_PREFETCH): default 0 emits no dcbt;
  // 1 and 2 prepend 3/5-word dcbt prologues on long blocks (>32 / >64 words) while
  // keeping self-loops, cross-buffer branches, and execution bit-exact.
  unsigned pf_cases = 0;
  Sh3SetDrcReadMirror(NULL,0,0,0);
  Sh3MapMemory(ram,0x0c000000,0x0c00ffff,MAP_RAM);
  Sh3SetDrcRam(NULL,0,0,0);
  if (Sh3SetDrcRam(ram,0x0c000000,0x10000,0x10000)) return 104;
  UINT16 *p = (UINT16*)(ram + 0x1b00u);
  unsigned n = 0;
  for (unsigned k = 0; k < 10; ++k) {
   p[n++] = 0x6452; // mov.l @r5, r4
   p[n++] = 0x304c; // add r4, r0
   p[n++] = 0x7001; // add #1, r0
  }
  p[n++] = 0x4310; // dt r3
  p[n++] = (UINT16)(0x8b00u | ((UINT8)(-(int)(n + 2)))); // bf 0x1b00
  p[n++] = 0xffff;

  Sh3Ppc::sh3_code_prefetch_lines = 0;
  sh3_drc_reset();
  Sh3Ppc::Block blk0;
  Sh3Ppc::compile(blk0, 0x0c001b00u, p);
  if (!blk0.entry || Sh3Ppc::last_hot_words <= 64u) return 105;
  if (Sh3Ppc::last_hot_ptr[2] == 0x7c005a2cu) return 106;
  ++pf_cases;

  for (int pf = 1; pf <= 2; ++pf) {
   Sh3Ppc::sh3_code_prefetch_lines = pf;
   sh3_drc_reset();
   Sh3Ppc::Block blkp;
   Sh3Ppc::compile(blkp, 0x0c001b00u, p);
   if (!blkp.entry) return 107;
   if (Sh3Ppc::last_hot_ptr[2] != 0x7c005a2cu) return 108; // dcbt 0, r11
   if (pf == 2 && Sh3Ppc::last_hot_ptr[4] != 0x7c0b022cu) return 109; // dcbt r11, r0
   state(1);
   *(UINT32*)(ram + 0x4000u) = 7u;
   m_pc = 0x0c001b00u; m_r[0] = 0; m_r[3] = 4; m_r[5] = 0x0c004000u; m_sh4_icount = 400;
   check();
   ++pf_cases;
  }
  Sh3Ppc::sh3_code_prefetch_lines = SALVIA_CV1K_CODE_PREFETCH;
  printf("EDGE SALVIA_CV1K_CODE_PREFETCH (0/1/2 lines dcbt prologue + self-loop) PASS cases=%u\n", pf_cases);
 }
 Sh3SetDrcRam(NULL,0,0,0);
 printf("PASS %u cases compiled %u fallback %u\n",cases,compiled,fallback);
 Sh3Exit();return 0;
}
