#include "game/EngineInternal.h"
#include "core/Log.h"
#include <string.h>

using namespace Offsets;
using namespace Engine::Detail;

namespace Engine {

namespace {
	// Safe .text / data code patcher.
	// Never called in GameTick() - runs only on explicit toggle or startup restore.
	// On PS5, .text is XOM/W^X, so when ViceSuiteAutoLoader's mailbox is live,
	// all read-verify-write operations execute via kernel ps5debug without touching .text directly.
	bool WriteEbootBytes(uint64_t rva, const uint8_t* data, size_t len)
	{
		if (!g_base || !g_versionOk || !data || !len) return false;
		uint64_t addr = g_base + rva;
		if (WritablePtr(addr, len)) {
			memcpy((void*)addr, data, len);
			Log("patch 0x%llx (%zuB): direct data write ok", (unsigned long long)rva, len);
			return true;
		}
		if (g_patchMailbox.daemonAlive) {
			int r = Runtime::PatchMailboxOp(1, addr, data, nullptr, len);
			Log("patch 0x%llx (%zuB): mailbox raw r=%d", (unsigned long long)rva, len, r);
			return r == 1;
		}
		uint64_t page = addr & ~0x3FFFull;
		uint64_t end  = (addr + len + 0x3FFFull) & ~0x3FFFull;
		int mret = sceKernelMprotect((void*)page, (size_t)(end - page),
			SCE_KERNEL_PROT_CPU_READ | SCE_KERNEL_PROT_CPU_WRITE | SCE_KERNEL_PROT_CPU_EXEC);
		if (mret == 0) {
			memcpy((void*)addr, data, len);
			sceKernelMprotect((void*)page, (size_t)(end - page),
				SCE_KERNEL_PROT_CPU_READ | SCE_KERNEL_PROT_CPU_EXEC);
			Log("patch 0x%llx (%zuB): mprotect ok", (unsigned long long)rva, len);
			return true;
		}
		bool rok = Runtime::PatchRemoteMem(addr, data, len);
		Log("patch 0x%llx (%zuB): mprotect=%d remote=%s (daemon=%u)",
			(unsigned long long)rva, len, mret, rok ? "ok" : "FAIL", (unsigned)g_patchMailbox.daemonAlive);
		return rok;
	}

	bool PatchSite(uint64_t rva, const uint8_t* orig, const uint8_t* onBytes, size_t len, bool enable)
	{
		if (!g_base || !g_versionOk) return false;
		const uint8_t* want = enable ? onBytes : orig;
		const uint8_t* alt  = enable ? orig : onBytes;

		if (g_patchMailbox.daemonAlive) {
			int r = Runtime::PatchMailboxOp(2, g_base + rva, want, alt, len);
			Log("patch site 0x%llx (%zuB, en=%d): mailbox r=%d",
				(unsigned long long)rva, len, enable ? 1 : 0, r);
			return r == 1;
		}

		if (!Readable(g_base + rva, len)) {
			Log("patch site 0x%llx: unreadable without AutoLoader daemon", (unsigned long long)rva);
			return false;
		}
		const uint8_t* cur = (const uint8_t*)(g_base + rva);
		if (memcmp(cur, want, len) == 0) return true;
		if (memcmp(cur, alt, len) != 0) {
			Log("patch conflict at rva 0x%llx (enable=%d)", (unsigned long long)rva, enable ? 1 : 0);
			return false;
		}
		return WriteEbootBytes(rva, want, len);
	}

	bool IsAllZero(const uint8_t* p, size_t len)
	{
		for (size_t i = 0; i < len; i++) {
			if (p[i] != 0) return false;
		}
		return true;
	}

	PatchEntry MakeSiteEntry(uint64_t rva, const uint8_t* orig, const uint8_t* onBytes, size_t len, bool enable)
	{
		PatchEntry e;
		memset(&e, 0, sizeof(e));
		e.op = 2u;
		e.len = (uint32_t)len;
		e.addr = g_base + rva;
		const uint8_t* want = enable ? onBytes : orig;
		const uint8_t* alt  = enable ? orig : onBytes;
		memcpy(e.want, want, len);
		memcpy(e.alt, alt, len);
		return e;
	}

	PatchEntry MakeCaveEntry(uint64_t caveRva, const uint8_t* caveBytes, size_t caveLen)
	{
		PatchEntry e;
		memset(&e, 0, sizeof(e));
		e.op = 3u;
		e.len = (uint32_t)caveLen;
		e.addr = g_base + caveRva;
		memcpy(e.want, caveBytes, caveLen);
		return e;
	}

	// Cave-hook safety: write cave FIRST on enable; restore ONLY call-site on disable
	// (never zero the cave while a game thread could still be exiting it).
	bool PatchCaveHook(uint64_t caveRva, const uint8_t* caveBytes, size_t caveLen,
		uint64_t hookRva, const uint8_t* origBytes, const uint8_t* hookBytes, size_t hookLen, bool enable)
	{
		if (!g_base || !g_versionOk) return false;

		if (g_patchMailbox.daemonAlive) {
			if (enable) {
				PatchEntry batch[2] = {
					MakeCaveEntry(caveRva, caveBytes, caveLen),
					MakeSiteEntry(hookRva, origBytes, hookBytes, hookLen, true)
				};
				int r = Runtime::PatchMailboxBatch(batch, 2u);
				Log("patch cave+hook 0x%llx (%zuB+%zuB, en=1): mailbox r=%d",
					(unsigned long long)hookRva, caveLen, hookLen, r);
				return r == 1;
			} else {
				int hr = Runtime::PatchMailboxOp(2, g_base + hookRva, origBytes, hookBytes, hookLen);
				Log("patch hook 0x%llx (%zuB, en=0): mailbox r=%d", (unsigned long long)hookRva, hookLen, hr);
				return hr == 1;
			}
		}

		if (!Readable(g_base + caveRva, caveLen) || !Readable(g_base + hookRva, hookLen)) {
			Log("patch cave/hook 0x%llx: unreadable without AutoLoader daemon", (unsigned long long)hookRva);
			return false;
		}
		const uint8_t* caveCur = (const uint8_t*)(g_base + caveRva);
		const uint8_t* hookCur = (const uint8_t*)(g_base + hookRva);

		if (enable) {
			if (memcmp(hookCur, hookBytes, hookLen) == 0 && memcmp(caveCur, caveBytes, caveLen) == 0)
				return true;
			if (memcmp(hookCur, origBytes, hookLen) != 0 && memcmp(hookCur, hookBytes, hookLen) != 0) {
				Log("cave hook conflict at rva 0x%llx", (unsigned long long)hookRva);
				return false;
			}
			if (memcmp(caveCur, caveBytes, caveLen) != 0) {
				if (!IsAllZero(caveCur, caveLen)) {
					Log("cave occupied at rva 0x%llx", (unsigned long long)caveRva);
					return false;
				}
				if (!WriteEbootBytes(caveRva, caveBytes, caveLen)) return false;
			}
			return WriteEbootBytes(hookRva, hookBytes, hookLen);
		} else {
			if (memcmp(hookCur, origBytes, hookLen) == 0) return true;
			if (memcmp(hookCur, hookBytes, hookLen) != 0) return false;
			return WriteEbootBytes(hookRva, origBytes, hookLen);
		}
	}
}

bool SetInfAmmo(bool on)
{
	if (!Ready()) return false;
	static const uint8_t kOrig1[3] = { 0x44, 0x29, 0xF0 };
	static const uint8_t kOrig2[3] = { 0x44, 0x29, 0xF6 };
	static const uint8_t kNop3[3]  = { 0x90, 0x90, 0x90 };
	if (g_patchMailbox.daemonAlive) {
		PatchEntry batch[2] = {
			MakeSiteEntry(PatchInfAmmoClip, kOrig1, kNop3, 3, on),
			MakeSiteEntry(PatchInfAmmoReserve, kOrig2, kNop3, 3, on)
		};
		int r = Runtime::PatchMailboxBatch(batch, 2u);
		Log("patch infammo (2 sites, en=%d): mailbox r=%d", on ? 1 : 0, r);
		return r == 1;
	}
	bool ok1 = PatchSite(PatchInfAmmoClip, kOrig1, kNop3, 3, on);
	bool ok2 = PatchSite(PatchInfAmmoReserve, kOrig2, kNop3, 3, on);
	return ok1 && ok2;
}

bool SetNoMoneyDecrease(bool on)
{
	if (!Ready()) return false;
	static const uint8_t kCave1[54] = {
		0x48, 0x8D, 0x64, 0x24, 0x80, 0x9C, 0x52, 0x49, 0x8B, 0x55, 0x38, 0x48,
		0x85, 0xD2, 0x74, 0x0F, 0x81, 0x7A, 0x08, 0x83, 0x70, 0x40, 0x7C, 0x75,
		0x06, 0x49, 0x3B, 0x45, 0x18, 0x7E, 0x04, 0x49, 0x89, 0x45, 0x18, 0x5A,
		0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x80, 0x00, 0x00, 0x00, 0x41, 0x8A, 0x4D,
		0x44, 0xE9, 0x99, 0x56, 0x73, 0xF9
	};
	static const uint8_t kOrig1[8] = { 0x49, 0x89, 0x45, 0x18, 0x41, 0x8A, 0x4D, 0x44 };
	static const uint8_t kHook1[8] = { 0xE9, 0x34, 0xA9, 0x8C, 0x06, 0x90, 0x90, 0x90 };

	static const uint8_t kCave2[45] = {
		0xC7, 0x04, 0x24, 0x00, 0x00, 0x00, 0x00, 0x9C, 0x41, 0x81, 0xF8, 0x9D,
		0xC3, 0xA6, 0x05, 0x75, 0x16, 0x50, 0x48, 0x8B, 0x45, 0x00, 0x48, 0x81,
		0x78, 0x08, 0x90, 0xA0, 0x2D, 0x02, 0x58, 0x75, 0x06, 0x9D, 0xE9, 0x3C,
		0x64, 0x73, 0xF9, 0x9D, 0xE9, 0x31, 0x64, 0x73, 0xF9
	};
	static const uint8_t kOrig2[7] = { 0xC7, 0x04, 0x24, 0x00, 0x00, 0x00, 0x00 };
	static const uint8_t kHook2[7] = { 0xE9, 0xA4, 0x9B, 0x8C, 0x06, 0x90, 0x90 };

	static const uint8_t kCaveConfisc[34] = {
		0x9C, 0x41, 0x81, 0xF8, 0x76, 0x8B, 0x98, 0x73, 0x75, 0x12, 0x50, 0x48,
		0x8B, 0x45, 0x00, 0x48, 0x81, 0x78, 0x08, 0x90, 0xA0, 0x2D, 0x02, 0x58,
		0x75, 0x02, 0x9D, 0xC3, 0x9D, 0xE9, 0x1E, 0x59, 0x73, 0xF9
	};
	static const uint8_t kOrigConfisc[5] = { 0xE8, 0x9D, 0xF4, 0xFF, 0xFF };
	static const uint8_t kHookConfisc[5] = { 0xE8, 0x5D, 0x9B, 0x8C, 0x06 };

	if (g_patchMailbox.daemonAlive) {
		PatchEntry batch[4];
		uint32_t cnt = 0;
		if (on) {
			batch[cnt++] = MakeCaveEntry(CaveNoMoney1, kCave1, sizeof(kCave1));
			batch[cnt++] = MakeSiteEntry(PatchNoMoneyHook1, kOrig1, kHook1, sizeof(kOrig1), true);
			if (g_base == 0x400000ull) {
				batch[cnt++] = MakeCaveEntry(CaveNoMoney2, kCave2, sizeof(kCave2));
				batch[cnt++] = MakeSiteEntry(PatchNoMoneyHook2, kOrig2, kHook2, sizeof(kOrig2), true);
			}
		} else {
			batch[cnt++] = MakeSiteEntry(PatchNoMoneyHook1, kOrig1, kHook1, sizeof(kOrig1), false);
			if (g_base == 0x400000ull) {
				batch[cnt++] = MakeSiteEntry(PatchNoMoneyHook2, kOrig2, kHook2, sizeof(kOrig2), false);
			}
		}
		int r = Runtime::PatchMailboxBatch(batch, cnt);
		Log("patch nomoney (%u ops, en=%d): mailbox r=%d", (unsigned)cnt, on ? 1 : 0, r);
		if (r != 1) return false;
		if (g_base == 0x400000ull) {
			PatchCaveHook(CaveNoConfisc, kCaveConfisc, sizeof(kCaveConfisc),
				PatchNoConfiscHook, kOrigConfisc, kHookConfisc, sizeof(kOrigConfisc), on);
		}
		return true;
	}

	bool ok1 = PatchCaveHook(CaveNoMoney1, kCave1, sizeof(kCave1), PatchNoMoneyHook1, kOrig1, kHook1, sizeof(kOrig1), on);
	bool ok2 = true;
	if (g_base == 0x400000ull) {
		ok2 = PatchCaveHook(CaveNoMoney2, kCave2, sizeof(kCave2), PatchNoMoneyHook2, kOrig2, kHook2, sizeof(kOrig2), on);
		PatchCaveHook(CaveNoConfisc, kCaveConfisc, sizeof(kCaveConfisc),
			PatchNoConfiscHook, kOrigConfisc, kHookConfisc, sizeof(kOrigConfisc), on);
	}
	return ok1 && ok2;
}

bool SetInfStamina(bool on)
{
	if (!Ready()) return false;
	static const uint8_t kCave[98] = {
		0x9C, 0x50, 0x52, 0x66, 0x0F, 0x7E, 0xC0, 0x3D, 0x00, 0x00, 0x00, 0x80,
		0x76, 0x46, 0x3D, 0x00, 0x00, 0x80, 0xFF, 0x73, 0x3F, 0x48, 0x8B, 0x47,
		0x08, 0x48, 0x83, 0xE0, 0xF0, 0x74, 0x35, 0x48, 0x3B, 0x05, 0x8A, 0x26,
		0xD7, 0x04, 0x75, 0x2C, 0x48, 0x8B, 0x50, 0x20, 0x48, 0x85, 0xD2, 0x74,
		0x23, 0x8B, 0x92, 0x1C, 0x02, 0x00, 0x00, 0x81, 0xFA, 0xEF, 0x49, 0x24,
		0xAE, 0x74, 0x08, 0x81, 0xFA, 0x87, 0xB6, 0x72, 0xE4, 0x75, 0x0D, 0x48,
		0x3B, 0x05, 0x62, 0x26, 0xD7, 0x04, 0x75, 0x04, 0x5A, 0x58, 0x9D, 0xC3,
		0x5A, 0x58, 0x9D, 0x55, 0x48, 0x89, 0xE5, 0x41, 0x57, 0xE9, 0xD4, 0x42,
		0xEF, 0xF9
	};
	static const uint8_t kOrig[6] = { 0x55, 0x48, 0x89, 0xE5, 0x41, 0x57 };
	static const uint8_t kHook[6] = { 0xE9, 0xCB, 0xBC, 0x10, 0x06, 0x90 };
	return PatchCaveHook(CaveStamina, kCave, sizeof(kCave), PatchStaminaHook, kOrig, kHook, sizeof(kOrig), on);
}

bool SetNoVignette(bool on)
{
	if (!Ready()) return false;
	static const uint8_t kOrig1[6] = { 0x0F, 0x85, 0xA3, 0x00, 0x00, 0x00 };
	static const uint8_t kOn1[6]   = { 0xE9, 0xA4, 0x00, 0x00, 0x00, 0x90 };
	static const uint8_t kOrig2[6] = { 0x0F, 0x85, 0x30, 0x01, 0x00, 0x00 };
	static const uint8_t kOn2[6]   = { 0xE9, 0x31, 0x01, 0x00, 0x00, 0x90 };
	if (g_patchMailbox.daemonAlive) {
		PatchEntry batch[2] = {
			MakeSiteEntry(PatchVignette1, kOrig1, kOn1, 6, on),
			MakeSiteEntry(PatchVignette2, kOrig2, kOn2, 6, on)
		};
		int r = Runtime::PatchMailboxBatch(batch, 2u);
		Log("patch novig (2 sites, en=%d): mailbox r=%d", on ? 1 : 0, r);
		return r == 1;
	}
	bool ok1 = PatchSite(PatchVignette1, kOrig1, kOn1, 6, on);
	bool ok2 = PatchSite(PatchVignette2, kOrig2, kOn2, 6, on);
	return ok1 && ok2;
}

bool SetNoDof(bool on)
{
	if (!Ready()) return false;
	static const uint8_t kOrig[1] = { 0x02 };
	static const uint8_t kOn[1]   = { 0x00 };
	return PatchSite(PatchDof, kOrig, kOn, 1, on);
}

bool SetNoLensFlare(bool on)
{
	if (!Ready()) return false;
	static const uint8_t kOrig1[4] = { 0x2C, 0x5E, 0x92, 0x4B };
	static const uint8_t kOn1[4]   = { 0x94, 0xAD, 0xE9, 0x17 };
	static const uint8_t kOrig3[23] = {
		0xC4, 0xC1, 0x7A, 0x10, 0x86, 0xF4, 0x01, 0x00, 0x00, 0xC5, 0xF0, 0x57,
		0xC9, 0xC5, 0xF8, 0x2E, 0xC1, 0x0F, 0x87, 0xEC, 0x07, 0x00, 0x00
	};
	static const uint8_t kOn3[23] = {
		0xC5, 0xFA, 0x10, 0x05, 0x77, 0xA3, 0x45, 0x09, 0xE9, 0xF6, 0x07, 0x00,
		0x00, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
	};
	if (g_patchMailbox.daemonAlive) {
		PatchEntry batch[3] = {
			MakeSiteEntry(PatchLensFlare1, kOrig1, kOn1, 4, on),
			MakeSiteEntry(PatchLensFlare2, kOrig1, kOn1, 4, on),
			MakeSiteEntry(PatchLensFlare3, kOrig3, kOn3, 23, on)
		};
		int r = Runtime::PatchMailboxBatch(batch, 3u);
		Log("patch noflare (3 sites, en=%d): mailbox r=%d", on ? 1 : 0, r);
		return r == 1;
	}
	bool ok1 = PatchSite(PatchLensFlare1, kOrig1, kOn1, 4, on);
	bool ok2 = PatchSite(PatchLensFlare2, kOrig1, kOn1, 4, on);
	bool ok3 = PatchSite(PatchLensFlare3, kOrig3, kOn3, 23, on);
	return ok1 && ok2 && ok3;
}

bool SetNoMotionBlur(bool on)
{
	if (!Ready()) return false;
	static const uint8_t kOrig[6] = { 0x8A, 0x80, 0x28, 0x05, 0x00, 0x00 };
	static const uint8_t kOn[6]   = { 0x30, 0xC0, 0x90, 0x90, 0x90, 0x90 };
	bool okCode = false;
	if (g_patchMailbox.daemonAlive) {
		PatchEntry batch[2] = {
			MakeSiteEntry(PatchMotionBlur1, kOrig, kOn, 6, on),
			MakeSiteEntry(PatchMotionBlur2, kOrig, kOn, 6, on)
		};
		int r = Runtime::PatchMailboxBatch(batch, 2u);
		Log("patch noblur (2 sites, en=%d): mailbox r=%d", on ? 1 : 0, r);
		okCode = (r == 1);
	} else {
		bool ok1 = PatchSite(PatchMotionBlur1, kOrig, kOn, 6, on);
		bool ok2 = PatchSite(PatchMotionBlur2, kOrig, kOn, 6, on);
		okCode = ok1 && ok2;
	}
	uint8_t live = on ? 0 : 1;
	bool ok3 = WriteEbootBytes(MotionBlurLive, &live, 1);
	return okCode || ok3;
}

bool SetCloseGameFix(bool on)
{
	if (!Ready()) return false;
	static const uint8_t kOrig[1] = { 0x20 };
	static const uint8_t kOn[1]   = { 0x01 };
	return PatchSite(PatchCloseFix, kOrig, kOn, 1, on);
}

} // namespace Engine
