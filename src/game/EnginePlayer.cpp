#include "game/EngineInternal.h"
#include "core/Input.h"
#include "core/Log.h"
#include "menu/Menu.h"
#include <pad.h>
#include <stdio.h>
#include <string.h>

using namespace Offsets;

namespace Engine {
namespace Detail {

namespace {
	uint64_t s_lastWantedMs = 0;
	uint64_t s_lastHornBoostMs = 0;
	bool s_godApplied = false;
	uint32_t s_lastAliveState = 0;
	bool s_hasAliveState = false;
	uint64_t s_jumpFallProtectUntilMs = 0;
	bool s_fallFlagApplied = false;
	uint64_t s_lastFallFlagMs = 0, s_lastSoftFallMs = 0, s_lastSprintMs = 0, s_lastMoonMs = 0;
	uint64_t s_lastMeteorMs = 0, s_lastBlackHoleMs = 0;
	bool s_prevJumpSq = false;
	bool s_prevHornL3 = false;

	bool s_noclipActive = false;
	uint8_t* s_noclipEnt = nullptr;
	float s_noclipX = 0.0f, s_noclipY = 0.0f, s_noclipZ = 0.0f;
	float s_noclipHx = 0.0f, s_noclipHy = 1.0f;
	uint64_t s_noclipLastMs = 0;

	uint8_t s_cloneBuf[64] = {};

	void FormatCash(int64_t val, char* out, size_t cap)
	{
		bool neg = val < 0;
		uint64_t u = neg ? (uint64_t)(-val) : (uint64_t)val;
		char rev[32];
		int n = 0, digits = 0;
		do {
			if (digits > 0 && (digits % 3) == 0 && n < 30) rev[n++] = ',';
			rev[n++] = (char)('0' + (u % 10));
			u /= 10;
			digits++;
		} while (u > 0 && n < 30);
		size_t p = 0;
		if (neg && p + 1 < cap) out[p++] = '-';
		if (p + 1 < cap) out[p++] = '$';
		while (n > 0 && p + 1 < cap) out[p++] = rev[--n];
		out[p] = 0;
	}

	struct CashVmaCache {
		struct Entry { uint64_t start, end; uint32_t prot; };
		Entry e[16];
		int count;
		void Reset() { count = 0; }
		bool Check(uint64_t addr, uint64_t len, uint32_t needProt)
		{
			if (addr < 0x100000ull || addr + len < addr) return false;
			for (int i = 0; i < count; i++) {
				if (addr >= e[i].start && addr + len <= e[i].end)
					return (e[i].prot & needProt) == needProt;
			}
			SceKernelVirtualQueryInfo info;
			// Note: PS5 direct-mapped VMAs can have isCommitted==0 while mapped+readable.
			if (sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) < 0)
				return false;
			if (count < 16) {
				e[count++] = { (uint64_t)info.start, (uint64_t)info.end, (uint32_t)info.protection };
			}
			return ((uint32_t)info.protection & needProt) == needProt &&
				(uint64_t)info.start <= addr && (uint64_t)info.end >= addr + len;
		}
		bool Read(uint64_t addr, uint64_t len)  { return Check(addr, len, SCE_KERNEL_PROT_CPU_READ); }
		bool Write(uint64_t addr, uint64_t len) { return Check(addr, len, SCE_KERNEL_PROT_CPU_WRITE); }
	};

	struct CashBfsItem { uint8_t* node; uint8_t depth; };
	CashBfsItem s_cashQueue[512];

	bool GetPlayerInventoryRoot(uint8_t* ped, CashVmaCache* vc, uint8_t** outRoot, uint8_t** outInv, uint32_t* outActiveChar)
	{
		if (outRoot) *outRoot = nullptr;
		if (outInv) *outInv = nullptr;
		if (outActiveChar) *outActiveChar = 0;
		if (!ped) return false;
		uint32_t h = HandleOf(ped);
		if (((h >> 17) & 0x1Fu) != 3u) return false;
		uint8_t* comp = Fn<GetComp_t>(GetPedInventoryComp)(h);
		if (!comp || !vc->Read((uint64_t)comp, 0x28)) return false;
		uint8_t* inv = *(uint8_t**)(comp + 0x18);
		if (!inv || !vc->Read((uint64_t)inv, 0x20)) return false;
		uint32_t activeChar = *(const uint32_t*)(inv + 0x0C);
		uint8_t* invInner = *(uint8_t**)(inv + 0x10);
		if (!invInner || !vc->Read((uint64_t)invInner, 0x80)) return false;
		uint8_t* rootStack = *(uint8_t**)(invInner + 0x70);
		if (!rootStack || !vc->Read((uint64_t)rootStack, 0x50)) return false;
		if (outRoot) *outRoot = rootStack;
		if (outInv) *outInv = inv;
		if (outActiveChar) *outActiveChar = activeChar;
		return true;
	}

	uint8_t* FindDirectChildByLoc(uint8_t* parent, CashVmaCache* vc, uint32_t targetLoc)
	{
		if (!parent || !targetLoc || targetLoc == LocNone) return nullptr;
		if (!vc->Read((uint64_t)parent, 0x50)) return nullptr;
		uint8_t** children = *(uint8_t***)(parent + 0x08);
		uint16_t cnt = *(const uint16_t*)(parent + 0x10);
		if (!children || cnt == 0 || cnt > 256 || !vc->Read((uint64_t)children, (uint64_t)cnt * 8u)) return nullptr;
		for (uint16_t i = 0; i < cnt; i++) {
			uint8_t* ch = children[i];
			if (ch && vc->Read((uint64_t)ch, 0x50) && *(const uint32_t*)(ch + 0x40) == targetLoc) {
				return ch;
			}
		}
		return nullptr;
	}

	// Breadth-first search skips massive (>256-child) wardrobe containers so budget is never exhausted.
	uint8_t* FindCashStackBfs(uint8_t* start, CashVmaCache* vc, bool requireWalletLoc)
	{
		if (!start) return nullptr;
		int qHead = 0, qTail = 0;
		s_cashQueue[qTail++] = { start, 0 };
		while (qHead < qTail) {
			CashBfsItem cur = s_cashQueue[qHead++];
			uint8_t* stack = cur.node;
			if (!stack || cur.depth > 5 || !vc->Read((uint64_t)stack, 0x50)) continue;
			uint8_t* idef = *(uint8_t**)(stack + 0x38);
			if (idef && vc->Read((uint64_t)idef, 0x18)) {
				if (*(const uint32_t*)(idef + 0x08) == ItemCurrencyCash) {
					if (!requireWalletLoc || *(const uint32_t*)(stack + 0x40) == LocWallet) {
						return stack;
					}
				}
			}
			if (cur.depth >= 5) continue;
			uint8_t** children = *(uint8_t***)(stack + 0x08);
			uint16_t cnt = *(const uint16_t*)(stack + 0x10);
			if (!children || cnt == 0 || cnt > 256 || !vc->Read((uint64_t)children, (uint64_t)cnt * 8u)) continue;
			for (uint16_t i = 0; i < cnt && qTail < 512; i++) {
				if (children[i]) s_cashQueue[qTail++] = { children[i], (uint8_t)(cur.depth + 1) };
			}
		}
		return nullptr;
	}

	uint8_t* FindActiveCashStack(uint8_t* ped, CashVmaCache* vc, uint8_t** outInv)
	{
		uint8_t* root = nullptr;
		uint8_t* inv = nullptr;
		uint32_t activeChar = 0;
		if (!GetPlayerInventoryRoot(ped, vc, &root, &inv, &activeChar)) return nullptr;
		if (outInv) *outInv = inv;

		uint8_t* charNode = FindDirectChildByLoc(root, vc, activeChar);
		// 1. Active character's dedicated wallet slot (LocWallet)
		if (charNode) {
			uint8_t* s = FindCashStackBfs(charNode, vc, true);
			if (s) return s;
		}
		// 2. Any protagonist's dedicated wallet slot (LocWallet) across the inventory root
		if (uint8_t* w = FindCashStackBfs(root, vc, true)) return w;
		// 3. Fallback: any currency stack under active character or root
		if (charNode) {
			uint8_t* s = FindCashStackBfs(charNode, vc, false);
			if (s) return s;
		}
		return FindCashStackBfs(root, vc, false);
	}
}

void GetEntityWorldPos(const uint8_t* ent, float* ox, float* oy, float* oz)
{
	int16_t sx = *(const int16_t*)(ent + 0x7C);
	int16_t sy = *(const int16_t*)(ent + 0x7E);
	*ox = (float)sx * 32.0f + *(const float*)(ent + 0x70);
	*oy = (float)sy * 32.0f + *(const float*)(ent + 0x74);
	*oz = *(const float*)(ent + 0x78);
}

float DistSqBetween(const uint8_t* a, const uint8_t* b)
{
	float ax, ay, az, bx, by, bz;
	GetEntityWorldPos(a, &ax, &ay, &az);
	GetEntityWorldPos(b, &bx, &by, &bz);
	float dx = ax - bx, dy = ay - by, dz = az - bz;
	return dx * dx + dy * dy + dz * dz;
}

void UpdateVel(VelTracker* vt, uint8_t* ent, uint64_t now)
{
	if (!ent) { vt->ent = nullptr; vt->vx = vt->vy = vt->vz = 0.0f; return; }
	float x, y, z;
	GetEntityWorldPos(ent, &x, &y, &z);
	if (vt->ent != ent || now <= vt->tsMs || now - vt->tsMs >= 200) {
		vt->ent = ent;
		vt->x = x; vt->y = y; vt->z = z;
		vt->vx = vt->vy = vt->vz = 0.0f;
		vt->tsMs = now;
		return;
	}
	float dt = (float)(now - vt->tsMs) / 1000.0f;
	vt->vx = vt->vx * 0.5f + ((x - vt->x) / dt) * 0.5f;
	vt->vy = vt->vy * 0.5f + ((y - vt->y) / dt) * 0.5f;
	vt->vz = vt->vz * 0.5f + ((z - vt->z) / dt) * 0.5f;
	vt->x = x; vt->y = y; vt->z = z;
	vt->tsMs = now;
}

float ApproxSpeedKmh(const VelTracker& vt)
{
	return FastSqrt(vt.vx * vt.vx + vt.vy * vt.vy + vt.vz * vt.vz) * 3.6f;
}

void ApplyEntityVelocity(uint8_t* ent, float vx, float vy, float vz)
{
	if (!ent) return;
	PhysLock();
	uint8_t* phys = Fn<GetPhys_t>(GetPhysicsCollider)(HandleOf(ent));
	if (phys) {
		__m128 vel = _mm_set_ps(0.0f, vz, vy, vx);
		uint64_t subPtr = *(uint64_t*)(phys + 0x8) & ~0xFull;
		if (subPtr) {
			uint8_t* sub = *(uint8_t**)(subPtr + 0x38);
			if (sub && *(int32_t*)(sub + 0x10) != 0) {
				Fn<SetSubVel_t>(SetColliderVelocity)(sub, vel);
			}
		}
		void** vtbl = *(void***)phys;
		((ColliderSetVel_t)vtbl[0x150 / 8])(phys, vel);
	}
	PhysUnlock();
}

void ApplyEntityXform(uint8_t* ent, uint8_t* xform, float wx, float wy, float wz)
{
	if (!ent || !xform) return;
	int nsx = (int)(wx * 0.03125f);
	int nsy = (int)(wy * 0.03125f);
	if (wx < 0.0f && (float)nsx * 32.0f > wx) nsx--;
	if (wy < 0.0f && (float)nsy * 32.0f > wy) nsy--;
	*(float*)(xform + 0x30) = wx - (float)nsx * 32.0f;
	*(float*)(xform + 0x34) = wy - (float)nsy * 32.0f;
	*(float*)(xform + 0x38) = wz;
	*(int16_t*)(xform + 0x3C) = (int16_t)nsx;
	*(int16_t*)(xform + 0x3E) = (int16_t)nsy;

	PhysLock();
	void** vtbl = *(void***)ent;
	((SetXform_t)vtbl[0x178 / 8])(ent, xform, 1, 1, 0);
	if (*(const uint8_t*)(ent + 0x30) == 2) {
		uint8_t* syncObj = Fn<GetComp_t>(SyncEntLookup)(HandleOf(ent));
		if (syncObj) Fn<Object_t>(SyncEntApply)(syncObj);
	}
	PhysUnlock();
}

void TeleportEntity(uint8_t* ent, float wx, float wy, float wz)
{
	if (!ent) return;
	uint8_t xform[0x40];
	memcpy(xform, ent + 0x40, 0x40);
	ApplyEntityXform(ent, xform, wx, wy, wz);
}

uint8_t* ActiveTeleportTarget(uint8_t* ped, uint8_t* veh)
{
	if (veh && DistSqBetween(ped, veh) < 9.0f) return veh;
	return ped;
}

uint8_t* ResolveEntityHandle(uint32_t handle)
{
	if (!handle) return nullptr;
	uint32_t slot = handle & 0x1FFFFu;
	if (slot == 0x1FFFFu) return nullptr;
	uint32_t poolIdx = (handle >> 17) & 0x1Fu;
	uint64_t poolPtrAddr = g_base + EntityPools + (uint64_t)poolIdx * 8u;
	if (!Readable(poolPtrAddr, 8)) return nullptr;
	uint8_t* pool = *(uint8_t* volatile*)poolPtrAddr;
	if (!pool || !Readable((uint64_t)pool, 0x30)) return nullptr;
	uint8_t* base = *(uint8_t* const*)(pool + 0x00);
	uint32_t stride = *(const uint32_t*)(pool + 0x08);
	uint32_t cap = *(const uint32_t*)(pool + 0x0C);
	if (!base || !stride || slot >= cap) return nullptr;
	uint8_t* ent = base + (uint64_t)slot * stride;
	if (!Readable((uint64_t)ent, 0xA0)) return nullptr;
	if (*(const uint32_t*)(ent + 0x9C) != handle) return nullptr;
	return ent;
}

bool HasPhysicsCollider(uint32_t handle)
{
	PhysLock();
	uint8_t* phys = Fn<GetPhys_t>(GetPhysicsCollider)(handle);
	PhysUnlock();
	return phys != nullptr && Readable((uint64_t)phys, 0x10);
}

void GrantFallProtection(uint8_t* ped, uint64_t now, uint64_t ms)
{
	Fn<SetFlag_t>(SetEntityFlag)(ped, 0x419, 1);
	s_fallFlagApplied = true;
	s_lastFallFlagMs = now;
	if (now + ms > s_jumpFallProtectUntilMs) s_jumpFallProtectUntilMs = now + ms;
}

void SpawnExplosion(int type, float x, float y, float z)
{
	alignas(32) uint8_t desc[0x150];
	memset(desc, 0, sizeof(desc));
	*(int32_t*)(desc + 0x00) = type;
	*(float*)(desc + 0x10) = x;
	*(float*)(desc + 0x14) = y;
	*(float*)(desc + 0x18) = z;
	*(float*)(desc + 0x3C) = 1.0f;
	*(float*)(desc + 0x40) = 1.0f;
	*(uint64_t*)(desc + 0x48) = 0xBF8000003F800000ull;
	*(float*)(desc + 0x68) = 1.0f;
	*(uint64_t*)(desc + 0x84) = 0x00000000FFFFFFFFull;
	*(uint64_t*)(desc + 0x90) = 0x27F25C0E00000000ull;
	*(uint32_t*)(desc + 0xA8) = 0xFFFCFFFFu;
	*(int32_t*)(desc + 0xB4) = -1;
	*(int32_t*)(desc + 0xB8) = -1;
	*(int32_t*)(desc + 0xBC) = -1;
	*(uint64_t*)(desc + 0xC0) = 0x00000008FFFFFFFFull;
	*(float*)(desc + 0x10C) = 1.0f;
	*(float*)(desc + 0x110) = 1.0f;
	*(float*)(desc + 0x114) = 1.0f;
	*(int8_t*)(desc + 0x128) = -1;
	*(uint8_t*)(desc + 0x137) = 1;
	*(int32_t*)(desc + 0x13C) = -1;

	Fn<ExplodeFn_t>(ExplodeCall)(desc, 1, 6);

	static const uint32_t kRelSlots[4] = { 0x20, 0x28, 0x30, 0x70 };
	for (int i = 0; i < 4; i++) {
		void** slot = (void**)(desc + kRelSlots[i]);
		if (*slot) Fn<ExplodeRel_t>(ExplodeRelease)(*slot, slot);
	}
}

int ReadWanted(uint8_t* ped)
{
	if (!ped) return -1;
	uint32_t h = HandleOf(ped);
	if (((h >> 17) & 0x1F) != 3) return -1;
	uint8_t* comp = Fn<GetComp_t>(GetPlayerComp)(h);
	return comp ? *(int*)(comp + WantedLevel) : -1;
}

void StepWanted(uint8_t* ped, uint64_t now)
{
	if (g_neverWanted.load()) {
		if (g_wantedTarget > 0) {
			g_wantedTarget = -1;
			g_wantedStepsLeft = 0;
		}
		if (g_status.wanted > 0 && now - s_lastWantedMs >= 350) {
			s_lastWantedMs = now;
			Fn<Void_t>(CheatWantedDown)();
		}
		return;
	}
	if (g_wantedTarget < 0 || g_wantedStepsLeft <= 0) return;
	if (g_wantedStepMs != 0 && (now < g_wantedStepMs || now - g_wantedStepMs < 80)) return;

	int cur = ReadWanted(ped);
	if (cur < 0 || cur == g_wantedTarget) {
		g_wantedTarget = -1;
		g_wantedStepsLeft = 0;
		return;
	}
	if (cur > g_wantedTarget) {
		Log("wanted step down: %d -> %d", cur, g_wantedTarget);
		Fn<Void_t>(CheatWantedDown)();
	} else {
		Log("wanted step up: %d -> %d", cur, g_wantedTarget);
		Fn<Void_t>(CheatWantedUp)();
	}
	g_wantedStepsLeft--;
	g_wantedStepMs = now;
	if (g_wantedStepsLeft <= 0) g_wantedTarget = -1;
}

void ApplyCashAction(uint8_t* ped, bool resetZero, int64_t delta)
{
	CashVmaCache vc;
	vc.Reset();
	uint8_t* inv = nullptr;
	uint8_t* stack = FindActiveCashStack(ped, &vc, &inv);
	if (!stack || !vc.Write((uint64_t)(stack + 0x18), 8)) {
		Log("cash: wallet stack not found (ped=%p)", ped);
		PublishActionEvent("Cash", "Wallet not ready - enter free roam", Menu::ICON_CASH_OFF, true);
		return;
	}
	int64_t hudBefore = inv ? Fn<GetInvCount_t>(GetInvItemCount)(inv, ItemCurrencyCash, GroupCurrencyCash) : -1;
	int64_t cur = *(int64_t*)(stack + 0x18);
	int64_t next = resetZero ? 0 : (cur + delta);
	if (next < 0) next = 0;
	if (next > 999999999ll) next = 999999999ll;
	*(int64_t*)(stack + 0x18) = next;
	int64_t hudAfter = inv ? Fn<GetInvCount_t>(GetInvItemCount)(inv, ItemCurrencyCash, GroupCurrencyCash) : next;

	char fmt[32], sub[64];
	FormatCash(hudAfter >= 0 ? hudAfter : next, fmt, sizeof(fmt));
	snprintf(sub, sizeof(sub), resetZero ? "Reset to %s" : "Now %s", fmt);
	PublishActionEvent("Cash", sub, resetZero ? Menu::ICON_CASH_OFF : Menu::ICON_CASH);
	Log("cash: stack=%p loc=0x%08x %lld -> %lld (hud %lld -> %lld)",
		stack, *(const uint32_t*)(stack + 0x40),
		(long long)cur, (long long)next,
		(long long)hudBefore, (long long)hudAfter);
}

void ApplyMaxStats()
{
	int updated = 0;

	// 1. Strength (100), Cardio (100), Focus (75) for both Jason & Lucia
	uint64_t statMgrAddr = g_base + StatMgrGlobal;
	if (Readable(statMgrAddr, 8)) {
		uint8_t* mgr = *(uint8_t**)statMgrAddr;
		if (mgr && Readable((uint64_t)mgr, 0x10)) {
			uint8_t* arr = *(uint8_t**)mgr;
			uint32_t stride = *(const uint32_t*)(mgr + 8);
			if (arr && stride >= 0x138 && stride <= 0x1000 && Readable((uint64_t)arr, (uint64_t)stride * 2u)) {
				auto setSub = [&](uint8_t* ch, uint32_t off, int val) {
					uint8_t* sub = *(uint8_t**)(ch + off);
					if (sub && Readable((uint64_t)sub, 0x30) && *(const int32_t*)(sub + 0x2C) != val) {
						Fn<SetStat_t>(SetStatValue)(sub, val);
						updated++;
					}
				};
				for (int i = 0; i < 2; i++) {
					uint8_t* ch = arr + (uint64_t)i * stride;
					if (*(const uint64_t*)(ch + 0x08) == 0) continue;
					setSub(ch, 0x30, 100);
					setSub(ch, 0x120, 100);
					setSub(ch, 0x118, 100);
					setSub(ch, 0x38, 100);
					setSub(ch, 0x128, 100);
					setSub(ch, 0x40, 75);
					setSub(ch, 0x130, 75);
				}
			}
		}
	}

	// 2. Max Relationship (100) + Max Criminal Profile (only in active free roam state 0x30003)
	if (Readable(g_base + GameStateFlags, 4) && *(const uint32_t*)(g_base + GameStateFlags) == 0x30003u) {
		uint64_t rmAddr = g_base + RelCrimMgrGlobal;
		uint8_t* rm = Readable(rmAddr, 8) ? *(uint8_t**)rmAddr : nullptr;

		if (rm && Readable((uint64_t)rm, 0x198) &&
			*(const uint16_t*)(rm + 0x190) == 0 && *(const uint32_t*)(rm + 0x194) == 2) {
			int32_t cur = *(const int32_t*)(rm + 0x17C);
			int32_t cap = *(const int32_t*)(rm + 0x188);
			if (cur < 100 && cur < cap) {
				struct RelCallArg {
					uint64_t* valPtr;
					uint64_t z1, z2, z3;
					uint64_t val, z4;
				} arg = { nullptr, 0, 0, 0, 100, 0 };
				arg.valPtr = &arg.val;
				Fn<CallArgPtr_t>(SetRelationship)(&arg);
				updated++;
			}
		}

		if (rm && Readable((uint64_t)rm, 0x158) &&
			*(const uint64_t*)(rm + 0x140) != 0 &&
			*(const uint32_t*)(rm + 0x148) != 0 &&
			*(const uint64_t*)(rm + 0x150) != 0 &&
			Readable(g_base + CrimAuxGlobal, 8) &&
			*(const uint64_t*)(g_base + CrimAuxGlobal) != 0) {
			PhysLock();
			uint8_t* crimObj = Fn<GetPtrNoArg_t>(GetCrimObj)();
			if (crimObj && Readable((uint64_t)(crimObj - 8), 0x154) && *(const uint32_t*)(crimObj + 0x148) != 3) {
				uint8_t* sub140 = *(uint8_t**)(rm + 0x140);
				uint8_t* g80 = *(uint8_t**)(g_base + CrimAuxGlobal);
				if (sub140 && g80 && Readable((uint64_t)sub140, 0x28) && Readable((uint64_t)g80, 0x48)) {
					float baseF = *(const float*)(sub140 + 0x24);
					uint32_t argEdi = *(const uint32_t*)(g80 + 0x40) + 0x401574C0u;
					float maxF = Fn<GetCrimMax_t>(GetCrimMaxFloat)(argEdi, baseF);
					uint32_t maxBits = 0;
					memcpy(&maxBits, &maxF, 4);
					if ((maxBits & 0x7F800000u) != 0x7F800000u &&
						maxF > *(const float*)(crimObj + 0x144) &&
						Fn<GetIntNoArg_t>(GetCrimState)() == 7) {
						struct CrimCallArg {
							uint64_t* idPtr;
							uint64_t z1, z2;
							uint64_t id;
							uint64_t valBits;
						} arg = { nullptr, 0, 0, (uint64_t)*(const uint32_t*)(crimObj - 8), (uint64_t)maxBits };
						arg.idPtr = &arg.id;
						Fn<CallArgPtr_t>(SetCrimProfile)(&arg);
						updated++;
					}
				}
			}
			PhysUnlock();
		}
	}

	PublishActionEvent("Character stats",
		updated > 0 ? "Jason & Lucia stats maxed" : "All stats already at maximum",
		Menu::ICON_TROPHY);
	Log("max stats applied (%d fields)", updated);
}

void SpawnPlayerClone(uint8_t* ped)
{
	CloneArg c = {
		(uint64_t)s_cloneBuf,
		g_base + CloneVtblA,
		g_base + CloneVtblB,
		g_base + CloneVtblA
	};
	uint32_t h = Fn<SpawnClone_t>(SpawnPedClone)(ped, 1, 0, 0, 0, 0x21, c, c);
	Log("clone: handle %08x", h);
}

void TickGodMode(uint8_t* ped, uint64_t now)
{
	(void)now;
	bool wantGod = g_godMode.load();
	if (wantGod && !s_godApplied) {
		Fn<SetFlag_t>(SetEntityFlag)(ped, 0x21C, 1);
		Fn<Handle_t>(HealthRestore)(HandleOf(ped));
		s_godApplied = true;
	} else if (!wantGod && s_godApplied) {
		Fn<SetFlag_t>(SetEntityFlag)(ped, 0x21C, 0);
		s_godApplied = false;
	}

	if (!wantGod) return;

	// Ped-only invulnerability: never call CheatHealRepair() here so God Mode doesn't touch vehicles.
	uint32_t ph = HandleOf(ped);
	Fn<Handle_t>(HealthRestore)(ph);

	uint8_t* dmg = Fn<GetComp_t>(GetPedDamage)(ph);
	if (dmg && Readable((uint64_t)(dmg + 0x20), 8)) {
		uint8_t* stPtr = *(uint8_t**)(dmg + 0x20);
		if (stPtr && WritablePtr((uint64_t)(stPtr + 0xA8), 4)) {
			uint32_t* st = (uint32_t*)(stPtr + 0xA8);
			if (*st == 5 || *st == 6) {
				if (s_hasAliveState) {
					*st = s_lastAliveState;
					Fn<Handle_t>(HealthRestore)(ph);
				}
			} else {
				s_lastAliveState = *st;
				s_hasAliveState = true;
			}
		}
	}
}

void TickNoClip(uint8_t* ped, uint8_t* veh, uint64_t now)
{
	bool want = g_noClip.load();
	if (!want) {
		if (s_noclipActive) {
			s_noclipActive = false;
			s_noclipEnt = nullptr;
			Input::BlockNoClip(false);
			GrantFallProtection(ped, now, 6000);
		}
		return;
	}

	uint8_t* tgt = ActiveTeleportTarget(ped, veh);
	bool menuOpen = Menu::IsOpen();
	Input::BlockNoClip(!menuOpen);

	if (!s_noclipActive || s_noclipEnt != tgt) {
		s_noclipActive = true;
		s_noclipEnt = tgt;
		GetEntityWorldPos(tgt, &s_noclipX, &s_noclipY, &s_noclipZ);
		float fx = *(const float*)(tgt + 0x50);
		float fy = *(const float*)(tgt + 0x54);
		float len = FastSqrt(fx * fx + fy * fy);
		s_noclipHx = (len > 0.01f) ? (fx / len) : 0.0f;
		s_noclipHy = (len > 0.01f) ? (fy / len) : 1.0f;
		s_noclipLastMs = now;
	}

	float dt = (now > s_noclipLastMs) ? (float)(now - s_noclipLastMs) / 1000.0f : 0.016f;
	if (dt > 0.05f) dt = 0.05f;
	s_noclipLastMs = now;

	if (!menuOpen) {
		auto stickNorm = [](uint8_t raw) -> float {
			float v = ((float)raw - 128.0f) / 127.0f;
			if (v > -0.14f && v < 0.14f) return 0.0f;
			if (v > 1.0f) v = 1.0f;
			if (v < -1.0f) v = -1.0f;
			return v;
		};

		float lx = stickNorm(Input::LeftStickX());
		float ly = -stickNorm(Input::LeftStickY());
		float rx = stickNorm(Input::RightStickX());
		float r2 = Input::R2() > 18 ? (float)Input::R2() / 255.0f : 0.0f;
		float l2 = Input::L2() > 18 ? (float)Input::L2() / 255.0f : 0.0f;
		bool boost = (Input::Held() & SCE_PAD_BUTTON_L3) != 0;

		if (rx != 0.0f) {
			float ang = rx * 2.2f * dt;
			float a2 = ang * ang;
			float c = 1.0f - a2 * 0.5f;
			float s = ang - ang * a2 * 0.1666667f;
			float rVecX = s_noclipHy, rVecY = -s_noclipHx;
			float nhx = s_noclipHx * c + rVecX * s;
			float nhy = s_noclipHy * c + rVecY * s;
			float nlen = FastSqrt(nhx * nhx + nhy * nhy);
			if (nlen > 0.001f) {
				s_noclipHx = nhx / nlen;
				s_noclipHy = nhy / nlen;
			}
		}

		float speed = boost ? 64.0f : 18.0f;
		float rVecX = s_noclipHy, rVecY = -s_noclipHx;
		s_noclipX += (s_noclipHx * ly + rVecX * lx) * speed * dt;
		s_noclipY += (s_noclipHy * ly + rVecY * lx) * speed * dt;
		s_noclipZ += (r2 - l2) * (boost ? 42.0f : 14.0f) * dt;
	}

	uint8_t xform[0x40];
	memcpy(xform, tgt + 0x40, 0x40);
	float* xf = (float*)xform;
	xf[0] = s_noclipHy; xf[1] = -s_noclipHx; xf[2]  = 0.0f;
	xf[4] = s_noclipHx; xf[5] =  s_noclipHy; xf[6]  = 0.0f;
	xf[8] = 0.0f;       xf[9] =  0.0f;       xf[10] = 1.0f;

	ApplyEntityXform(tgt, xform, s_noclipX, s_noclipY, s_noclipZ);
	ApplyEntityVelocity(tgt, 0.0f, 0.0f, 0.0f);
	GrantFallProtection(ped, now, 6000);
}

void TickMovementAndFall(uint8_t* ped, uint8_t* veh, uint64_t now)
{
	bool god = g_godMode.load();
	bool noFall = g_noFall.load();
	bool sj = g_superJump.load();
	bool ss = g_superSprint.load();
	bool moon = g_moonGravity.load();
	bool noclip = g_noClip.load();

	uint32_t held = Menu::IsOpen() ? 0u : Input::Held();
	bool sqHeld = (held & SCE_PAD_BUTTON_SQUARE) != 0;
	bool l3Held = (held & SCE_PAD_BUTTON_L3) != 0;
	bool inVeh = (veh != nullptr) && (DistSqBetween(ped, veh) < 9.0f);
	bool onFoot = !inVeh;

	if (!noclip && g_hornBoost.load() && inVeh && l3Held && !s_prevHornL3 && (now - s_lastHornBoostMs >= 300)) {
		s_lastHornBoostMs = now;
		float spd = (float)g_boostSpeed.load();
		float fx = *(const float*)(veh + 0x50);
		float fy = *(const float*)(veh + 0x54);
		float fz = *(const float*)(veh + 0x58);
		ApplyEntityVelocity(veh, g_vehVel.vx + fx * spd, g_vehVel.vy + fy * spd, g_vehVel.vz + fz * spd);
	}
	s_prevHornL3 = l3Held;

	if (!noclip && sj && onFoot && sqHeld && !s_prevJumpSq) {
		GrantFallProtection(ped, now, 8000);
		float fx = *(const float*)(ped + 0x50);
		float fy = *(const float*)(ped + 0x54);
		ApplyEntityVelocity(ped, g_pedVel.vx + fx * 4.0f, g_pedVel.vy + fy * 4.0f, 16.0f);
	}
	s_prevJumpSq = sqHeld;

	if (!noclip && ss && onFoot && (held & SCE_PAD_BUTTON_CROSS) && (now - s_lastSprintMs >= 50)) {
		float h2 = g_pedVel.vx * g_pedVel.vx + g_pedVel.vy * g_pedVel.vy;
		if (h2 > 2.25f) {
			s_lastSprintMs = now;
			float fx = *(const float*)(ped + 0x50);
			float fy = *(const float*)(ped + 0x54);
			float vz = g_pedVel.vz;
			if (vz > 4.0f) vz = 4.0f;
			if (vz < -20.0f) vz = -20.0f;
			ApplyEntityVelocity(ped, fx * 15.0f, fy * 15.0f, vz);
		}
	}

	if (!noclip && moon && (now - s_lastMoonMs >= 32)) {
		uint8_t* tgt = inVeh ? veh : ped;
		const VelTracker& vt = inVeh ? g_vehVel : g_pedVel;
		if (vt.vz > 1.2f || vt.vz < -1.2f) {
			s_lastMoonMs = now;
			float newVz = vt.vz + 0.24f;
			if (newVz < -6.5f) newVz = -6.5f;
			ApplyEntityVelocity(tgt, vt.vx, vt.vy, newVz);
		}
	}

	bool fallingFast = onFoot && (g_pedVel.vz < -6.0f);
	bool wantFallProtect = god || noFall || moon || noclip || (now < s_jumpFallProtectUntilMs) || (sj && fallingFast);
	if (wantFallProtect) {
		if (!s_fallFlagApplied || (now - s_lastFallFlagMs >= 500)) {
			Fn<SetFlag_t>(SetEntityFlag)(ped, 0x419, 1);
			s_fallFlagApplied = true;
			s_lastFallFlagMs = now;
		}
		if ((noFall || sj || moon) && !god && !noclip && fallingFast && g_pedVel.vz < -16.0f && (now - s_lastSoftFallMs >= 60)) {
			s_lastSoftFallMs = now;
			ApplyEntityVelocity(ped, g_pedVel.vx, g_pedVel.vy, -8.0f);
		}
	} else if (s_fallFlagApplied) {
		Fn<SetFlag_t>(SetEntityFlag)(ped, 0x419, 0);
		s_fallFlagApplied = false;
	}
}

void TickChaos(uint8_t* ped, uint8_t* veh, uint64_t now)
{
	if (g_meteorShower.load() && now - s_lastMeteorMs >= 320) {
		s_lastMeteorMs = now;
		float px, py, pz;
		GetEntityWorldPos(ped, &px, &py, &pz);
		float rx = (float)((int32_t)(NextRand() % 80u) - 40);
		float ry = (float)((int32_t)(NextRand() % 80u) - 40);
		if (rx * rx + ry * ry < 144.0f) rx += (rx >= 0.0f ? 14.0f : -14.0f);
		SpawnExplosion(0, px + rx, py + ry, pz + 1.0f);
	}

	if (g_blackHole.load() && now - s_lastBlackHoleMs >= 45) {
		s_lastBlackHoleMs = now;
		float px, py, pz;
		GetEntityWorldPos(ped, &px, &py, &pz);
		float fx = *(const float*)(ped + 0x50);
		float fy = *(const float*)(ped + 0x54);
		float tx = px + fx * 14.0f, ty = py + fy * 14.0f, tz = pz + 5.0f;

		VehEntry entries[12];
		int cnt = CollectNearbyVehicles(ped, veh, 65.0f * 65.0f, entries, 12);
		for (int i = 0; i < cnt; i++) {
			float vx, vy, vz;
			GetEntityWorldPos(entries[i].ent, &vx, &vy, &vz);
			float dx = tx - vx, dy = ty - vy, dz = tz - vz;
			float d = FastSqrt(dx * dx + dy * dy + dz * dz);
			if (d > 2.5f) {
				float inv = 26.0f / d;
				ApplyEntityVelocity(entries[i].ent, dx * inv, dy * inv, dz * inv);
			} else {
				ApplyEntityVelocity(entries[i].ent, 0.0f, 0.0f, 2.0f);
			}
		}
	}
}

} // namespace Detail
} // namespace Engine
