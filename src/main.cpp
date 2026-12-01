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
#include "game/Offsets.h"
#include "menu/Menu.h"
#include "menu/QuickGps.h"
#include "menu/Features.h"
#include "version_gen.h"

namespace {
	struct Range { uint64_t start, end; };

	Range FindEboot()
	{
		Range r = { 0, 0 };
		uint64_t hint = g_hostApi.ebootBase;
		if (hint) {
			void* addr = (void*)hint;
			SceKernelVirtualQueryInfo info;
			memset(&info, 0, sizeof(info));
			while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0) {
				uint64_t start = (uint64_t)info.start;
				uint64_t end   = (uint64_t)info.end;
				if (start >= hint + 0x20000000ull) break;
				bool eboot  = strstr(info.name, "eboot") || strstr(info.name, "executable");
				bool mapped = info.isCommitted || info.isDirectMemory || info.isMapped;
				bool contigBss = (r.start && info.name[0] == 0 && start == r.end &&
					(info.protection & SCE_KERNEL_PROT_CPU_RW) == SCE_KERNEL_PROT_CPU_RW &&
					end <= r.start + 0x10000000ull);
				if (mapped && (eboot || contigBss || (start == hint && (info.protection & SCE_KERNEL_PROT_CPU_EXEC)))) {
					if (!r.start) r.start = start;
					if (end > r.end) r.end = end;
				}
				if (end <= start) break;
				addr = info.end;
				memset(&info, 0, sizeof(info));
			}
			if (r.start && r.end > r.start) return r;
			r.start = hint;
			r.end = hint + Offsets::ImageSize;
			return r;
		}
		void* addr = nullptr;
		SceKernelVirtualQueryInfo info;
		memset(&info, 0, sizeof(info));
		while (sceKernelVirtualQuery(addr, SCE_KERNEL_VQ_FIND_NEXT, &info, sizeof(info)) >= 0) {
			uint64_t start = (uint64_t)info.start;
			uint64_t end   = (uint64_t)info.end;
			if (r.start && start >= r.end + 0x20000000ull) break;
			bool eboot  = strstr(info.name, "eboot") || strstr(info.name, "executable");
			bool mapped = info.isCommitted || info.isDirectMemory || info.isMapped;
			if (eboot && mapped) {
				if (!r.start && (info.protection & SCE_KERNEL_PROT_CPU_EXEC)) r.start = start;
				if (r.start && end > r.end) r.end = end;
			}
			if (end <= start) break;
			addr = info.end;
			memset(&info, 0, sizeof(info));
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
		Runtime::SetEbootRange(eboot.start, eboot.end);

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
	if (g_hostApi.padGotSlot && g_hostApi.origPadReadState) {
		SceKernelVirtualQueryInfo info;
		memset(&info, 0, sizeof(info));
		if (sceKernelVirtualQuery((void*)g_hostApi.padGotSlot, 0, &info, sizeof(info)) >= 0 &&
			(info.protection & SCE_KERNEL_PROT_CPU_WRITE)) {
			*(volatile uint64_t*)g_hostApi.padGotSlot = g_hostApi.origPadReadState;
		}
	}
	return module_start(0, nullptr);
}

int pad_bootstrap(int32_t handle, void* data)
{
	typedef int (*PadFn)(int32_t, void*);
	PadFn orig = (PadFn)g_hostApi.origPadReadState;
	static uint32_t s_state = 0; // 0=idle, 1=init, 2=done, 3=failed
	static uint32_t s_retries = 0;
	static uint32_t s_skipCalls = 0;
	if (__atomic_load_n(&s_state, __ATOMIC_ACQUIRE) == 0u) {
		if (__atomic_load_n(&s_skipCalls, __ATOMIC_RELAXED) > 0u) {
			__atomic_sub_fetch(&s_skipCalls, 1u, __ATOMIC_RELAXED);
		} else if (__atomic_exchange_n(&s_state, 1u, __ATOMIC_SEQ_CST) == 0u) {
			if (menu_entry() == 0) {
				__atomic_store_n(&s_state, 2u, __ATOMIC_RELEASE);
			} else if (++s_retries >= 30u) {
				__atomic_store_n(&s_state, 3u, __ATOMIC_RELEASE);
			} else {
				__atomic_store_n(&s_skipCalls, 60u, __ATOMIC_RELAXED);
				__atomic_store_n(&s_state, 0u, __ATOMIC_RELEASE);
			}
		}
	}
	return orig ? orig(handle, data) : 0;
}

}
