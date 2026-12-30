// Boots the full emulated Apple II (II or II+) and runs one program with the
// ROM interpreter or the ISA16 engine. Usage: machine_test <type 0|1> <en 0|1> <irq 0|1, or 2 for the typed demo>
#include "StdAfx.h"
#include "frontends/common2/gnuframe.h"
#include "frontends/common2/commoncontext.h"
#include "frontends/common2/programoptions.h"
#include "frontends/common2/fileregistry.h"
#include "linux/paddle.h"
#include "linux/linuxsoundbuffer.h"
#include "CPU.h"
#include "Core.h"
#include "Memory.h"
#include "CardManager.h"
#include "Interface.h"
#include <cstdio>
struct Frame : common2::GNUFrame {
	using GNUFrame::GNUFrame;
	void VideoPresentScreen() override {}
	int FrameMessageBox(LPCSTR t, LPCSTR c, UINT) override { printf("MSG %s: %s\n", c, t); return IDOK; }
	std::shared_ptr<SoundBuffer> CreateSoundBuffer(uint32_t, uint32_t, int, const char*) override { return nullptr; }
};
static void poke(WORD a, std::initializer_list<int> v) { for (int b : v) WriteByteToMemory(a++, (BYTE)b); }
int main(int, char** av)
{
	const int type = atoi(av[1]), en = atoi(av[2]), irq = atoi(av[3]);
	common2::EmulatorOptions o; o.headless = true; o.noAudio = true; o.fixedSpeed = true; o.noVideoUpdate = true;
	o.configurationFile = "/tmp/isa16_test.conf"; remove("/tmp/isa16_test.conf");
	o.registryOptions = { std::string("Configuration.Apple2 Type=") + (type ? "1" : "0"), "Configuration\\Slot 4.Card type=" + std::to_string(irq == 1 ? CT_MockingboardC : CT_Empty),
		"Configuration\\Slot 5.Card type=" + std::to_string(CT_Empty), "Configuration\\Slot 6.Card type=" + std::to_string(CT_Empty), "Configuration\\Slot 7.Card type=" + std::to_string(CT_Empty) };
	const LoggerContext log(false);
	const RegistryContext reg(CreateFileRegistry(o));
	auto frame = std::make_shared<Frame>(o);
	const common2::CommonInitialisation init(frame, std::make_shared<Paddle>(), o);
	g_nAppMode = MODE_RUNNING;
	for (int i = 0; i < 60; i++) CpuExecute(17030, true); // one second: normal boot
	char line[41] = {}; for (int row = 0, n = 0; row < 24 && n < 1; row++) { WORD a = 0x400 + (row & 7) * 128 + (row >> 3) * 40; bool s = false;
		for (int i = 0; i < 40; i++) { char c = ReadByteFromMemory(a + i) & 0x7F; line[i] = (c < 32 || c == 127) ? ' ' : c; s |= line[i] != ' '; } n += s; }
	printf("model %d cpu %s screen \"%s\" ", (int)GetApple2Type(), GetMainCpu() == CPU_65C02 ? "65C02" : "6502", line);

	if (irq == 2) { static const BYTE d[] = {169,137,141,210,192,169,246,141,211,192,169,105,141,212,192,169,255,141,213,192,169,1,141,209,192,32,137,246,16,170,0,17,40,6,18,40,0,81,242,7,252,0,96}; for (size_t i = 0; i < sizeof d; i++) WriteByteToMemory(0x300 + i, d[i]); regs.pc = 0x300; regs.sp = 0x1FD; poke(0x1FE, {0x7F, 0x03}); poke(0x380, {0x4C, 0x80, 0x03}); for (int i = 0; i < 2000 && regs.pc != 0x380; i++) CpuExecute(0, false); int n = 0; for (int i = 0; i < 40; i++) n += ReadByteFromMemory(0x628 + i) == 0xAA; printf("| demo returned %d, asterisks %d, next byte $%02X\n", regs.pc == 0x380, n, ReadByteFromMemory(0x650)); return n != 40; }
	poke(0x2000, {}); for (int i = 0; i < 0x1000; i++) { WriteByteToMemory(0x2000 + i, (i * 7) ^ (i >> 8)); WriteByteToMemory(0x4000 + i, 0); }
	poke(0x8100, {0xEE,0,0x82, 0xAD,4,0xC4, 0xA5,0x45, 0x40}); poke(0x3FE, {0x00,0x81}); poke(0x8200, {0,0}); // IRQ handler: count, clear T1, restore A
	WORD p = 0x8000; auto e = [&](std::initializer_list<int> v) { poke(p, v); p += (WORD)v.size(); };
	if (en) { int v[4] = {0x89,0xF6,0x00,0x83}; for (int i = 0; i < 4; i++) e({0xA9,v[i],0x8D,0xD2+i,0xC0}); e({0xA9,1,0x8D,0xD1,0xC0}); }
	if (irq) e({0xA9,0x40,0x8D,0x0B,0xC4, 0xA9,0xC0,0x8D,0x0E,0xC4, 0xA9,99,0x8D,4,0xC4, 0xA9,0,0x8D,5,0xC4, 0x58}); else e({0x78});
	e({0x20,0x89,0xF6, 0x11,0,0x20, 0x12,0,0x40, 0x13,0,0x10, 0x41,0x52,0xF3,7,0xFB, 0});
	e({0x78}); const WORD done = p; e({0x4C, done & 255, done >> 8});
	poke(0x8300, {0x4C,0,0x83});
	regs.pc = 0x8000; regs.sp = 0x1FF; const unsigned __int64 c0 = g_nCumulativeCycles; bool ok = false;
	unsigned long long cyc = 0; for (int i = 0; i < 4000000 && !(ok = regs.pc == done); i++) cyc += CpuExecute(0, false);
	int bad = 0; for (int i = 0; i < 0x1000; i++) bad += ReadByteFromMemory(0x4000 + i) != ReadByteFromMemory(0x2000 + i);
	printf("| engine %s irq %s | %s, 4096-byte move: %d wrong bytes, %llu cycles, interrupts %d, ID $%02X\n", en ? "on" : "off", irq ? "on" : "off", ok ? "finished" : "DID NOT FINISH", bad, cyc, ReadByteFromMemory(0x8200), IORead[0xD](0, 0xC0D0, 0, 0, 0));
	return !(ok && !bad);
}
