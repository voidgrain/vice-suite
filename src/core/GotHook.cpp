#include "GotHook.h"
#include "Runtime.h"
#include "Log.h"
#include <kernel.h>
#include <string.h>

bool HookImport(const char* name, uint64_t slotOffset, void* hook, uint64_t base, uint64_t end, void* volatile* orig)
{
	uint64_t slot = base + slotOffset;
	if (slot + 8 > end) return false;

	SceKernelVirtualQueryInfo info;
	memset(&info, 0, sizeof(info));
	bool slotMapped = sceKernelVirtualQuery((void*)slot, 0, &info, sizeof(info)) >= 0 &&
		(info.isCommitted || info.isDirectMemory || info.isMapped);
	if (!slotMapped || !(info.protection & SCE_KERNEL_PROT_CPU_READ)) {
		Log("hook %s: slot not readable", name);
		return false;
	}

	uint64_t target = *(volatile uint64_t*)slot;
	if (!target) {
		Log("hook %s: slot empty", name);
		return false;
	}
	// a target inside the eboot is only fine if it's mapped executable (another hook chained in)
	if (target >= base && target < end) {
		SceKernelVirtualQueryInfo t;
		memset(&t, 0, sizeof(t));
		bool tMapped = sceKernelVirtualQuery((void*)target, 0, &t, sizeof(t)) >= 0 &&
			(t.isCommitted || t.isDirectMemory || t.isMapped);
		if (!tMapped || !(t.protection & SCE_KERNEL_PROT_CPU_EXEC)) {
			Log("hook %s: slot holds 0x%llx, not an import", name, (unsigned long long)target);
			return false;
		}
	}

	uint64_t page = slot & ~0x3FFFull;
	bool writable = (info.protection & SCE_KERNEL_PROT_CPU_WRITE) != 0;
	if (!writable && sceKernelMprotect((void*)page, 0x4000, SCE_KERNEL_PROT_CPU_RW) < 0) {
		// RELRO fallback on firmwares that block mprotect on eboot GOT pages
		*orig = (void*)target;
		__atomic_thread_fence(__ATOMIC_SEQ_CST);
		uint64_t hookVal = (uint64_t)hook;
		if (g_patchMailbox.daemonAlive && Runtime::PatchMailboxOp(1, slot, &hookVal, nullptr, 8) == 1) {
			Log("hook %s: ok (mailbox)", name);
			return true;
		}
		if (Runtime::PatchRemoteMem(slot, &hookVal, 8)) {
			Log("hook %s: ok (remote)", name);
			return true;
		}
		Log("hook %s: mprotect failed", name);
		return false;
	}
	*orig = (void*)target;
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	*(volatile uint64_t*)slot = (uint64_t)hook;
	if (!writable) sceKernelMprotect((void*)page, 0x4000, info.protection);

	Log("hook %s: ok", name);
	return true;
}
