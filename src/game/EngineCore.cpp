#include "game/EngineInternal.h"
#include "core/Input.h"
#include "core/Log.h"
#include "menu/Menu.h"
#include <np/np_common.h>
#include <user_service/user_service_api.h>
#include <stdio.h>
#include <string.h>

using namespace Offsets;

namespace Engine {

namespace Detail {
	uint64_t g_base = 0;
	bool g_versionOk = false;
	std::atomic<bool> g_online{false};
	std::atomic<bool> g_inGame{false};

	std::atomic<bool> g_neverWanted{false};
	std::atomic<bool> g_freezeTime{false};
	std::atomic<bool> g_timeLapse{false};
	std::atomic<bool> g_godMode{false};
	std::atomic<bool> g_noFall{false};
	std::atomic<bool> g_superJump{false};
	std::atomic<bool> g_superSprint{false};
	std::atomic<bool> g_moonGravity{false};
	std::atomic<bool> g_noClip{false};
	std::atomic<bool> g_vehGodMode{false};
	std::atomic<bool> g_vehAutoFix{false};
	std::atomic<bool> g_autoRemoveTracker{false};
	std::atomic<bool> g_hornBoost{false};
	std::atomic<bool> g_replacePrevVeh{false};
	std::atomic<int>  g_boostSpeed{25};
	std::atomic<bool> g_meteorShower{false};
	std::atomic<bool> g_blackHole{false};
	std::atomic<bool> g_weatherFix{false};
	std::atomic<int>  g_weatherSeason{0};
	std::atomic<bool> g_weatherDirty{false};

	bool g_freezeArmed = false;
	int g_frozenH = 12, g_frozenM = 0;
	int g_wantedTarget = -1;
	int g_wantedStepsLeft = 0;
	uint64_t g_wantedStepMs = 0;
	VelTracker g_pedVel = {};
	VelTracker g_vehVel = {};
	uint32_t g_lastSpawnHandle = 0;
	bool g_spawnSettleActive = false;
	SavedSpot g_savedSpot = {};
	PendingTp g_pendingTp = {};
	Status g_status = { 0, 0, 0, 0, -1, -1, -1, 0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0, 0, false, false, false };
}

using namespace Detail;

namespace {
	const char* s_reason = "not started";

	struct Action { Op op; int64_t arg; };
	const uint32_t kQueue = 32;
	Action s_queue[kQueue];
	std::atomic<uint32_t> s_head{0}, s_tail{0};

	uint8_t* s_checkedPed = nullptr;
	uint8_t* s_checkedVeh = nullptr;
	uint32_t s_lastSpawnCheckedHandle = 0;
	uint64_t s_lastSpawnCheckMs = 0;
	uint64_t s_lastNpMs = 0;
	uint64_t s_lastTimeLapseMs = 0;
	uint32_t s_rng = 0x13579BDFu;

	SpawnEvent s_spawnEv = {};
	std::atomic<uint32_t> s_spawnEvWriteSeq{0};
	uint32_t s_spawnEvReadSeq = 0;

	static const uint32_t kActionEvCap = 8;
	ActionEvent s_actionEvs[kActionEvCap] = {};
	std::atomic<uint32_t> s_actionEvHead{0};
	std::atomic<uint32_t> s_actionEvTail{0};

	// Story mode only: lock all cheats while PSN is reachable
	void CheckOnline()
	{
		SceUserServiceUserId user = -1;
		if (sceUserServiceGetInitialUser(&user) != 0) return;
		SceNpState state = SCE_NP_STATE_UNKNOWN;
		SceNpReachabilityState reach = SCE_NP_REACHABILITY_STATE_UNAVAILABLE;
		bool online = sceNpGetState(user, &state) == 0 && state == SCE_NP_STATE_SIGNED_IN &&
			sceNpGetNpReachabilityState(user, &reach) == 0 && reach == SCE_NP_REACHABILITY_STATE_REACHABLE;
		if (online != g_online.load()) Log("online: %d", online);
		g_online.store(online);
	}

	void Run(const Action& a, uint8_t* ped, uint8_t* veh, uint64_t now)
	{
		Log("op %d arg=%lld ped=%p veh=%p", (int)a.op, (long long)a.arg, ped, veh);
		switch (a.op) {
		case Op::HealRepair:
			SafeCheatHealRepair(now);
			Fn<Handle_t>(HealthRestore)(HandleOf(ped));
			if (SafeVehicleValid(ped, veh)) RestoreVehiclePartsHealth(veh);
			break;
		case Op::SetWanted: {
			int tgt = (int)a.arg;
			if (tgt < 0) tgt = 0;
			if (tgt > 6) tgt = 6;
			// Use Rockstar's native CheatWantedDown / CheatWantedUp stepper instead of raw SetPlayerWanted (0x53ACD60),
			// which can crash when tearing down active police dispatch/pursuit from PadReadStateHook.
			g_wantedTarget = tgt;
			g_wantedStepsLeft = 7;
			g_wantedStepMs = 0;
			StepWanted(ped, now);
			break;
		}
		case Op::WantedUp:
			g_wantedTarget = -1;
			g_wantedStepsLeft = 0;
			Fn<Void_t>(CheatWantedUp)();
			break;
		case Op::WantedDown:
			g_wantedTarget = -1;
			g_wantedStepsLeft = 0;
			Fn<Void_t>(CheatWantedDown)();
			break;
		case Op::NextWeather: Fn<Void_t>(CheatWeather)(); break;
		case Op::SetHour:
			Fn<SetTime_t>(ClockSetTime)((int)a.arg, 0, 0);
			g_frozenH = (int)a.arg;
			g_frozenM = 0;
			break;
		case Op::SetTime: {
			int h = (int)((a.arg >> 8) & 0xFF);
			int m = (int)(a.arg & 0xFF);
			Fn<SetTime_t>(ClockSetTime)(h, m, 0);
			g_frozenH = h;
			g_frozenM = m;
			break;
		}
		case Op::SpawnVehicle: StartSpawn((int)a.arg, now); break;
		case Op::VehFix:
			SafeRepairVehicle(ped, veh, now);
			break;
		case Op::VehBoost:
			if (SafeVehicleValid(ped, veh)) {
				float spd = (float)g_boostSpeed.load();
				float fx = *(const float*)(veh + 0x50);
				float fy = *(const float*)(veh + 0x54);
				float fz = *(const float*)(veh + 0x58);
				ApplyEntityVelocity(veh, g_vehVel.vx + fx * spd, g_vehVel.vy + fy * spd, g_vehVel.vz + fz * spd);
			}
			break;
		case Op::VehJump:
			if (SafeVehicleValid(ped, veh)) {
				ApplyEntityVelocity(veh, g_vehVel.vx, g_vehVel.vy, 14.0f);
			}
			break;
		case Op::VehStop:
			if (SafeVehicleValid(ped, veh)) {
				ApplyEntityVelocity(veh, 0.0f, 0.0f, 0.0f);
			}
			break;
		case Op::VehFlip:
			if (SafeVehicleValid(ped, veh)) FlipVehicleUpright(veh);
			break;
		case Op::VehEngineOn:
			if (SafeVehicleValid(ped, veh)) {
				PhysLock();
				Fn<SetEngine_t>(SetVehicleEngineOn)(veh, true, true, false, -1.0f);
				PhysUnlock();
			}
			break;
		case Op::VehEngineOff:
			if (SafeVehicleValid(ped, veh)) {
				PhysLock();
				Fn<SetEngine_t>(SetVehicleEngineOn)(veh, false, true, true, -1.0f);
				PhysUnlock();
			}
			break;
		case Op::VehRemoveTracker:
			RemoveVehicleTracker(ped, veh, true);
			break;
		case Op::TeleportFwd5: {
			uint8_t* tgt = ActiveTeleportTarget(ped, veh);
			float x, y, z;
			GetEntityWorldPos(tgt, &x, &y, &z);
			float fx = *(const float*)(tgt + 0x50);
			float fy = *(const float*)(tgt + 0x54);
			float fz = *(const float*)(tgt + 0x58);
			TeleportEntity(tgt, x + fx * 5.0f, y + fy * 5.0f, z + fz * 5.0f);
			break;
		}
		case Op::TeleportUp50: {
			uint8_t* tgt = ActiveTeleportTarget(ped, veh);
			if (tgt == ped) GrantFallProtection(ped, now, 8000);
			float x, y, z;
			GetEntityWorldPos(tgt, &x, &y, &z);
			TeleportEntity(tgt, x, y, z + 50.0f);
			break;
		}
		case Op::TeleportNearestVeh: {
			VehEntry entries[32];
			int cnt = CollectNearbyVehicles(ped, veh, 180.0f * 180.0f, entries, 32);
			uint8_t* best = nullptr;
			float bestD = 1e30f;
			for (int i = 0; i < cnt; i++) {
				if (entries[i].distSq < bestD) {
					bestD = entries[i].distSq;
					best = entries[i].ent;
				}
			}
			if (best) {
				float vx, vy, vz;
				GetEntityWorldPos(best, &vx, &vy, &vz);
				GrantFallProtection(ped, now, 4000);
				TeleportEntity(ped, vx, vy, vz + 1.8f);
			}
			break;
		}
		case Op::TeleportLastSpawn: {
			uint8_t* target = g_lastSpawnHandle ? ResolveEntityHandle(g_lastSpawnHandle) : nullptr;
			if (target) {
				float vx, vy, vz;
				GetEntityWorldPos(target, &vx, &vy, &vz);
				GrantFallProtection(ped, now, 4000);
				TeleportEntity(ped, vx, vy, vz + 1.8f);
			}
			break;
		}
		case Op::TeleportCoords: {
			uint8_t* tgt = ActiveTeleportTarget(ped, veh);
			if (tgt == ped) GrantFallProtection(ped, now, 4000);
			TeleportEntity(tgt, g_pendingTp.x, g_pendingTp.y, g_pendingTp.z);
			break;
		}
		case Op::SaveSpot: {
			uint8_t* tgt = ActiveTeleportTarget(ped, veh);
			GetEntityWorldPos(tgt, &g_savedSpot.x, &g_savedSpot.y, &g_savedSpot.z);
			g_savedSpot.valid = true;
			Log("saved spot: %.1f %.1f %.1f", (double)g_savedSpot.x, (double)g_savedSpot.y, (double)g_savedSpot.z);
			break;
		}
		case Op::TeleportSavedSpot:
			if (g_savedSpot.valid) {
				uint8_t* tgt = ActiveTeleportTarget(ped, veh);
				if (tgt == ped) GrantFallProtection(ped, now, 4000);
				TeleportEntity(tgt, g_savedSpot.x, g_savedSpot.y, g_savedSpot.z);
			}
			break;
		case Op::ExplodeAhead: {
			float x, y, z;
			GetEntityWorldPos(ped, &x, &y, &z);
			float fx = *(const float*)(ped + 0x50);
			float fy = *(const float*)(ped + 0x54);
			SpawnExplosion((int)a.arg, x + fx * 10.0f, y + fy * 10.0f, z + 0.5f);
			break;
		}
		case Op::ExplodeNearbyVehs: {
			VehEntry entries[16];
			int cnt = CollectNearbyVehicles(ped, veh, 55.0f * 55.0f, entries, 16);
			int limit = cnt > 10 ? 10 : cnt;
			for (int i = 0; i < limit; i++) {
				float vx, vy, vz;
				GetEntityWorldPos(entries[i].ent, &vx, &vy, &vz);
				SpawnExplosion(0, vx, vy, vz + 0.5f);
			}
			break;
		}
		case Op::VehShockwave: {
			uint8_t* refEnt = ActiveTeleportTarget(ped, veh);
			float px, py, pz;
			GetEntityWorldPos(refEnt, &px, &py, &pz);
			VehEntry entries[24];
			int cnt = CollectNearbyVehicles(refEnt, veh, 55.0f * 55.0f, entries, 24);
			for (int i = 0; i < cnt; i++) {
				float vx, vy, vz;
				GetEntityWorldPos(entries[i].ent, &vx, &vy, &vz);
				float dx = vx - px, dy = vy - py;
				float d = FastSqrt(dx * dx + dy * dy);
				float nx = (d > 0.5f) ? (dx / d) : 1.0f;
				float ny = (d > 0.5f) ? (dy / d) : 0.0f;
				float falloff = 1.0f - (d / 60.0f);
				if (falloff < 0.35f) falloff = 0.35f;
				float push = 24.0f + 22.0f * falloff;
				float lift = 15.0f + 12.0f * falloff;
				ApplyEntityVelocity(entries[i].ent, nx * push, ny * push, lift);
			}
			char sub[48];
			if (cnt > 0) snprintf(sub, sizeof(sub), "Launched %d nearby vehicle%s", cnt, cnt == 1 ? "" : "s");
			else snprintf(sub, sizeof(sub), "No vehicles within 55 m");
			PublishActionEvent("Vehicle shockwave", sub, Menu::ICON_SHOCKWAVE);
			break;
		}
		case Op::SpawnClone:
			SpawnPlayerClone(ped);
			break;
		case Op::MaxAllMoney:
			ApplyAllMoneyAction(ped, false);
			break;
		case Op::ResetAllMoney:
			ApplyAllMoneyAction(ped, true);
			break;
		case Op::MaxStats:
			ApplyMaxStats();
			break;
		case Op::ApplySeason: {
			int sel = (int)a.arg;
			if (sel >= 1 && sel <= 4) ApplyManualSeason(sel, true);
			else RequestAutoSeasonSync();
			break;
		}
		case Op::UnlockWeatherPin:
			UnlockWeatherPinNow();
			break;
		case Op::SetWaypoint:
			ApplyQueuedWaypoint(ped, veh);
			break;
		case Op::ClearWaypoint:
			ApplyClearWaypoint();
			break;
		}
		Log("op %d ok", (int)a.op);
	}
}

namespace Detail {
	uint32_t NextRand()
	{
		s_rng = s_rng * 1664525u + 1013904223u;
		return s_rng;
	}

	float FastSqrt(float x)
	{
		if (x <= 0.0f) return 0.0f;
		return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
	}

	bool Readable(uint64_t addr, uint64_t len)
	{
		SceKernelVirtualQueryInfo info;
		memset(&info, 0, sizeof(info));
		if (sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) < 0) return false;
		return (info.isCommitted || info.isDirectMemory || info.isMapped) &&
			(info.protection & SCE_KERNEL_PROT_CPU_READ) &&
			(uint64_t)info.start <= addr && (uint64_t)info.end >= addr + len;
	}

	bool WritablePtr(uint64_t addr, uint64_t len)
	{
		SceKernelVirtualQueryInfo info;
		memset(&info, 0, sizeof(info));
		if (sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) < 0) return false;
		return (info.isCommitted || info.isDirectMemory || info.isMapped) &&
			(info.protection & SCE_KERNEL_PROT_CPU_WRITE) &&
			(uint64_t)info.start <= addr && (uint64_t)info.end >= addr + len;
	}

	void PublishActionEvent(const char* title, const char* sub, uint8_t icon, bool isError)
	{
		uint32_t h = s_actionEvHead.load();
		if (h - s_actionEvTail.load() >= kActionEvCap) return;
		ActionEvent& ev = s_actionEvs[h % kActionEvCap];
		snprintf(ev.title, sizeof(ev.title), "%s", title ? title : "");
		snprintf(ev.sub, sizeof(ev.sub), "%s", sub ? sub : "");
		ev.icon = icon;
		ev.isError = isError;
		s_actionEvHead.store(h + 1u);
	}

	void PublishSpawnEvent(const char* name, bool ok, bool replaced, int modelIndex)
	{
		snprintf(s_spawnEv.name, sizeof(s_spawnEv.name), "%s", name ? name : "Vehicle");
		s_spawnEv.ok = ok;
		s_spawnEv.replaced = replaced;
		s_spawnEv.modelIndex = modelIndex;
		s_spawnEvWriteSeq.store(s_spawnEvWriteSeq.load() + 1u);
	}
}

bool Init(uint64_t base, uint64_t end)
{
	g_base = base;
	if (end <= base || (end - base) < MinImageSize) {
		s_reason = "unsupported game version";
		Log("image size 0x%llx, expected >= 0x%llx", (unsigned long long)(end - base), (unsigned long long)MinImageSize);
		return false;
	}
	uint64_t table = base + CheatTable;
	if (!Readable(table, 16 * 8)) { s_reason = "unsupported game version"; return false; }
	const uint64_t* t = (const uint64_t*)table;
	if (t[2] != base + CheatHealRepair || t[3] != base + CheatWantedUp ||
		t[4] != base + CheatWantedDown || t[6] != base + CheatWeather) {
		s_reason = "unsupported game version";
		Log("cheat table mismatch");
		return false;
	}
	CheckOnline();
	g_versionOk = true;
	s_reason = nullptr;
	return true;
}

bool Ready()        { return g_versionOk && !g_online.load(); }
bool InGame()       { return Ready() && g_inGame.load(); }
bool HasSavedSpot() { return g_savedSpot.valid; }

const char* LockReason()
{
	if (!g_versionOk) return s_reason;
	if (g_online.load()) return "online";
	return nullptr;
}

void Queue(Op op, int64_t arg)
{
	if (!Ready()) return;
	uint32_t h = s_head.load();
	if (h - s_tail.load() >= kQueue) return;
	s_queue[h % kQueue] = { op, arg };
	s_head.store(h + 1);
}

void QueueTeleport(float x, float y, float z)
{
	g_pendingTp = { x, y, z };
	Queue(Op::TeleportCoords);
}

void SetNeverWanted(bool on)    { g_neverWanted.store(on); }
void SetTimeLapse(bool on)      { g_timeLapse.store(on); }
void SetGodMode(bool on)        { g_godMode.store(on); }
void SetNoFall(bool on)         { g_noFall.store(on); }
void SetSuperJump(bool on)      { g_superJump.store(on); }
void SetSuperSprint(bool on)    { g_superSprint.store(on); }
void SetMoonGravity(bool on)    { g_moonGravity.store(on); }
void SetNoClip(bool on)         { g_noClip.store(on); if (!on) Input::BlockNoClip(false); }
void SetVehGodMode(bool on)     { g_vehGodMode.store(on); }
void SetVehAutoFix(bool on)     { g_vehAutoFix.store(on); }
void SetAutoRemoveTracker(bool on) { g_autoRemoveTracker.store(on); }
void SetHornBoost(bool on)      { g_hornBoost.store(on); }
void SetReplacePrevVeh(bool on) { g_replacePrevVeh.store(on); }
void SetBoostSpeed(int speedMs) { g_boostSpeed.store(speedMs < 5 ? 5 : speedMs); }
void SetMeteorShower(bool on)   { g_meteorShower.store(on); }
void SetBlackHole(bool on)      { g_blackHole.store(on); }

void SetWeatherFix(bool on)
{
	g_weatherFix.store(on);
	if (on) g_weatherDirty.store(true);
}

void SetWeatherSeason(int season)
{
	if (season < 0 || season > 4) season = 0;
	g_weatherSeason.store(season);
	g_weatherDirty.store(true);
}

void SetFreezeTime(bool on)
{
	g_freezeArmed = false;
	g_freezeTime.store(on);
}

bool PollSpawnEvent(SpawnEvent* out)
{
	uint32_t w = s_spawnEvWriteSeq.load();
	if (w == s_spawnEvReadSeq) return false;
	s_spawnEvReadSeq = w;
	if (out) *out = s_spawnEv;
	return true;
}

bool PollActionEvent(ActionEvent* out)
{
	uint32_t t = s_actionEvTail.load();
	if (t == s_actionEvHead.load()) return false;
	if (out) *out = s_actionEvs[t % kActionEvCap];
	s_actionEvTail.store(t + 1u);
	return true;
}

void GameTick()
{
	if (!g_versionOk) return;
	uint64_t now = NowMs();
	if (now - s_lastNpMs > 5000) { s_lastNpMs = now; CheckOnline(); }
	if (g_online.load()) {
		s_tail.store(s_head.load());
		g_inGame.store(false);
		Input::BlockNoClip(false);
		return;
	}

	uint8_t* ped = PlayerPed();
	if (ped != s_checkedPed) {
		if (ped && (((uint64_t)ped < 0x100000ull) || !Readable((uint64_t)ped, 0xA0))) ped = nullptr;
		s_checkedPed = ped;
	}
	uint8_t* veh = PlayerVeh();
	if (veh != s_checkedVeh) {
		if (veh && (((uint64_t)veh < 0x100000ull) || !Readable((uint64_t)veh, 0xA0))) veh = nullptr;
		s_checkedVeh = veh;
	}
	bool inGameplay = (ped != nullptr) && (*(const volatile uint32_t*)(g_base + GameStateFlags) == 0x30003u);
	g_inGame.store(inGameplay);
	int* clock = (int*)(g_base + GameClock);
	g_status.ped = (uint64_t)ped;
	g_status.veh = (uint64_t)veh;
	g_status.handle = ped ? HandleOf(ped) : 0;
	g_status.wanted = ReadWanted(ped);
	g_status.hour = clock[4];
	g_status.minute = clock[5];

	if (!ped) {
		Input::BlockNoClip(false);
		return;
	}

	UpdateVel(&g_pedVel, ped, now);
	UpdateVel(&g_vehVel, veh, now);

	float wx = 0, wy = 0, wz = 0;
	bool inVeh = (veh != nullptr) && (DistSqBetween(ped, veh) < 9.0f);
	GetEntityWorldPos(inVeh ? veh : ped, &wx, &wy, &wz);
	g_status.posX = (int)wx;
	g_status.posY = (int)wy;
	g_status.posZ = (int)wz;
	g_status.posXf = wx;
	g_status.posYf = wy;
	g_status.posZf = wz;
	g_status.inVeh = inVeh;
	if (g_lastSpawnHandle == 0) {
		g_status.hasLastSpawn = false;
		s_lastSpawnCheckedHandle = 0;
	} else if (g_lastSpawnHandle != s_lastSpawnCheckedHandle || now - s_lastSpawnCheckMs >= 1000) {
		s_lastSpawnCheckedHandle = g_lastSpawnHandle;
		s_lastSpawnCheckMs = now;
		g_status.hasLastSpawn = (ResolveEntityHandle(g_lastSpawnHandle) != nullptr);
	}
	g_status.speedKmh = (int)ApproxSpeedKmh(inVeh ? g_vehVel : g_pedVel);

	while (s_tail.load() != s_head.load()) {
		uint32_t t = s_tail.load();
		Run(s_queue[t % kQueue], ped, veh, now);
		s_tail.store(t + 1);
	}

	TickGodMode(ped, now);
	TickVehicleCheats(ped, veh, now);
	TickNoClip(ped, veh, now);
	TickMovementAndFall(ped, veh, now);
	TickChaos(ped, veh, now);
	TickWeather(now);
	TickNav(ped, veh, now);
	StepWanted(ped, now);

	StepSpawn(ped, veh, now);
	StepSpawnSettle(now);

	if (g_freezeTime.load()) {
		if (!g_freezeArmed) { g_frozenH = clock[4]; g_frozenM = clock[5]; g_freezeArmed = true; }
		Fn<SetTime_t>(ClockSetTime)(g_frozenH, g_frozenM, 0);
	} else if (g_timeLapse.load() && now - s_lastTimeLapseMs >= 45) {
		s_lastTimeLapseMs = now;
		int h = clock[4], m = clock[5] + 2;
		if (m >= 60) { m -= 60; h = (h + 1) % 24; }
		Fn<SetTime_t>(ClockSetTime)(h, m, 0);
	}
}

Status GetStatus() { return g_status; }

} // namespace Engine
