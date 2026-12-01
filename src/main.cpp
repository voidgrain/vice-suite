#include <kernel.h>
#include <string.h>
#include "core/Log.h"
#include "core/Runtime.h"
#include "core/Notify.h"
#include "core/Input.h"
#include "core/VideoOut.h"
#include "core/Sound.h"
#include "overlay/Overlay.h"
#include "game/Engine.h"
#include "menu/Menu.h"
#include "menu/QuickGps.h"
#include "menu/Features.h"
#include "version_gen.h"

namespace {
	struct Range { uint64_t start, end; };

	Range FindEboot()
	{
		Range r = { 0, 0 };
		void* addr = nullptr;
		SceKernelVirtualQueryInfo info;
		while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0) {
			uint64_t start = (uint64_t)info.start;
			uint64_t end   = (uint64_t)info.end;
			// eboot.bin always maps well below 4 GB; stop before walking GTA's 50,000+ high VMAs
			if (start >= 0x100000000ull) break;
			if (r.start && start >= r.end + 0x20000000ull) break;
			bool eboot = strstr(info.name, "eboot") || strstr(info.name, "executable");
			if (eboot && info.isCommitted) {
				if (!r.start) r.start = start;
				r.end = end;
			}
			if (end <= start) break;
			addr = info.end;
		}
		return r;
	}

	void* MainThread(void*)
	{
		LogInit();
		Log("Vice Suite " VICE_SUITE_VERSION " by voidgrain, built " __DATE__ " " __TIME__);
		Runtime::LogSummary();

		Range eboot = { 0, 0 };
		for (int i = 0; i < 60 && !eboot.start; i++) {
			eboot = FindEboot();
			if (!eboot.start) sceKernelSleep(1);
		}
		if (!eboot.start) {
			Notify("Vice Suite: game not found");
			return nullptr;
		}
		Log("eboot %llx-%llx", (unsigned long long)eboot.start, (unsigned long long)eboot.end);

		VideoOut::Install(eboot.start, eboot.end);
		Engine::Init(eboot.start, eboot.end);
		Sound::Start(eboot.start, eboot.end);
		if (!Input::Install(eboot.start, eboot.end)) {
			Notify("Vice Suite: unsupported game version");
			return nullptr;
		}

		Features::Init();
		Overlay::Start();
		Runtime::SetWaitPump(Overlay::Poll);

		// Delay the welcome banner until the player is actually in-game (past intro & loading screens)
		bool welcomeShown = false;
		uint64_t inGameSinceMs = 0;
		uint64_t lastTick = 0;
		for (;;) {
			bool nearVb = Overlay::NearVblank();
			if (!nearVb) {
				uint64_t now = sceKernelGetProcessTime() / 1000;
				if (now - lastTick >= 16) {
					lastTick = now;
					Menu::Tick();
					QuickGps::Tick();
					if (!welcomeShown) {
						if (Engine::InGame()) {
							if (!inGameSinceMs) inGameSinceMs = now;
							if (now - inGameSinceMs >= 1500) {
								welcomeShown = true;
								Overlay::ShowWelcomeToast("Vice Suite", "by voidgrain", 6000);
								Sound::Play(Sound::ACTIVATE);
								Log("Vice Suite welcome banner shown in-game");
							}
						} else {
							inGameSinceMs = 0;
						}
					}
					Features::PollEvents();
				}
			}
			Overlay::Poll();
			sceKernelUsleep(nearVb ? 150u : 500u);
		}
		return nullptr;
	}
}

extern "C" {

int module_start(size_t, const void*)
{
	static bool started = false;
	if (started) return 0;
	started = true;

	// keep the stack small, the game has little memory to spare
	ScePthreadAttr attr;
	scePthreadAttrInit(&attr);
	scePthreadAttrSetstacksize(&attr, 128 * 1024);
	ScePthread thread;
	scePthreadCreate(&thread, &attr, MainThread, nullptr, "ViceSuite");
	scePthreadAttrDestroy(&attr);
	scePthreadDetach(thread);
	return 0;
}

int module_stop(size_t, const void*)
{
	return 0;
}

int menu_entry(void)
{
	if (!Runtime::Init()) return -1;
	return module_start(0, nullptr);
}

int pad_bootstrap(int32_t handle, void* data)
{
	typedef int (*PadFn)(int32_t, void*);
	PadFn orig = (PadFn)g_hostApi.origPadReadState;
	static uint32_t s_once = 0;
	if (__atomic_exchange_n(&s_once, 1, __ATOMIC_SEQ_CST) == 0) {
		if (g_hostApi.padGotSlot && g_hostApi.origPadReadState) {
			*(volatile uint64_t*)g_hostApi.padGotSlot = g_hostApi.origPadReadState;
		}
		menu_entry();
	}
	return orig ? orig(handle, data) : 0;
}

}
