// Runs SWEET-16 code on AppleWin's 65C02 core two ways:
//   1. Wozniak's interpreter in the Apple II ROM ($F689)
//   2. the ISA16 engine model
// and compares registers and memory.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <random>
#include <vector>
typedef uint8_t BYTE; typedef uint16_t WORD; typedef unsigned UINT; typedef unsigned long ULONG;
typedef BYTE* LPBYTE; typedef WORD* LPWORD; typedef unsigned short USHORT;
#define __forceinline inline
struct regsrec { BYTE a,x,y,ps; WORD pc,sp; BYTE bJammed; } regs;
enum { AF_SIGN=128,AF_OVERFLOW=64,AF_RESERVED=32,AF_BREAK=16,AF_DECIMAL=8,AF_INTERRUPT=4,AF_ZERO=2,AF_CARRY=1 };
enum { MEM_Normal, MEM_IORead };
enum eCpuType { CPU_6502=1, CPU_65C02, CPU_Z80 };
const WORD _6502_STACK_BEGIN=0x100,_6502_STACK_END=0x1FF,_6502_STACK_PAGE=1,_6502_INTERRUPT_VECTOR=0xFFFE,_6502_NMI_VECTOR=0xFFFA,APPLE_IO_BEGIN=0xC000;
typedef BYTE (*iofunction)(WORD,WORD,BYTE,BYTE,ULONG);
static BYTE ram[0x10001]; static LPBYTE mem=ram; static BYTE dirtyPg[256]; static LPBYTE memdirty=dirtyPg, memVidHD=nullptr;
static LPBYTE memshadow[256], memwrite[256]; static BYTE memreadPageType[256];
static iofunction IORead[256], IOWrite[256];
static void (*g_appletiniWriteObserver)(WORD,BYTE,LPBYTE,ULONG)=nullptr; // used by Windows AppleWin only
static uint32_t g_bmIRQ=0; static bool nmiFlank=false, bad=false;
static BYTE MemReadFloatingBus(ULONG){return 0;}
static BYTE IO_F8xx(WORD,WORD,BYTE,BYTE,ULONG){return 0;}
static eCpuType GetActiveCpu(){return CPU_65C02;}
static uint32_t z80_mainloop(ULONG,ULONG){return 0;}
static void NTSC_VideoUpdateCycles(long){}
static void DoIrqProfiling(uint32_t){}
static void CheckSynchronousInterruptSources(UINT,ULONG){}
static const uint32_t g_appletiniBusStep=0; static const UINT g_appletiniSlotSlowCycles=0,g_appletiniTargetHz=0,kAppletiniTurbo=1; static UINT g_appletiniTurboTicks;
static void AppletiniTurboFetch(WORD,BYTE){} static ULONG AppletiniBusCycles(ULONG c,uint32_t,bool,BYTE){return c;}
#include "source/CPU/cpu_general.inl"
#include "source/CPU/cpu_instructions.inl"
static void Fetch(BYTE& op, ULONG c){ op=((regs.pc&0xF000)==0xC000)?IORead[(regs.pc>>4)&255](regs.pc,regs.pc,0,0,c):mem[regs.pc]; regs.pc++; }
#define TAKE(vec) _PUSH(regs.pc>>8) _PUSH(regs.pc&0xFF) EF_TO_AF _PUSH(regs.ps&~AF_BREAK) regs.ps|=AF_INTERRUPT; regs.ps&=~AF_DECIMAL; regs.pc=*(WORD*)(mem+vec); UINT uExtraCycles=0; CYC(7) return true;
static bool NMI(ULONG& uExecutedCycles,bool& flagc,bool& flagn,bool& flagv,bool& flagz){ if(!nmiFlank) return false; nmiFlank=false; TAKE(_6502_NMI_VECTOR) }
static bool IRQ(ULONG& uExecutedCycles,bool& flagc,bool& flagn,bool& flagv,bool& flagz){ if(!g_bmIRQ||(regs.ps&AF_INTERRUPT)) return false; TAKE(_6502_INTERRUPT_VECTOR) }
// $1EF-$1F0 hold the JSR return address. The rest of the stack page is ROM interpreter scratch.
static bool ok(uint16_t a){ return a<0x20||a==0x1EF||a==0x1F0||(a>=0x800&&a<0xC000); }
static int page1=0; // a call legitimately makes 2 reads (capture) and 2 writes (patch) here
static uint8_t Isa16BusRead(uint16_t a,ULONG){ page1+=(a>>8)==1; if(!ok(a)) bad=true; return mem[a]; }
static void Isa16BusWrite(uint16_t a,uint8_t v,ULONG){ page1+=(a>>8)==1; if(!ok(a)) bad=true; if(memwrite[a>>8]) mem[a]=v; }
static bool g_isa16Present=false;
#include "source/CPU/cpu_isa16.inl"
#define HEATMAP_X(a)
#define READ(addr) _READ(addr)
#define WRITE(value) _WRITE(value)
#include "source/CPU/cpu65C02.h"

static BYTE isaR(WORD,WORD a,BYTE,BYTE,ULONG){return g_isa16.ioRead(a&15);}
static BYTE isaW(WORD,WORD a,BYTE,BYTE v,ULONG){g_isa16.ioWrite(a&15,v);return 0;}
static BYTE ioNull(WORD,WORD,BYTE,BYTE,ULONG){return 0;}
static std::vector<BYTE> rom;
static int checks=0, fails=0;
#define CHECK(c,...) do{ ++checks; if(!(c)){ ++fails; if(fails<20){ printf("FAIL %s:%d ",#c,__LINE__); printf(__VA_ARGS__); puts(""); } } }while(0)

static void boot(){
	memset(ram,0,sizeof ram); memcpy(ram+0xD000,rom.data(),0x3000);
	for(int i=0;i<256;i++){memshadow[i]=ram+i*256;memwrite[i]=i<0xC0?ram+i*256:nullptr;IORead[i]=IOWrite[i]=ioNull;}
	IORead[0x0D]=isaR; IOWrite[0x0D]=isaW; // $C0D0-$C0DF
	regs.a=0x11;regs.x=0x22;regs.y=0x33;regs.ps=0x30;regs.sp=0x1F0;regs.pc=0x300; g_bmIRQ=0;nmiFlank=false;bad=false;page1=0;
	g_isa16.reset(); for(int i=0;i<32;i++) g_isa16.snoopWrite(i,0); g_isa16Present=true; g_appletiniWriteObserver=[](WORD a,BYTE v,LPBYTE,ULONG){g_isa16.snoopWrite(a,v);};
}
// EXIT resolves to IDLE at the next fetch, so accept it once the RTS has landed
static bool active(){ auto s=g_isa16.getState(); return s!=Isa16::State::Idle&&s!=Isa16::State::Exit; }
static ULONG go(WORD stop,int max=400000){ ULONG c=0; while(regs.pc!=stop||active()){ if(!max--) return 0; c+=Cpu65C02(0,false);} return c; }
static void put(WORD a,std::vector<int> b){ for(int v:b) ram[a++]=(BYTE)v; }
static void z(int n,WORD v){ ram[2*n]=v&255; ram[2*n+1]=v>>8; g_isa16.snoopWrite(2*n,v&255); g_isa16.snoopWrite(2*n+1,v>>8); }
static void enable(WORD entry=0xF689){ g_isa16.ioWrite(2,entry&255);g_isa16.ioWrite(3,entry>>8);g_isa16.ioWrite(4,0);g_isa16.ioWrite(5,0x0B);g_isa16.ioWrite(1,1); }
struct Snap{ regsrec r; std::vector<BYTE> m; ULONG c; };
static Snap snap(ULONG c){ return {regs,std::vector<BYTE>(ram,ram+0x10000),c}; }
static int diff(const Snap&a,const Snap&b){ // -1 = same. $45-$49 and stack below SP are ROM scratch
	if(memcmp(&a.r,&b.r,offsetof(regsrec,bJammed))) return 0x10000;
	for(int i=0;i<0x10000;i++){ if((i>=0x45&&i<=0x49)||(i>=0x100&&i<=0x1F0)) continue; if(a.m[i]!=b.m[i]) return i; } return -1; }

static void differential(int n){
	std::mt19937 g(16); auto R=[&](int k){return int(g()%k);}; int used=0,tried=0; long ops[16]={},ro=0,en=0;
	while(used<n){ ++tried; boot();
		std::vector<int> p; int len=3+R(22);
		for(int i=0;i<16;i++) z(i,R(3)?0x2000+R(0x4000):R(65536));
		for(int i=0;i<256;i++) ram[0x2000+R(0x4000)]=R(256);
		for(int i=0;i<len;i++){ int h=R(16),lo=R(16);
			if(h==0){ do lo=R(13); while(lo==10); if(lo==0&&R(4)) lo=1+R(9); p.push_back(lo); if(lo&&lo!=11) p.push_back(R(12)?R(8):(256-R(12))&255); }
			else { p.push_back(h*16+lo); if(h==1){ int v=R(4)?0x2000+R(0x4000):R(65536); if(lo==15) v=0x800+R(40); p.push_back(v&255);p.push_back(v>>8);} } }
		for(int i=0;i<6;i++) p.push_back(0);
		// JSR SW16 at $07FD; stop wherever RTN lands
		put(0x7FD,{0x20,0x89,0xF6}); put(0x800,p); regs.pc=0x7FD; regs.a=R(256);regs.x=R(256);regs.y=R(256);regs.ps=0x30|(R(256)&0xC3)|(R(2)?8:0);
		std::vector<BYTE> m0(ram,ram+0x10000); regsrec r0=regs;
		enable(); ULONG c=0; int k=0; bool r14bad=false;
		do{ c+=Cpu65C02(0,false); if((g_isa16.reg(14)>>8)>=32) r14bad=true; }while((k<1||active())&&++k<600&&!bad);
		if(bad||page1!=4||r14bad||k>=600||active()||g_isa16.getCause()||g_isa16.getReason()==Isa16::Reason::Bk) continue;
		WORD stop=regs.pc; Snap e=snap(c);
		memcpy(ram,m0.data(),0x10000); regs=r0; g_isa16.reset();
		ULONG s=0; int lim=2000000; do s+=Cpu65C02(0,false); while(!(regs.pc==stop&&(regs.sp&255)==(r0.sp&255))&&--lim);
		Snap q=snap(s); int d=diff(e,q);
		CHECK(d<0&&lim,"trial %d first difference at $%X (engine %02X rom %02X)",used,d,d<65536?e.m[d]:0,d<65536?q.m[d]:0);
		for(int b:p) ops[b>>4]++; ro+=s; en+=c; ++used; }
	printf("differential: %d random programs compared with the ROM (%d generated, %d outside test limits)\n",used,tried,tried-used);
}

static const std::vector<int> SUM={0x11,0,3,0x12,5,0,0x13,0,0,0x14,0x50,0,0x61,0xA3,0x33,0xF2,7,0xFA,0x23,0x74,0};
static void sumSetup(){ boot(); for(int i=0;i<5;i++) put(0x300+2*i,{i+1,0}); put(0x7FD,{0x20,0x89,0xF6}); put(0x800,SUM); regs.pc=0x7FD; }
static const WORD SUMEND=0x800+21;

int main(int ac,char**av){
	FILE*f=fopen(av[1],"rb"); rom.resize(0x3000); if(!f||fread(rom.data(),1,0x3000,f)!=0x3000) return 2; fclose(f);
	int n=ac>2?atoi(av[2]):20000;
	differential(n);

	// Cycle counts
	sumSetup(); ULONG rs=go(SUMEND); CHECK(ram[0x50]==15&&ram[0x51]==0,"ROM sum"); Snap a=snap(rs);
	sumSetup(); enable(); ULONG es=go(SUMEND); Snap b=snap(es); CHECK(diff(a,b)<0,"sum differs at $%X",diff(a,b));
	printf("5-word sum: ROM %lu cycles, ISA16 %lu cycles, %.1fx\n",rs,es,double(rs)/es);
	auto mv=[&](bool on){ boot(); put(0x7FD,{0x20,0x89,0xF6,0x41,0x52,0xF3,7,0xFB,0}); for(int i=0;i<256;i++)ram[0x2000+i]=i^0x5A; z(1,0x2000);z(2,0x3000);z(3,256); regs.pc=0x7FD; if(on)enable(); ULONG c=go(0x806); CHECK(!memcmp(ram+0x2000,ram+0x3000,256),"move"); return c; };
	ULONG rm=mv(false),em=mv(true); printf("256-byte move (Wozniak's MLOOP): ROM %lu cycles, ISA16 %lu cycles, %.1fx\n",rm,em,double(rm)/em);

	// Speed table: the same three tasks as ROM SWEET-16, ISA8 (native 65C02) and ISA16.
	// Every count runs from the JSR to the instruction after the call.
	struct Task { const char* name; std::vector<int> isa16, simple, fast; WORD src, dst; int len; };
	const std::vector<int> mvSimple={0xB2,2,0x92,4,0xE6,2,0xD0,2,0xE6,3,0xE6,4,0xD0,2,0xE6,5,0xA5,6,0xD0,2,0xC6,7,0xC6,6,0xA5,6,5,7,0xD0,0xE2,0x60};
	const std::vector<int> mvFast={0xA0,0,0xA6,7,0xF0,14,0xB1,2,0x91,4,0xC8,0xD0,0xF9,0xE6,3,0xE6,5,0xCA,0xD0,0xF2,0xA6,6,0xF0,8,0xB1,2,0x91,4,0xC8,0xCA,0xD0,0xF8,0x60};
	const std::vector<int> mv16={0x41,0x52,0xF3,7,0xFB,0};
	const std::vector<int> sum8={0xA9,0,0x85,0x50,0x85,0x51,0xAA,0x18,0xBD,0,3,0x65,0x50,0x85,0x50,0xBD,1,3,0x65,0x51,0x85,0x51,0xE8,0xE8,0xE0,10,0xD0,0xEB,0x60};
	const Task tasks[]={{"5-word sum",SUM,{},sum8,0x300,0x50,0},{"256-byte move",mv16,mvSimple,mvFast,0x2000,0x4000,256},{"4096-byte move",mv16,mvSimple,mvFast,0x2000,0x4000,4096}};
	puts("task             ROM cyc  ISA8 simple  ISA8 fast  ISA16   code bytes (simple/fast/ISA16)");
	for(const Task& t:tasks){ ULONG c[4]={};
		for(int v=0;v<4;v++){ const bool native=v==1||v==2; const std::vector<int>& code=v==1?t.simple:v==2?t.fast:t.isa16; if(code.empty()) continue;
			boot(); if(t.len){ for(int i=0;i<t.len;i++) ram[t.src+i]=BYTE(i*7^i>>8); z(1,t.src); z(2,t.dst); z(3,t.len); } else for(int i=0;i<5;i++) put(0x300+2*i,{(i+1)*0x1111&255,(i+1)*0x1111>>8});
			WORD end; if(native){ put(0x7FD,{0x20,0,9}); put(0x900,code); end=0x800; } else { put(0x7FD,{0x20,0x89,0xF6}); put(0x800,code); end=WORD(0x800+code.size()); }
			if(v==3) enable(); regs.pc=0x7FD; c[v]=go(end,4000000);
			if(t.len) CHECK(c[v]&&!memcmp(ram+t.src,ram+t.dst,t.len)&&!ram[t.dst+t.len],"%s variant %d",t.name,v);
			else CHECK(c[v]&&(ram[0x50]|ram[0x51]<<8)==0xFFFF,"%s variant %d",t.name,v); }
		printf("%-15s %8lu %12lu %10lu %6lu   %zu/%zu/%zu\n",t.name,c[0],c[1],c[2],c[3],t.simple.size(),t.fast.size(),t.isa16.size()); }

	// IRQ and NMI at every loop boundary, in turn
	int irqs=0;
	for(int kind=0;kind<3;kind++) for(int at=0;at<200;at++){ // 0 IRQ, 1 NMI, 2 both
		sumSetup(); enable(); ram[0xFFFE]=0;ram[0xFFFF]=0x0A;ram[0xFFFA]=0x40;ram[0xFFFB]=0x0A;
		put(0xA00,{0x48,0x8A,0x48,0xEE,0,0x40,0xA6,2,0xE8,0x86,0x16,0x68,0xAA,0x68,0x40}); // handler reads R1L, writes R11L
		put(0xA40,{0xEE,1,0x40,0x40}); int k=0; bool fired=false;
		while((regs.pc!=SUMEND||active())&&k<2000){ if(k++==at){ fired=true; if(kind!=1)g_bmIRQ=1; if(kind){nmiFlank=true;g_isa16.nmiEdge();} }
			int before=ram[0x4000]; Cpu65C02(0,false); if(ram[0x4000]!=before) g_bmIRQ=0; }
		if(!fired) break; for(int q=0;q<40&&(g_bmIRQ||nmiFlank);q++){int before=ram[0x4000];Cpu65C02(0,false);if(ram[0x4000]!=before)g_bmIRQ=0;}
		CHECK(k<2000,"hang kind %d at %d",kind,at); CHECK(ram[0x50]==15&&ram[0x51]==0,"sum kind %d at %d: %d",kind,at,ram[0x50]);
		CHECK(ram[0x4000]==(kind!=1)&&ram[0x4001]==(kind!=0),"count kind %d at %d: %d %d",kind,at,ram[0x4000],ram[0x4001]);
		if(!active()&&regs.pc==SUMEND) CHECK((regs.sp&255)==0xF0&&regs.a==0x11&&regs.x==0x22&&regs.y==0x33,"CPU regs kind %d at %d",kind,at); ++irqs; }
	printf("interrupts: %d injection points\n",irqs);

	// At every point where an interrupt is taken, $00-$1F must equal the engine's registers
	int snaps=0; for(int at=0;at<45;at++){ sumSetup(); enable(); ram[0xFFFA]=0x40;ram[0xFFFB]=0x0A; ram[0xA40]=0x40; int k=0;
		while((regs.pc!=SUMEND||active())&&k<500){ if(k++==at){nmiFlank=true;g_isa16.nmiEdge();} Cpu65C02(0,false);
			if(regs.pc==0xA40&&active()){ ++snaps; for(int i=0;i<16;i++) CHECK((ram[2*i]|ram[2*i+1]<<8)==g_isa16.reg(i),"stale R%d at %d",i,at); } } }
	CHECK(snaps>30,"only %d snapshots",snaps); printf("register mirror checked at %d interrupts\n",snaps);

	// Handler edits R3 (running sum) in zero page: the engine must see it
	sumSetup(); enable(); ram[0xFFFA]=0x40;ram[0xFFFB]=0x0A; put(0xA40,{0xE6,7,0x40}); for(int i=0;i<10;i++)Cpu65C02(0,false); nmiFlank=true;g_isa16.nmiEdge(); go(SUMEND); CHECK(ram[0x51]==1,"mirror write %d",ram[0x51]);
	// IRQ held low with I=1: completes without entering the handler
	sumSetup(); enable(); regs.ps|=AF_INTERRUPT; g_bmIRQ=1; ULONG ms=go(SUMEND); CHECK(ram[0x50]==15,"masked"); printf("masked IRQ held low: %lu cycles\n",ms);
	// BK, undefined opcodes, nested call, abort, reset, disabled
	boot(); enable(); ram[0xFFFE]=0;ram[0xFFFF]=0x0A; put(0x7FD,{0x20,0x89,0xF6,0x15,0x34,0x12,0x0A,0}); regs.pc=0x7FD; go(0xA00);
	CHECK(ram[0x1F0]==8&&ram[0x1EF]==5&&(ram[0x1EE]&0x10)&&ram[10]==0x34&&ram[11]==0x12,"BK frame %02X%02X",ram[0x1F0],ram[0x1EF]);
	for(int op=13;op<16;op++){ boot(); enable(); put(0x7FD,{0x20,0x89,0xF6,0xE5,op}); regs.pc=0x7FD; go(0xB00); CHECK(g_isa16.getCause()==1&&(regs.sp&255)==0xF0&&ram[30]==1&&ram[31]==8&&ram[10]==1,"undef %X R15=%02X%02X",op,ram[31],ram[30]); }
	auto suspend=[&]{ sumSetup(); enable(); ram[0xFFFA]=0x40;ram[0xFFFB]=0x0A; put(0xA40,{0xEA,0x20,0x89,0xF6,0}); for(int i=0;i<9;i++)Cpu65C02(0,false); nmiFlank=true;g_isa16.nmiEdge(); while(regs.pc!=0xA41)Cpu65C02(0,false); };
	suspend(); go(0xB00); CHECK(g_isa16.getCause()==2,"nested");
	suspend(); g_isa16.ioWrite(1,1); CHECK(g_isa16.busy(),"busy"); g_isa16.ioWrite(1,2); CHECK(!g_isa16.busy(),"abort");
	suspend(); g_isa16.reset(); CHECK(!g_isa16.busy()&&!g_isa16.enabled()&&!g_isa16.valid(),"reset");
	sumSetup(); g_isa16.ioWrite(1,1); CHECK(go(SUMEND)==rs,"EN without VALID must run the ROM");
	// Control block through real 6502 code
	boot(); put(0x300,{0xAD,0xD0,0xC0,0x85,0x60,0xA9,0x89,0x8D,0xD2,0xC0,0xA9,0xF6,0x8D,0xD3,0xC0,0x9C,0xD4,0xC0,0xA9,0x0B,0x8D,0xD5,0xC0,0xA9,1,0x8D,0xD1,0xC0,0xAD,0xD1,0xC0,0x85,0x61}); go(0x321); CHECK(ram[0x60]==0x16&&ram[0x61]==0x41,"io %02X %02X",ram[0x60],ram[0x61]);
	printf("%d checks, %d failures\n",checks,fails); return fails!=0;
}
