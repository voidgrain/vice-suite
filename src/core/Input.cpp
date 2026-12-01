#include "Input.h"
#include "core/GotHook.h"
#include "core/Runtime.h"
#include "game/Offsets.h"
#include "game/Engine.h"
#include "core/Log.h"
#include <kernel.h>
#include <pad.h>
#include <atomic>

extern "C" int pad_bootstrap(int32_t handle, void* data);

namespace {
	typedef int (*PadReadState_t)(int32_t, ScePadData*);
	PadReadState_t volatile s_readState = nullptr;

	std::atomic<uint32_t> s_live{0};
	std::atomic<uint32_t> s_block{0};
	std::atomic<uint32_t> s_blockPrompt{0};
	std::atomic<uint32_t> s_blockUntilRelease{0};
	std::atomic<uint8_t>  s_lx{128}, s_ly{128}, s_rx{128}, s_l2{0}, s_r2{0};
	std::atomic<bool>     s_blockNoClip{false};
	volatile uint32_t     s_inGameTick = 0;

	struct PadCaller { uint64_t retAddr; int32_t handle; uint8_t conn; };
	PadCaller s_seenCallers[4] = {};
	volatile uint32_t s_seenCount = 0;

	uint32_t s_held = 0, s_pressed = 0;
	uint64_t s_downAt[32] = {}, s_lastRepeat[32] = {};

	uint64_t NowMs() { return sceKernelGetProcessTime() / 1000; }

	// runs on the game's thread every time it reads the pad
	int PadReadStateHook(int32_t handle, ScePadData* data)
	{
		int ret = s_readState(handle, data);
		if (ret == 0 && data && data->connected) {
			s_live.store(data->buttons);
			s_lx.store(data->lx);
			s_ly.store(data->ly);
			s_rx.store(data->rx);
			s_l2.store(data->l2);
			s_r2.store(data->r2);
			uint32_t untilRel = s_blockUntilRelease.load();
			if (untilRel) {
				uint32_t stillHeld = untilRel & data->buttons;
				if (stillHeld != untilRel) s_blockUntilRelease.store(stillHeld);
				data->buttons &= ~untilRel;
			}
			data->buttons &= ~(s_block.load() | s_blockPrompt.load());
			if (s_blockNoClip.load()) {
				data->lx = 128;
				data->ly = 128;
				data->l2 = 0;
				data->r2 = 0;
				data->buttons &= ~(SCE_PAD_BUTTON_L2 | SCE_PAD_BUTTON_R2 | SCE_PAD_BUTTON_L3);
			}
		}
		if (__atomic_exchange_n(&s_inGameTick, 1u, __ATOMIC_ACQ_REL) == 0u) {
			uint32_t sc = s_seenCount;
			if (sc < 4u) {
				uint64_t ra = (uint64_t)__builtin_return_address(0);
				uint8_t cn = (ret == 0 && data && data->connected) ? 1u : 0u;
				bool found = false;
				for (uint32_t i = 0; i < sc; i++) {
					if (s_seenCallers[i].retAddr == ra && s_seenCallers[i].handle == handle && s_seenCallers[i].conn == cn) {
						found = true;
						break;
					}
				}
				if (!found) {
					s_seenCallers[sc] = { ra, handle, cn };
					s_seenCount = sc + 1u;
					Log("pad hook caller[%u]: ra=0x%llx handle=%d conn=%u",
						(unsigned)sc, (unsigned long long)ra, (int)handle, (unsigned)cn);
				}
			}
			Engine::GameTick();
			__atomic_store_n(&s_inGameTick, 0u, __ATOMIC_RELEASE);
		}
		return ret;
	}
}

namespace Input {

bool Install(uint64_t base, uint64_t end)
{
	if (!HookImport("scePadReadState", Offsets::GOT_scePadReadState, (void*)PadReadStateHook, base, end,
		(void* volatile*)&s_readState)) {
		return false;
	}
	// If padGotSlot stayed read-only during bootstrap, unwrap pad_bootstrap directly to origPadReadState.
	if ((uint64_t)s_readState == (uint64_t)&pad_bootstrap && g_hostApi.origPadReadState) {
		s_readState = (PadReadState_t)g_hostApi.origPadReadState;
	}
	return true;
}

void Poll()
{
	uint32_t prev = s_held;
	s_held = s_live.load();
	s_pressed = s_held & ~prev;
	uint64_t now = NowMs();
	for (int i = 0; i < 32; i++)
		if (s_pressed & (1u << i)) s_downAt[i] = s_lastRepeat[i] = now;
}

uint32_t Held() { return s_held; }
uint32_t Pressed() { return s_pressed; }

bool Repeat(uint32_t button)
{
	if (s_pressed & button) return true;
	if (!(s_held & button)) return false;
	int bit = __builtin_ctz(button);
	uint64_t now = NowMs();
	uint64_t heldMs = now - s_downAt[bit];
	uint64_t interval = (heldMs > 900) ? 35u : 75u;
	if (heldMs > 320 && now - s_lastRepeat[bit] >= interval) {
		s_lastRepeat[bit] = now;
		return true;
	}
	return false;
}

uint8_t LeftStickX()  { return s_lx.load(); }
uint8_t LeftStickY()  { return s_ly.load(); }
uint8_t RightStickX() { return s_rx.load(); }
uint8_t L2()          { return s_l2.load(); }
uint8_t R2()          { return s_r2.load(); }

void Block(uint32_t mask) { s_block.store(mask); }
void BlockPrompt(uint32_t mask) { s_blockPrompt.store(mask); }
void BlockUntilReleased(uint32_t mask) { s_blockUntilRelease.store(s_blockUntilRelease.load() | mask); }
void BlockNoClip(bool on) { s_blockNoClip.store(on); }

}
