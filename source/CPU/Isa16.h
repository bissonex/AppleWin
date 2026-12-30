// ISA16: behavioural model of the SWEET-16 engine (ISA16_Control_FSM_Spec).
// Instruction-level. It models what the FSM does at 65C02 instruction
// boundaries and counts Apple bus cycles. It does NOT model RDY, SYNC, BE,
// PHI2 or the position of an interrupt inside an instruction.
#pragma once
#include <cstdint>
#include <cstring>

class Isa16
{
public:
	// How the CPU is released at the pending ENTRY fetch.
	enum class Act { Pass, Consumed, FeedJmp, FeedRts, FeedBrk };
	enum class State { Idle, Run, Yield, Suspended, Exit, BrkFeed };
	enum class Reason { Run, Rtn, Bk, Fault };
	enum Cause : uint8_t { CauseNone = 0, CauseUndefined = 1, CauseNested = 2 };

	struct Bus // Apple bus as seen by the engine
	{
		virtual uint8_t read(uint16_t a) = 0;
		virtual void write(uint16_t a, uint8_t v) = 0;
		virtual ~Bus() {}
	};

	explicit Isa16(Bus& b) : bus(b) { memset(z, 0, sizeof z); }

	static const uint8_t ID = 0x16;

	void reset() // RESB. Register copies survive, as Apple RAM does.
	{
		en = false; written = 0; cause = CauseNone; dirty = 0;
		nmiPend = irqMasked = false; state = State::Idle; prevOp = 0;
	}

	bool valid() const { return written == 0x0F; }
	bool busy() const { return state != State::Idle; }
	bool enabled() const { return en; }
	State getState() const { return state; }
	uint8_t getCause() const { return cause; }
	uint16_t entryAddress() const { return entry; }
	bool cpuInControl() const { return state == State::Idle || state == State::Suspended; }
	Reason getReason() const { return reason; }
	uint16_t reg(int n) const { return uint16_t(z[2*n] | z[2*n+1] << 8); }

	uint8_t ioRead(uint8_t off) const
	{
		switch (off & 15) {
		case 0: return ID;
		case 1: return uint8_t((busy() ? 0x80 : 0) | (valid() ? 0x40 : 0) | (en ? 1 : 0));
		case 2: return uint8_t(entry);  case 3: return uint8_t(entry >> 8);
		case 4: return uint8_t(fault);  case 5: return uint8_t(fault >> 8);
		case 6: return cause;
		}
		return 0;
	}

	void ioWrite(uint8_t off, uint8_t v)
	{
		off &= 15;
		if (busy()) {
			if (off == 1 && (v & 2) && state == State::Suspended) state = State::Idle;
			return;
		}
		switch (off) {
		case 1: en = v & 1; break;
		case 2: entry = uint16_t((entry & 0xFF00) | v);      written |= 1; break;
		case 3: entry = uint16_t((entry & 0x00FF) | v << 8); written |= 2; break;
		case 4: fault = uint16_t((fault & 0xFF00) | v);      written |= 4; break;
		case 5: fault = uint16_t((fault & 0x00FF) | v << 8); written |= 8; break;
		}
	}

	void snoopWrite(uint16_t a, uint8_t v) { if (a < 32) z[a] = v; } // CPU write in PASS mode
	void nmiEdge() { if (busy()) nmiPend = true; }

	// Call at every opcode-fetch boundary, BEFORE the CPU checks interrupts:
	// the SYNC cycle at ENTRY happens even if the CPU then discards the opcode.
	Act sync(uint16_t pc, uint8_t sp, uint8_t opAtPc, bool irqLow, unsigned& cycles)
	{
		cycles = 0;
		// Resolve what the CPU did with the last fed opcode.
		if (state == State::Yield && pc != entry) { nmiPend = false; state = State::Suspended; }
		else if (state == State::Exit && fed) {
			fed = false;
			if (pc == target) state = (reason == Reason::Bk) ? State::BrkFeed : State::Idle;
			else { nmiPend = false; state = State::Suspended; }
		}
		else if (state == State::BrkFeed && fed) {
			fed = false;
			uint8_t lo = bus.read(uint16_t(0x100 | uint8_t(sp + 2)));
			uint8_t hi = bus.read(uint16_t(0x100 | uint8_t(sp + 3)));
			if (uint16_t(lo | hi << 8) == uint16_t(target + 2)) state = State::Idle;
		}

		const uint8_t prev = prevOp;
		const bool call = pc == entry && prev == 0x20;
		switch (state) {
		case State::Idle:
			if (!(call && en && valid())) { prevOp = opAtPc; return Act::Pass; }
			captureCall(sp);
			setR15(uint16_t(bus.read(stkL) | bus.read(stkH) << 8));
			cause = CauseNone; reason = Reason::Run; irqMasked = nmiPend = false; dirty |= 1u << 15;
			state = State::Run;
			return run(irqLow, cycles);
		case State::Run:
			return run(irqLow, cycles);
		case State::Yield:
			if (++yields < 2) return Act::FeedJmp;
			irqMasked = true; nmiPend = false; state = State::Run;
			return run(irqLow, cycles);
		case State::Suspended:
		case State::BrkFeed:
			if (call) { // nested call
				captureCall(sp); cause = CauseNested; reason = Reason::Fault;
				return patch(cycles);
			}
			if (state == State::BrkFeed) {
				if (pc == target) { prevOp = 0; fed = true; return Act::FeedBrk; }
			}
			else if (pc == entry && prev == 0x40) {
				irqMasked = false;
				if (reason == Reason::Run) { state = State::Run; return run(irqLow, cycles); }
				state = State::Exit; fed = true; prevOp = 0x60;
				return Act::FeedRts;
			}
			prevOp = opAtPc;
			return Act::Pass;
		case State::Exit: break; // always resolved above
		}
		return Act::Pass;
	}

private:
	Bus& bus;
	uint8_t z[32];              // R0-R15 in zero-page layout
	uint16_t entry = 0, fault = 0, stkL = 0, stkH = 0, target = 0;
	uint32_t dirty = 0;
	uint8_t written = 0, cause = 0, prevOp = 0;
	unsigned yields = 0;
	bool en = false, nmiPend = false, irqMasked = false, fed = false;
	State state = State::Idle;
	Reason reason = Reason::Run;

	uint16_t r15() const { return reg(15); }
	void setR15(uint16_t v) { z[30] = uint8_t(v); z[31] = uint8_t(v >> 8); }
	void put(unsigned i, uint8_t v) { z[i] = v; dirty |= 1u << (i >> 1); }
	void inc(unsigned x) { put(x, uint8_t(z[x] + 1)); if (!z[x]) put(x+1, uint8_t(z[x+1] + 1)); }
	void dec(unsigned x) { if (!z[x]) put(x+1, uint8_t(z[x+1] - 1)); put(x, uint8_t(z[x] - 1)); }
	uint16_t ptr(unsigned x) const { return uint16_t(z[x] | z[x+1] << 8); }
	uint8_t rd(uint16_t a, unsigned& c) { ++c; return a < 32 ? z[a] : bus.read(a); }
	void wr(uint16_t a, uint8_t v, unsigned& c)
	{
		++c;
		if (a < 32) put(a, v); else bus.write(a, v);
	}
	void captureCall(uint8_t sp) { stkL = uint16_t(0x100 | uint8_t(sp+1)); stkH = uint16_t(0x100 | uint8_t(sp+2)); }

	void flush(unsigned& c)
	{
		for (int n = 0; n < 16; ++n) if (dirty >> n & 1) {
			bus.write(uint16_t(2*n), z[2*n]); bus.write(uint16_t(2*n+1), z[2*n+1]); c += 2;
		}
		dirty = 0;
	}

	Act patch(unsigned& c)
	{
		if (reason == Reason::Rtn) target = r15();
		else if (reason == Reason::Bk) target = uint16_t(r15() - 1);
		else target = fault;
		const uint16_t v = uint16_t(target - 1); // RTS adds 1
		bus.write(stkL, uint8_t(v)); bus.write(stkH, uint8_t(v >> 8)); c += 2;
		state = State::Exit; fed = true; prevOp = 0x60;
		return Act::FeedRts;
	}

	Act run(bool irqLow, unsigned& c)
	{
		if (nmiPend || (irqLow && !irqMasked)) { // BOUNDARY
			flush(c); yields = 0; state = State::Yield; prevOp = 0x4C;
			return Act::FeedJmp;
		}
		reason = Reason::Run;
		step(c);
		if (reason == Reason::Run) return Act::Consumed;
		flush(c);
		return patch(c);
	}

	// One SWEET-16 instruction. The order of byte operations follows the 1977
	// ROM, so overlapping operands (R0, R14, R15 as Rn) behave the same.
	void step(unsigned& c)
	{
		inc(30);
		const uint8_t op = rd(r15(), c);
		const unsigned x = (op & 15) * 2;
		if (op >> 4) {
			put(29, uint8_t(x)); // R14 high: prior result register * 2, carry clear
			switch (op >> 4) {
			case 1: { // SET
				put(x+1, rd(uint16_t(r15() + 2), c)); put(x, rd(uint16_t(r15() + 1), c));
				uint16_t v = uint16_t(r15() + 2); put(30, uint8_t(v)); put(31, uint8_t(v >> 8)); break; }
			case 2: put(0, z[x]); put(1, z[x+1]); break;
			case 3: put(x, z[0]); put(x+1, z[1]); break;
			case 4: ldat(x, c); break;
			case 5: stat(x, z[0], c); break;
			case 6: ldat(x, c); put(1, rd(ptr(x), c)); inc(x); break;
			case 7: stat(x, z[0], c); wr(ptr(x), z[1], c); inc(x); break;
			case 8: dec(x); put(0, rd(ptr(x), c)); put(1, 0); put(29, 0); break;
			case 9: dec(x); wr(ptr(x), z[0], c); put(29, 0); break;
			case 10: { // ADD
				unsigned t = z[0] + z[x]; put(0, uint8_t(t));
				t = z[1] + z[x+1] + (t >> 8); put(1, uint8_t(t)); put(29, uint8_t(t >> 8)); break; }
			case 11: sub(x, 0); break;
			case 12: { dec(x); uint8_t h = rd(ptr(x), c); dec(x); put(0, rd(ptr(x), c)); put(1, h); put(29, 0); break; }
			case 13: sub(x, 26); break;
			case 14: inc(x); break;
			case 15: dec(x); break;
			}
			return;
		}
		if (op >= 0x0D) { cause = CauseUndefined; reason = Reason::Fault; return; }
		inc(30); // non-register ops step past the opcode, as in the ROM
		const unsigned p = z[29] & 0x1E; // prior result register * 2
		const bool cy = z[29] & 1;
		bool t = false;
		switch (op) {
		case 0x0: reason = Reason::Rtn; return;
		case 0x1: t = true; break;
		case 0x2: t = !cy; break;
		case 0x3: t = cy; break;
		case 0x4: t = !(z[p+1] & 0x80); break;
		case 0x5: t = (z[p+1] & 0x80) != 0; break;
		case 0x6: t = !(z[p] | z[p+1]); break;
		case 0x7: t = (z[p] | z[p+1]) != 0; break;
		case 0x8: t = (z[p] & z[p+1]) == 0xFF; break;
		case 0x9: t = (z[p] & z[p+1]) != 0xFF; break;
		case 0xA: reason = Reason::Bk; return;
		case 0xB: { dec(24); put(31, rd(ptr(24), c)); dec(24); put(30, rd(ptr(24), c)); return; }
		case 0xC: stat(24, z[30], c); stat(24, z[31], c); t = true; break;
		}
		const uint8_t d = rd(r15(), c);
		if (t) { uint16_t v = uint16_t(r15() + int8_t(d)); put(30, uint8_t(v)); put(31, uint8_t(v >> 8)); }
	}
	void ldat(unsigned x, unsigned& c) { put(0, rd(ptr(x), c)); put(1, 0); put(29, 0); inc(x); }
	void stat(unsigned x, uint8_t v, unsigned& c) { wr(ptr(x), v, c); put(29, 0); inc(x); }
	void sub(unsigned x, unsigned y)
	{
		unsigned t = z[0] + uint8_t(~z[x]) + 1; put(y, uint8_t(t));
		t = z[1] + uint8_t(~z[x+1]) + (t >> 8); put(y+1, uint8_t(t));
		put(29, uint8_t(y + (t >> 8)));
	}
};
