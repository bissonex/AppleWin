// Glue between AppleWin's 65C02 loop and the ISA16 engine model.
// The includer provides: regs, mem, g_bmIRQ, g_isa16Present, Isa16BusRead(), Isa16BusWrite().
#include "Isa16.h"

struct Isa16AppleBus : Isa16::Bus
{
	ULONG cycles = 0;
	uint8_t read(uint16_t a) override { return Isa16BusRead(a, cycles); }
	void write(uint16_t a, uint8_t v) override { Isa16BusWrite(a, v, cycles); }
};
static Isa16AppleBus g_isa16Bus;
static Isa16 g_isa16(g_isa16Bus);
static Isa16::Act g_isa16Act = Isa16::Act::Pass;

static __forceinline bool Isa16Sync(ULONG& uExecutedCycles)
{
	g_isa16Act = Isa16::Act::Pass;
	if (!g_isa16Present)
		return false;
	unsigned cycles = 0;
#ifndef ISA16_SNOOP_WRITES
	// The real board snoops CPU writes to $00-$1F. Re-reading RAM while the CPU
	// is in control has the same result.
	if (regs.pc == g_isa16.entryAddress() && g_isa16.cpuInControl())
		for (WORD a = 0; a < 32; a++) g_isa16.snoopWrite(a, *(mem + a));
#endif
	g_isa16Bus.cycles = uExecutedCycles;
	g_isa16Act = g_isa16.sync(regs.pc, (BYTE)regs.sp, *(mem + regs.pc), g_bmIRQ != 0, cycles);
	uExecutedCycles += cycles;
	return g_isa16Act == Isa16::Act::Consumed;
}

static __forceinline bool Isa16FeedsJmp() { return g_isa16Act == Isa16::Act::FeedJmp; }

static __forceinline void Isa16FeedOpcode(BYTE& iOpcode)
{
	if (g_isa16Act == Isa16::Act::FeedRts) iOpcode = 0x60;
	else if (g_isa16Act == Isa16::Act::FeedBrk) iOpcode = 0x00;
}
