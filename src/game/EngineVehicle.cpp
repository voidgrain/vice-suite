#include "game/EngineInternal.h"
#include "game/Vehicles.h"
#include "game/VehicleCatalog.h"
#include "core/Log.h"
#include "menu/Menu.h"
#include <stdio.h>
#include <string.h>

using namespace Offsets;

namespace Engine {
namespace Detail {

namespace {
	struct Spawn {
		bool active;
		int modelIndex;
		uint64_t hash;
		uint16_t req;
		uint32_t model;
		uint64_t startMs;
		const char* name;
	};

	struct SpawnSettle {
		bool active;
		bool seenHandle;
		bool inVeh;
		bool isAircraft;
		uint32_t handle;
		uint64_t startMs;
		uint64_t seenMs;
		float pedX, pedY, pedZ;
		float pedFx, pedFy;
		const char* name;
	};

	Spawn s_spawn = {};
	uint8_t s_aux[16];
	SpawnSettle s_spawnSettle = {};

	uint8_t* s_godVeh = nullptr;
	bool s_vehGodApplied = false;
	uint64_t s_lastVehGodMs = 0, s_lastVehHealthMs = 0, s_lastVehAutoFixMs = 0;
	uint64_t s_lastCheatHealRepairMs = 0;

	uint32_t s_trackerScanVeh = 0;
	uint64_t s_lastTrackerScanMs = 0;
	uint64_t s_trackerRescanAtMs = 0;
	uint32_t s_autoRemovedVh = 0;
	uint64_t s_autoRemovedMs = 0;
	uint32_t s_lastLoggedTrackerVh = 0;

	struct VmaCache {
		uint64_t start[8];
		uint64_t end[8];
		int count;
		int next;

		bool Check(uint64_t addr, uint64_t len)
		{
			if (addr < 0x100000ull || addr + len < addr) return false;
			for (int i = 0; i < count; i++) {
				if (addr >= start[i] && addr + len <= end[i]) return true;
			}
			SceKernelVirtualQueryInfo info;
			memset(&info, 0, sizeof(info));
			if (sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) < 0) return false;
			if (!(info.isCommitted || info.isDirectMemory || info.isMapped) ||
				!(info.protection & SCE_KERNEL_PROT_CPU_READ)) return false;
			uint64_t s = (uint64_t)info.start;
			uint64_t e = (uint64_t)info.end;
			if (s > addr || e < addr + len) return false;
			int idx = (count < 8) ? count++ : (next++ & 7);
			start[idx] = s;
			end[idx] = e;
			return true;
		}
	};

	struct TrackerDef { uint32_t hash; uint8_t kind; };
	const TrackerDef kTrackers[5] = {
		{ TrackerAdvanced, TRACKER_ADVANCED },
		{ TrackerAlarm,    TRACKER_ALARM    },
		{ TrackerMilitary, TRACKER_MILITARY },
		{ TrackerAircraft, TRACKER_AIRCRAFT },
		{ TrackerBasic,    TRACKER_BASIC    },
	};

	uint8_t MatchTrackerHash(uint32_t h)
	{
		for (int i = 0; i < 5; i++) {
			if (kTrackers[i].hash == h) return kTrackers[i].kind;
		}
		return TRACKER_NONE;
	}

	bool LookupModel(uint64_t hash, uint32_t* model)
	{
		uint64_t map = g_base + ArchetypeMap;
		uint32_t buckets = *(volatile uint32_t*)(map + 4);
		if (!buckets) return false;
		uint64_t b = map + 8 + (hash % buckets) * 0x58;

		uint32_t n = *(uint32_t*)(b + 4);
		uint64_t* keys = *(uint64_t**)(b + 8);
		uint32_t* vals = *(uint32_t**)(b + 0x18);
		uint32_t v = 0;
		bool found = false;
		if (n && keys && vals && Readable((uint64_t)keys, 8ull * n) && Readable((uint64_t)vals, 4ull * n))
			for (uint32_t i = 0; i < n && !found; i++)
				if (keys[i] == hash) { v = vals[i]; found = true; }

		if (!found) {
			uint8_t* arr = *(uint8_t**)(b + 0x48);
			uint16_t cnt = *(uint16_t*)(b + 0x50);
			if (arr && cnt && Readable((uint64_t)arr, 16ull * cnt))
				for (uint32_t i = 0; i < cnt && !found; i++)
					if (*(uint64_t*)(arr + 16 * i) == hash) { v = *(uint32_t*)(arr + 16 * i + 8); found = true; }
		}
		if (!found) return false;

		uint32_t ex = *(uint32_t*)(b + 0x24);
		uint32_t* exl = *(uint32_t**)(b + 0x28);
		if (ex && exl && Readable((uint64_t)exl, 4ull * ex))
			for (uint32_t i = 0; i < ex; i++)
				if (((v ^ exl[i]) & 0x3FFFFF) == 0) return false;
		*model = v;
		return true;
	}
}

bool SafeVehicleValid(uint8_t* ped, uint8_t* veh)
{
	if (!ped || !veh || !g_inGame.load() || g_spawnSettleActive) return false;
	if (!Readable((uint64_t)veh, 0xA0)) return false;
	uint32_t vh = HandleOf(veh);
	if (!vh || ((vh >> 17) & 0x1Fu) != 2u || ResolveEntityHandle(vh) != veh) return false;
	if (DistSqBetween(ped, veh) >= 9.0f) return false;
	return HasPhysicsCollider(vh);
}

void SafeCheatHealRepair(uint64_t now)
{
	// Never invoke Rockstar's CheatHealRepair twice within 250 ms across overlapping features
	if (s_lastCheatHealRepairMs && now >= s_lastCheatHealRepairMs && now - s_lastCheatHealRepairMs < 250) return;
	s_lastCheatHealRepairMs = now;
	Fn<Void_t>(CheatHealRepair)();
}

bool IsVehicleDamaged(uint8_t* veh)
{
	if (!veh || !Readable((uint64_t)veh, 0xA0)) return false;
	uint32_t vh = HandleOf(veh);
	if (!vh || ((vh >> 17) & 0x1Fu) != 2u) return false;
	uint8_t* comp = Fn<GetComp_t>(GetVehPartsComp)(vh);
	if (!comp || !Readable((uint64_t)comp, 0xD0)) return false;
	uint32_t count = *(const uint32_t*)(comp + 0xC4);
	uint8_t* arr = *(uint8_t**)(comp + 0xC8);
	if (!arr || count == 0 || count > 256) return false;
	if (!Readable((uint64_t)arr, (uint64_t)count * 20u)) return false;
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t* p = arr + (uint64_t)i * 20u;
		float maxHp = *(const float*)(p + 0x00);
		float curHp = *(const float*)(p + 0x04);
		if (maxHp >= 50.0f && curHp < maxHp * 0.72f) return true;
	}
	return false;
}

void RestoreVehiclePartsHealth(uint8_t* veh)
{
	if (!veh || !Readable((uint64_t)veh, 0xA0)) return;
	uint32_t vh = HandleOf(veh);
	if (!vh || ((vh >> 17) & 0x1Fu) != 2u) return;
	// Uses Rockstar's vehicle parts health component (0x28BDB0) rather than ped HealthRestore (0x4F0C3B0).
	uint8_t* comp = Fn<GetComp_t>(GetVehPartsComp)(vh);
	if (!comp || !Readable((uint64_t)comp, 0xD0)) return;
	uint32_t count = *(const uint32_t*)(comp + 0xC4);
	uint8_t* arr = *(uint8_t**)(comp + 0xC8);
	if (!arr || count == 0 || count > 256) return;
	if (!WritablePtr((uint64_t)arr, (uint64_t)count * 20u)) return;
	for (uint32_t i = 0; i < count; i++) {
		uint8_t* p = arr + (uint64_t)i * 20u;
		float maxHp = *(const float*)(p + 0x00);
		if (maxHp < 0.0f) maxHp = 0.0f;
		float curHp = *(const float*)(p + 0x04);
		if (maxHp > curHp) *(uint8_t*)(p + 0x11) = 1;
		*(float*)(p + 0x04) = maxHp;
	}
}

void SafeRepairVehicle(uint8_t* ped, uint8_t* veh, uint64_t now)
{
	if (!SafeVehicleValid(ped, veh)) return;
	uint32_t vh = HandleOf(veh);
	Log("repair veh %p handle %08x", veh, vh);
	SafeCheatHealRepair(now);
	RestoreVehiclePartsHealth(veh);
	Log("repair veh ok");
}

uint8_t DetectVehicleTracker(uint8_t* veh, uint32_t* outHash)
{
	if (outHash) *outHash = 0;
	uint64_t t0 = sceKernelGetProcessTime();
	VmaCache vma = {};
	if (!veh || !vma.Check((uint64_t)veh, 0xA0)) return TRACKER_NONE;
	uint32_t vh = HandleOf(veh);
	if (!vh || ((vh >> 17) & 0x1Fu) != 2u) return TRACKER_NONE;
	uint8_t* comp = Fn<GetComp_t>(GetVehCustomItemComp)(vh);
	if (!comp || !vma.Check((uint64_t)comp, 0x318)) return TRACKER_NONE;

	uint32_t count = *(const uint32_t*)(comp + 0x304);
	uint64_t arrAddr = *(const uint64_t*)(comp + 0x308);
	if (count == 0 || count > 1024 || !vma.Check(arrAddr, (uint64_t)count * 8u)) {
		return TRACKER_NONE;
	}

	uint8_t bestKind = TRACKER_NONE;
	uint32_t bestHash = 0;
	uint8_t* const* arr = (uint8_t* const*)arrAddr;
	for (uint32_t i = 0; i < count; i++) {
		uint8_t* def = arr[i];
		if (!def || !vma.Check((uint64_t)def, 0x24)) continue;
		uint32_t h = *(const uint32_t*)(def + 0x1C);
		uint8_t kind = MatchTrackerHash(h);
		if (kind != TRACKER_NONE && (bestKind == TRACKER_NONE || kind > bestKind)) {
			bestKind = kind;
			bestHash = h;
		}
	}

	if (vh != s_lastLoggedTrackerVh) {
		s_lastLoggedTrackerVh = vh;
		uint64_t dtUs = sceKernelGetProcessTime() - t0;
		Log("tracker scan: veh=%08x comp=%p cnt=%u -> kind=%u (0x%08x) in %llu us",
			vh, comp, count, (unsigned)bestKind, bestHash, (unsigned long long)dtUs);
	}
	if (outHash) *outHash = bestHash;
	return bestKind;
}

void RemoveVehicleTracker(uint8_t* ped, uint8_t* veh, bool manualTrigger)
{
	if (!SafeVehicleValid(ped, veh)) return;
	VmaCache vma = {};
	uint32_t vh = HandleOf(veh);
	uint8_t* comp = Fn<GetComp_t>(GetVehCustomItemComp)(vh);
	if (!comp || !vma.Check((uint64_t)comp, 0x318)) return;

	uint32_t count = *(const uint32_t*)(comp + 0x304);
	uint64_t arrAddr = *(const uint64_t*)(comp + 0x308);
	uint32_t matchedHashes[5] = {};
	int matchedCount = 0;
	uint8_t primaryKind = TRACKER_NONE;

	if (count > 0 && count <= 1024 && vma.Check(arrAddr, (uint64_t)count * 8u)) {
		uint8_t* const* arr = (uint8_t* const*)arrAddr;
		for (uint32_t i = 0; i < count; i++) {
			uint8_t* def = arr[i];
			if (!def || !vma.Check((uint64_t)def, 0x24)) continue;
			uint32_t h = *(const uint32_t*)(def + 0x1C);
			uint8_t kind = MatchTrackerHash(h);
			if (kind == TRACKER_NONE) continue;
			if (primaryKind == TRACKER_NONE || kind > primaryKind) primaryKind = kind;
			bool dup = false;
			for (int k = 0; k < matchedCount; k++) {
				if (matchedHashes[k] == h) { dup = true; break; }
			}
			if (!dup && matchedCount < 5) matchedHashes[matchedCount++] = h;
		}
	}

	if (matchedCount > 0) {
		for (int i = 0; i < matchedCount; i++) {
			Fn<RemoveCustomItem_t>(RemoveVehCustomItem)(comp, matchedHashes[i], 0);
		}
		g_status.vehTracker = TRACKER_NONE;
		s_trackerRescanAtMs = NowMs() + 450;
		Log("tracker removed: veh=%08x kind=%u count=%d", vh, (unsigned)primaryKind, matchedCount);
		char sub[56];
		snprintf(sub, sizeof(sub), "%s removed", TrackerKindTitle(primaryKind));
		PublishActionEvent("Tracker disabled", sub, Menu::ICON_SHIELD);
	} else if (manualTrigger) {
		for (int i = 0; i < 5; i++) {
			Fn<RemoveCustomItem_t>(RemoveVehCustomItem)(comp, kTrackers[i].hash, 0);
		}
		g_status.vehTracker = TRACKER_NONE;
		s_trackerRescanAtMs = NowMs() + 450;
		Log("tracker sweep: veh=%08x cnt=%u (no match in scan, queued all 5)", vh, count);
		PublishActionEvent("Vehicle tracker", "Cleared any active tracker", Menu::ICON_SHIELD);
	}
}

void FlipVehicleUpright(uint8_t* veh)
{
	if (!veh) return;
	float x, y, z;
	GetEntityWorldPos(veh, &x, &y, &z);
	uint8_t xform[0x40];
	memcpy(xform, veh + 0x40, 0x40);

	float* xf = (float*)xform;
	float fx = xf[4], fy = xf[5];
	float len = FastSqrt(fx * fx + fy * fy);
	float hx = (len > 0.01f) ? (fx / len) : 0.0f;
	float hy = (len > 0.01f) ? (fy / len) : 1.0f;

	xf[0] = hy;    xf[1] = -hx;  xf[2] = 0.0f;
	xf[4] = hx;    xf[5] = hy;   xf[6] = 0.0f;
	xf[8] = 0.0f;  xf[9] = 0.0f; xf[10] = 1.0f;

	ApplyEntityXform(veh, xform, x, y, z + 0.6f);
	ApplyEntityVelocity(veh, 0.0f, 0.0f, -0.5f);
}

int CollectNearbyVehicles(uint8_t* refEnt, uint8_t* skipVeh, float maxDistSq, VehEntry* out, int capOut)
{
	if (!refEnt || !out || capOut <= 0) return 0;
	uint64_t poolPtrAddr = g_base + VehiclePoolPtr;
	if (!Readable(poolPtrAddr, 8)) return 0;
	uint8_t* pool = *(uint8_t* volatile*)poolPtrAddr;
	if (!pool || !Readable((uint64_t)pool, 0x30)) return 0;

	uint8_t* base = *(uint8_t* const*)(pool + 0x00);
	uint32_t stride = *(const uint32_t*)(pool + 0x08);
	uint32_t cap = *(const uint32_t*)(pool + 0x0C);
	uint32_t* flags = *(uint32_t* const*)(pool + 0x20);
	uint32_t activeMask = *(const uint32_t*)(pool + 0x28);
	if (!base || !stride || !flags || cap == 0 || cap > 2048) return 0;

	int found = 0;
	for (uint32_t i = 0; i < cap && found < capOut; i++) {
		if (!Readable((uint64_t)&flags[i], 4)) break;
		if (((~flags[i]) & activeMask) != 0) continue;
		uint8_t* ent = base + (uint64_t)i * stride;
		if (ent == refEnt || ent == skipVeh) continue;
		if (!Readable((uint64_t)ent, 0xA0)) continue;
		float d2 = DistSqBetween(refEnt, ent);
		if (d2 <= maxDistSq) out[found++] = { ent, d2 };
	}
	return found;
}

void StartSpawn(int index, uint64_t now)
{
	if (index < 0 || index >= kVehicleModelCount) return;
	if (s_spawn.active) {
		if (s_spawn.req & 0x3FFF) Fn<StreamRelease_t>(StreamRelease)(&s_spawn.req);
		s_spawn.active = false;
	}
	s_spawnSettle.active = false;
	g_spawnSettleActive = false;
	const VehicleModel& vm = kVehicleModels[index];
	uint32_t model = 0;
	if (!LookupModel(vm.hash, &model)) {
		Log("spawn %s: unknown model", vm.name);
		PublishSpawnEvent(vm.name, false, false, index);
		return;
	}
	memset(s_aux, 0, sizeof(s_aux));
	s_spawn = { true, index, vm.hash, 0, model, now, vm.name };
	Fn<StreamRequest_t>(StreamRequest)(&s_spawn.req, &s_spawn.model, (void*)(g_base + StreamCtx), 0, 9, 1, 0, s_aux);
}

void StepSpawn(uint8_t* ped, uint8_t* veh, uint64_t now)
{
	if (!s_spawn.active) return;
	bool loaded = (s_spawn.req & 0x3FFF) && Fn<StreamReady_t>(StreamReadyA)(&s_spawn.req) &&
		Fn<StreamReady_t>(StreamReadyB)(&s_spawn.req);
	if (loaded) {
		float px = 0.0f, py = 0.0f, pz = 0.0f;
		float fx = 0.0f, fy = 1.0f;
		if (ped) {
			GetEntityWorldPos(ped, &px, &py, &pz);
			float rfx = *(const float*)(ped + 0x50);
			float rfy = *(const float*)(ped + 0x54);
			float flen = FastSqrt(rfx * rfx + rfy * rfy);
			if (flen > 0.01f) { fx = rfx / flen; fy = rfy / flen; }
		}
		bool doReplace = g_replacePrevVeh.load() && g_lastSpawnHandle && ResolveEntityHandle(g_lastSpawnHandle);
		uint32_t replaceHandle = doReplace ? g_lastSpawnHandle : 0x1FFFFu;
		Var<volatile uint32_t>(LastCheatVeh) = replaceHandle;
		Fn<Spawn_t>(SpawnVehicle)(s_spawn.hash);
		bool isAir = VehicleCatalog::IsAircraft(s_spawn.modelIndex);
		s_spawnSettle = { true, false, veh != nullptr, isAir, 0, now, 0, px, py, pz, fx, fy, s_spawn.name };
		g_spawnSettleActive = true;
		PublishSpawnEvent(s_spawn.name, true, doReplace, s_spawn.modelIndex);
		Log("spawned %s", s_spawn.name);
	} else if (now < s_spawn.startMs || now - s_spawn.startMs < 6000) {
		return;
	} else {
		Log("spawn %s: timed out", s_spawn.name);
		PublishSpawnEvent(s_spawn.name, false, false, s_spawn.modelIndex);
	}
	if (s_spawn.req & 0x3FFF) Fn<StreamRelease_t>(StreamRelease)(&s_spawn.req);
	s_spawn.active = false;
}

void StepSpawnSettle(uint64_t now)
{
	if (!s_spawnSettle.active) return;
	if (now > s_spawnSettle.startMs && now - s_spawnSettle.startMs > 3000) {
		Log("spawn settle %s: timed out", s_spawnSettle.name);
		s_spawnSettle.active = false;
		g_spawnSettleActive = false;
		return;
	}
	uint32_t h = Var<volatile uint32_t>(LastCheatVeh);
	if (!h || (h & 0x1FFFFu) == 0x1FFFFu) return;
	uint8_t* ent = ResolveEntityHandle(h);
	if (!ent || !HasPhysicsCollider(h)) return;

	if (!s_spawnSettle.seenHandle || s_spawnSettle.handle != h) {
		s_spawnSettle.seenHandle = true;
		s_spawnSettle.handle = h;
		s_spawnSettle.seenMs = now;
		return;
	}
	if (now < s_spawnSettle.seenMs || now - s_spawnSettle.seenMs < 60) return;

	g_lastSpawnHandle = h;
	float vx = 0.0f, vy = 0.0f, vz = 0.0f;
	GetEntityWorldPos(ent, &vx, &vy, &vz);
	float targetX = vx, targetY = vy, targetZ = vz;
	if (s_spawnSettle.isAircraft) {
		targetX = s_spawnSettle.pedX + s_spawnSettle.pedFx * 9.5f;
		targetY = s_spawnSettle.pedY + s_spawnSettle.pedFy * 9.5f;
		if (vz > s_spawnSettle.pedZ + 1.0f) {
			targetZ = vz - 1.95f;
		}
		if (targetZ < s_spawnSettle.pedZ + 0.25f) targetZ = s_spawnSettle.pedZ + 0.25f;
		TeleportEntity(ent, targetX, targetY, targetZ);
		ApplyEntityVelocity(ent, 0.0f, 0.0f, -0.5f);
	} else {
		if (vz > s_spawnSettle.pedZ + 1.0f) {
			float dropZ = s_spawnSettle.inVeh ? 1.95f : 2.20f;
			targetZ = vz - dropZ;
			TeleportEntity(ent, vx, vy, targetZ);
		}
		ApplyEntityVelocity(ent, 0.0f, 0.0f, -1.0f);
	}
	Log("spawn settle %s: handle %08x z %d -> %d cm%s", s_spawnSettle.name, h,
		(int)(vz * 100.0f), (int)(targetZ * 100.0f), s_spawnSettle.isAircraft ? " (aircraft centered)" : "");
	s_spawnSettle.active = false;
	g_spawnSettleActive = false;
}

void TickVehicleCheats(uint8_t* ped, uint8_t* veh, uint64_t now)
{
	bool wantVehGod = g_vehGodMode.load();
	bool wantAutoFix = g_vehAutoFix.load();
	if (veh != s_godVeh) {
		s_godVeh = veh;
		s_vehGodApplied = false;
	}
	if (!ped || !veh || !g_status.inVeh || !g_inGame.load() || g_spawnSettleActive) {
		g_status.vehTracker = TRACKER_NONE;
		g_status.vehHandle = 0;
		s_trackerScanVeh = 0;
		s_trackerRescanAtMs = 0;
		return;
	}

	uint32_t vh = HandleOf(veh);
	g_status.vehHandle = vh;

	bool needScan = (vh != s_trackerScanVeh) ||
		(s_trackerRescanAtMs != 0 && now >= s_trackerRescanAtMs) ||
		(Menu::IsOpen() && now >= s_lastTrackerScanMs && now - s_lastTrackerScanMs >= 2000);
	bool needAutoRemove = g_autoRemoveTracker.load() && g_status.vehTracker != TRACKER_NONE &&
		(vh != s_autoRemovedVh || now - s_autoRemovedMs >= 1500);
	bool needGodApply = wantVehGod && (!s_vehGodApplied || now - s_lastVehGodMs >= 1000);
	bool needGodClear = !wantVehGod && s_vehGodApplied;
	bool needHealth   = (wantVehGod || wantAutoFix) && now - s_lastVehHealthMs >= 250;
	bool needAutoFix  = wantAutoFix && now - s_lastVehAutoFixMs >= 2000;

	if (!needScan && !needAutoRemove && !needGodApply && !needGodClear && !needHealth && !needAutoFix) {
		return;
	}
	if (!SafeVehicleValid(ped, veh)) {
		g_status.vehTracker = TRACKER_NONE;
		g_status.vehHandle = 0;
		s_trackerScanVeh = 0;
		s_trackerRescanAtMs = 0;
		return;
	}

	if (needScan) {
		s_trackerScanVeh = vh;
		s_lastTrackerScanMs = now;
		s_trackerRescanAtMs = 0;
		g_status.vehTracker = DetectVehicleTracker(veh, nullptr);
		needAutoRemove = g_autoRemoveTracker.load() && g_status.vehTracker != TRACKER_NONE &&
			(vh != s_autoRemovedVh || now - s_autoRemovedMs >= 1500);
	}
	if (needAutoRemove) {
		s_autoRemovedVh = vh;
		s_autoRemovedMs = now;
		RemoveVehicleTracker(ped, veh, false);
	}

	if (needGodApply) {
		Fn<SetFlag_t>(SetEntityFlag)(veh, 0x1E2, 1);
		s_vehGodApplied = true;
		s_lastVehGodMs = now;
	} else if (needGodClear) {
		Fn<SetFlag_t>(SetEntityFlag)(veh, 0x1E2, 0);
		s_vehGodApplied = false;
	}

	if (needHealth) {
		s_lastVehHealthMs = now;
		RestoreVehiclePartsHealth(veh);
	}

	if (needAutoFix) {
		s_lastVehAutoFixMs = now;
		SafeCheatHealRepair(now);
	}
}

} // namespace Detail

const char* TrackerKindName(uint8_t kind)
{
	switch (kind) {
	case TRACKER_BASIC:    return "Basic";
	case TRACKER_ADVANCED: return "Advanced";
	case TRACKER_ALARM:    return "Alarm";
	case TRACKER_MILITARY: return "Military";
	case TRACKER_AIRCRAFT: return "Aircraft";
	default:               return "None";
	}
}

const char* TrackerKindTitle(uint8_t kind)
{
	switch (kind) {
	case TRACKER_BASIC:    return "Basic tracker";
	case TRACKER_ADVANCED: return "Advanced tracker";
	case TRACKER_ALARM:    return "Alarm tracker";
	case TRACKER_MILITARY: return "Military tracker";
	case TRACKER_AIRCRAFT: return "Aircraft tracker";
	default:               return "Vehicle tracker";
	}
}

} // namespace Engine
