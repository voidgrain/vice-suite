#include "game/EngineInternal.h"
#include "core/Input.h"
#include "core/Log.h"
#include "menu/Menu.h"
#include <pad.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

using namespace Offsets;

namespace Engine {
namespace Detail {

namespace {
	uint64_t s_lastWantedMs = 0;
	uint64_t s_lastHornBoostMs = 0;
	bool s_godApplied = false;
	uint8_t* s_godPed = nullptr;
	uint8_t* s_godDmg = nullptr;
	uint8_t* s_godStPtr = nullptr;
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

	struct BoxDef {
		uint32_t boxHash;
		uint32_t slotHash;
		int64_t  cap;
	};

	// Story-unlocked BuckMe Checking boxes in exact fill/spend order (total up to $2,000,000).
	const BoxDef kCheckingBoxes[4] = {
		{ 0x26457C8Eu, 0x006854CFu,   15000ll },
		{ 0x33894998u, 0x81CC2559u,   85000ll },
		{ 0x00FC0216u, 0x9E5F7B71u,  400000ll },
		{ 0xDB44180Cu, 0x33AFF5CFu, 1500000ll },
	};

	// Story-unlocked Family Savings goal boxes in exact fill order (total up to $2,000,000).
	const BoxDef kSavingsBoxes[5] = {
		{ 0xCFEFDCF1u, 0x937A1270u,    5000ll },
		{ 0xB84A2DA6u, 0x788D0627u,   95000ll },
		{ 0xA61B8949u, 0xA4373F43u,  400000ll },
		{ 0x6AB81283u, 0x8D339A67u,  500000ll },
		{ 0x88E64EDFu, 0x3AFC3978u, 1000000ll },
	};

	const int64_t kPocketCashCap = 20000ll;
	const int64_t kHomeStashCap  = 20000ll;

	struct StackSlot {
		uint8_t* stack;
		int64_t  cap;
		int64_t  cur;
	};

	struct AccountInfo {
		int64_t balance;
		int64_t cap;
		uint8_t boxes;
		bool    found;
		bool    writable;
	};

	struct ResolvedAccount {
		AccountInfo info;
		StackSlot   boxes[8];
		int         boxCount;
		uint8_t*    extraStacks[16];
		int         extraCount;
		int64_t     extraBalance;
	};

	struct StackUpdateDesc {
		uint64_t pad00[2];       // 0x00..0x0F
		uint64_t parentGuidLo;   // 0x10
		uint64_t parentGuidHi;   // 0x18
		int64_t  newQty;         // 0x20
		uint64_t pad28;          // 0x28
		uint32_t pad30;          // 0x30
		uint32_t reasonHash;     // 0x34
		uint32_t pad38;          // 0x38
		uint32_t slotHash;       // 0x3C
		uint32_t pad40;          // 0x40
		uint8_t  pad44;          // 0x44
		uint8_t  flags;          // 0x45
		uint8_t  changeMask;     // 0x46
		uint8_t  mode;           // 0x47
		void*    metaPtr;        // 0x48
		void*    auxPtr;         // 0x50
		uint8_t  outStatus;      // 0x58
		uint8_t  pad59[7];       // 0x59..0x5F
	};
	static_assert(offsetof(StackUpdateDesc, parentGuidLo) == 0x10, "desc +0x10");
	static_assert(offsetof(StackUpdateDesc, parentGuidHi) == 0x18, "desc +0x18");
	static_assert(offsetof(StackUpdateDesc, newQty)       == 0x20, "desc +0x20");
	static_assert(offsetof(StackUpdateDesc, reasonHash)   == 0x34, "desc +0x34");
	static_assert(offsetof(StackUpdateDesc, slotHash)     == 0x3C, "desc +0x3C");
	static_assert(offsetof(StackUpdateDesc, flags)        == 0x45, "desc +0x45");
	static_assert(offsetof(StackUpdateDesc, changeMask)   == 0x46, "desc +0x46");
	static_assert(offsetof(StackUpdateDesc, mode)         == 0x47, "desc +0x47");
	static_assert(offsetof(StackUpdateDesc, metaPtr)      == 0x48, "desc +0x48");
	static_assert(offsetof(StackUpdateDesc, auxPtr)       == 0x50, "desc +0x50");

	bool SetStackQuantityNative(uint8_t* invInner, uint8_t* inv, uint8_t* stack, int64_t newQty, CashVmaCache* vc)
	{
		if (!stack || !vc->Write((uint64_t)(stack + 0x18), 8)) return false;
		if (newQty < 0) newQty = 0;

		uint8_t* parent = *(uint8_t**)(stack + 0x30);
		if (invInner && inv && parent &&
			vc->Read((uint64_t)invInner, 0xC0) &&
			vc->Read((uint64_t)inv, 0x30) &&
			vc->Read((uint64_t)parent, 0x38) &&
			vc->Read((uint64_t)stack, 0x50)) {
			StackUpdateDesc desc;
			memset(&desc, 0, sizeof(desc));
			desc.parentGuidLo = *(const uint64_t*)(parent + 0x20);
			desc.parentGuidHi = *(const uint64_t*)(parent + 0x28);
			desc.newQty       = newQty;
			desc.reasonHash   = 0;
			desc.slotHash     = *(const uint32_t*)(stack + 0x40);
			desc.flags        = *(const uint8_t*)(stack + 0x44);

			uint32_t evId = 0;
			// Lock invInner's critical section (+0x90) just like Rockstar's 0x26A1DB0 caller.
			Fn<CallArgPtr_t>(PhysicsLock)(invInner + 0x90);
			bool ok = Fn<UpdateInvStack_t>(UpdateInventoryStack)(invInner, inv, &evId, stack, &desc);
			// If No Money Decrease is active during an explicit Reset, ensure stack quantity reflects target.
			if (*(int64_t*)(stack + 0x18) != newQty) {
				*(int64_t*)(stack + 0x18) = newQty;
			}
			Fn<CallArgPtr_t>(PhysicsUnlock)(invInner + 0x90);
			return ok;
		}

		*(int64_t*)(stack + 0x18) = newQty;
		return true;
	}

	uint32_t ReadItemHash(uint8_t* node, CashVmaCache* vc)
	{
		if (!node || !vc->Read((uint64_t)node, 0x50)) return 0;
		uint8_t* idef = *(uint8_t**)(node + 0x38);
		if (!idef || !vc->Read((uint64_t)idef, 0x18)) return 0;
		return *(const uint32_t*)(idef + 0x08);
	}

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

	uint8_t* FindDirectChildByItem(uint8_t* parent, CashVmaCache* vc, uint32_t targetItem)
	{
		if (!parent || !targetItem) return nullptr;
		if (!vc->Read((uint64_t)parent, 0x50)) return nullptr;
		uint8_t** children = *(uint8_t***)(parent + 0x08);
		uint16_t cnt = *(const uint16_t*)(parent + 0x10);
		if (!children || cnt == 0 || cnt > 256 || !vc->Read((uint64_t)children, (uint64_t)cnt * 8u)) return nullptr;
		for (uint16_t i = 0; i < cnt; i++) {
			uint8_t* ch = children[i];
			if (ch && ReadItemHash(ch, vc) == targetItem) return ch;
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
			if (ReadItemHash(stack, vc) == ItemCurrencyCash) {
				if (!requireWalletLoc || *(const uint32_t*)(stack + 0x40) == LocWallet) {
					return stack;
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

	void CollectPocketAccount(uint8_t* root, CashVmaCache* vc, uint32_t charLoc, ResolvedAccount* out)
	{
		memset(out, 0, sizeof(*out));
		out->info.cap = kPocketCashCap;
		if (!root || !charLoc) return;
		uint8_t* charNode = FindDirectChildByLoc(root, vc, charLoc);
		if (!charNode) return;

		uint8_t* walletGrp = FindDirectChildByItem(charNode, vc, ItemWalletGroup);
		uint8_t* walletBox = walletGrp ? FindDirectChildByItem(walletGrp, vc, ItemWalletBox) : nullptr;
		if (!walletBox && walletGrp) walletBox = FindDirectChildByLoc(walletGrp, vc, LocCashContainer);

		uint8_t* stack = nullptr;
		if (walletBox && vc->Read((uint64_t)walletBox, 0x50)) {
			uint8_t** ch = *(uint8_t***)(walletBox + 0x08);
			uint16_t cnt = *(const uint16_t*)(walletBox + 0x10);
			if (ch && cnt > 0 && cnt <= 32 && vc->Read((uint64_t)ch, (uint64_t)cnt * 8u)) {
				for (uint16_t i = 0; i < cnt; i++) {
					if (ch[i] && ReadItemHash(ch[i], vc) == ItemCurrencyCash &&
						*(const uint32_t*)(ch[i] + 0x40) == LocWallet) {
						stack = ch[i];
						break;
					}
				}
			}
		}
		if (!stack) stack = FindCashStackBfs(charNode, vc, true);

		out->info.found = (walletBox != nullptr || walletGrp != nullptr || stack != nullptr);
		if (stack && vc->Write((uint64_t)(stack + 0x18), 8)) {
			int64_t cur = *(const int64_t*)(stack + 0x18);
			if (cur < 0) cur = 0;
			out->boxes[0] = { stack, kPocketCashCap, cur };
			out->boxCount = 1;
			out->info.balance = cur;
			out->info.boxes = 1;
			out->info.writable = true;
		}
	}

	void CollectBoxedAccount(uint8_t* root, CashVmaCache* vc, uint32_t acctItemHash,
		const BoxDef* defs, int defCount, ResolvedAccount* out)
	{
		memset(out, 0, sizeof(*out));
		if (!root) return;
		uint8_t* acctNode = FindDirectChildByItem(root, vc, acctItemHash);
		if (!acctNode || !vc->Read((uint64_t)acctNode, 0x50)) return;
		out->info.found = true;

		uint8_t** children = *(uint8_t***)(acctNode + 0x08);
		uint16_t cnt = *(const uint16_t*)(acctNode + 0x10);
		if (!children || cnt == 0 || cnt > 64 || !vc->Read((uint64_t)children, (uint64_t)cnt * 8u)) return;

		// Collect known deposit boxes in strict fill order so money stays spendable and save-safe.
		for (int d = 0; d < defCount && out->boxCount < 8; d++) {
			for (uint16_t i = 0; i < cnt; i++) {
				uint8_t* box = children[i];
				if (!box || ReadItemHash(box, vc) != defs[d].boxHash) continue;
				uint8_t** bch = *(uint8_t***)(box + 0x08);
				uint16_t bcnt = *(const uint16_t*)(box + 0x10);
				if (!bch || bcnt == 0 || bcnt > 128 || !vc->Read((uint64_t)bch, (uint64_t)bcnt * 8u)) break;
				bool gotFirst = false;
				for (uint16_t k = 0; k < bcnt; k++) {
					uint8_t* st = bch[k];
					if (!st || ReadItemHash(st, vc) != ItemCurrencyCash) continue;
					if (!vc->Write((uint64_t)(st + 0x18), 8)) continue;
					int64_t q = *(const int64_t*)(st + 0x18);
					if (q < 0) q = 0;
					if (!gotFirst) {
						out->boxes[out->boxCount++] = { st, defs[d].cap, q };
						out->info.balance += q;
						out->info.cap += defs[d].cap;
						gotFirst = true;
					} else if (out->extraCount < 16) {
						out->extraStacks[out->extraCount++] = st;
						out->extraBalance += q;
						out->info.balance += q;
					}
				}
				break;
			}
		}

		out->info.boxes = (uint8_t)out->boxCount;
		out->info.writable = (out->boxCount > 0);
	}

	void CollectHomeStashAccount(uint8_t* root, CashVmaCache* vc, ResolvedAccount* out)
	{
		memset(out, 0, sizeof(*out));
		out->info.cap = kHomeStashCap;
		if (!root) return;
		uint8_t* prop = FindDirectChildByItem(root, vc, ItemPropertyStorage);
		if (!prop || !vc->Read((uint64_t)prop, 0x50)) return;
		out->info.found = true;

		uint8_t** children = *(uint8_t***)(prop + 0x08);
		uint16_t cnt = *(const uint16_t*)(prop + 0x10);
		if (!children || cnt == 0 || cnt > 64 || !vc->Read((uint64_t)children, (uint64_t)cnt * 8u)) return;

		int64_t capSum = 0;
		for (uint16_t i = 0; i < cnt && out->boxCount < 8; i++) {
			uint8_t* box = children[i];
			if (!box || !vc->Read((uint64_t)box, 0x50)) continue;
			if (*(const uint32_t*)(box + 0x40) != LocCashContainer) continue;
			uint8_t** bch = *(uint8_t***)(box + 0x08);
			uint16_t bcnt = *(const uint16_t*)(box + 0x10);
			if (!bch || bcnt == 0 || bcnt > 32 || !vc->Read((uint64_t)bch, (uint64_t)bcnt * 8u)) continue;
			for (uint16_t k = 0; k < bcnt && out->boxCount < 8; k++) {
				uint8_t* st = bch[k];
				if (!st || ReadItemHash(st, vc) != ItemCurrencyCash) continue;
				if (!vc->Write((uint64_t)(st + 0x18), 8)) continue;
				int64_t q = *(const int64_t*)(st + 0x18);
				if (q < 0) q = 0;
				out->boxes[out->boxCount++] = { st, kHomeStashCap, q };
				out->info.balance += q;
				capSum += kHomeStashCap;
			}
		}
		if (out->boxCount > 0) {
			out->info.cap = capSum;
			out->info.boxes = (uint8_t)out->boxCount;
			out->info.writable = true;
		}
	}

	uint32_t OtherCharLoc(uint32_t activeChar)
	{
		if (activeChar == LocChar0) return LocChar1;
		if (activeChar == LocChar1) return LocChar0;
		return 0;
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

void ApplyAllMoneyAction(uint8_t* ped, bool resetZero)
{
	CashVmaCache vc;
	vc.Reset();
	uint8_t* root = nullptr;
	uint8_t* inv = nullptr;
	uint32_t activeChar = 0;
	if (!GetPlayerInventoryRoot(ped, &vc, &root, &inv, &activeChar)) {
		Log("money(all): inventory root not ready (ped=%p)", ped);
		PublishActionEvent(resetZero ? "Reset all money" : "Max all money",
			"Inventory not ready - enter free roam", Menu::ICON_CASH_OFF, true);
		return;
	}
	uint8_t* invInner = inv ? *(uint8_t**)(inv + 0x10) : nullptr;

	ResolvedAccount accts[5];
	static const char* const kNames[5] = {
		"Pocket", "Partner", "Checking", "Savings", "HomeStash"
	};
	CollectPocketAccount(root, &vc, activeChar, &accts[0]);
	CollectPocketAccount(root, &vc, OtherCharLoc(activeChar), &accts[1]);
	CollectBoxedAccount(root, &vc, ItemBankChecking, kCheckingBoxes, 4, &accts[2]);
	CollectBoxedAccount(root, &vc, ItemBankSavings, kSavingsBoxes, 5, &accts[3]);
	CollectHomeStashAccount(root, &vc, &accts[4]);

	int updatedAccts = 0;
	int64_t grandTotal = 0;
	for (int a = 0; a < 5; a++) {
		ResolvedAccount& r = accts[a];
		if (!r.info.writable || r.boxCount == 0) continue;

		int nativeOk = 0;
		int64_t after = 0;
		for (int i = 0; i < r.boxCount; i++) {
			int64_t put = resetZero ? 0 : r.boxes[i].cap;
			if (!resetZero && put == r.boxes[i].cur && put > 0) {
				SetStackQuantityNative(invInner, inv, r.boxes[i].stack, put - 1, &vc);
			}
			if (SetStackQuantityNative(invInner, inv, r.boxes[i].stack, put, &vc)) nativeOk++;
			after += put;
		}
		if (resetZero) {
			for (int i = 0; i < r.extraCount; i++) {
				SetStackQuantityNative(invInner, inv, r.extraStacks[i], 0, &vc);
			}
		} else {
			after += r.extraBalance;
		}

		updatedAccts++;
		grandTotal += after;
		Log("money(%s %s): boxes=%d native=%d %lld -> %lld (cap=%lld)",
			kNames[a], resetZero ? "reset" : "max", r.boxCount, nativeOk,
			(long long)r.info.balance, (long long)after, (long long)r.info.cap);
	}

	if (updatedAccts == 0) {
		PublishActionEvent(resetZero ? "Reset all money" : "Max all money",
			"No active money slots - get $1 first", Menu::ICON_CASH_OFF, true);
		return;
	}

	char sub[64];
	if (resetZero) {
		snprintf(sub, sizeof(sub), "%d account%s reset to $0",
			updatedAccts, updatedAccts == 1 ? "" : "s");
	} else {
		char fmt[28];
		FormatCash(grandTotal, fmt, sizeof(fmt));
		snprintf(sub, sizeof(sub), "%d account%s maxed (%s)",
			updatedAccts, updatedAccts == 1 ? "" : "s", fmt);
	}
	PublishActionEvent(resetZero ? "Reset all money" : "Max all money",
		sub, resetZero ? Menu::ICON_CASH_OFF : Menu::ICON_CASH);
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
	if (ped != s_godPed) {
		s_godPed = ped;
		s_godDmg = nullptr;
		s_godStPtr = nullptr;
		s_godApplied = false;
	}
	bool wantGod = g_godMode.load();
	if (wantGod && !s_godApplied) {
		Fn<SetFlag_t>(SetEntityFlag)(ped, 0x21C, 1);
		Fn<Handle_t>(HealthRestore)(HandleOf(ped));
		s_godApplied = true;
	} else if (!wantGod && s_godApplied) {
		Fn<SetFlag_t>(SetEntityFlag)(ped, 0x21C, 0);
		s_godApplied = false;
		s_godDmg = nullptr;
		s_godStPtr = nullptr;
	}

	if (!wantGod) return;

	// Ped-only invulnerability: never call CheatHealRepair() here so God Mode doesn't touch vehicles.
	uint32_t ph = HandleOf(ped);
	Fn<Handle_t>(HealthRestore)(ph);

	uint8_t* dmg = Fn<GetComp_t>(GetPedDamage)(ph);
	if (dmg != s_godDmg) {
		if (dmg && Readable((uint64_t)(dmg + 0x20), 8)) s_godDmg = dmg;
		else s_godDmg = nullptr;
		s_godStPtr = nullptr;
	}
	if (s_godDmg) {
		uint8_t* stPtr = *(uint8_t**)(s_godDmg + 0x20);
		if (stPtr != s_godStPtr) {
			if (stPtr && WritablePtr((uint64_t)(stPtr + 0xA8), 4)) s_godStPtr = stPtr;
			else s_godStPtr = nullptr;
		}
		if (s_godStPtr) {
			uint32_t* st = (uint32_t*)(s_godStPtr + 0xA8);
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
