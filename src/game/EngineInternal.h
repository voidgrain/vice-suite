#pragma once
#include "game/Engine.h"
#include "game/Offsets.h"
#include "core/Runtime.h"
#include <kernel.h>
#include <atomic>
#include <stdint.h>
#include <stddef.h>
#include <xmmintrin.h>

namespace Engine {
namespace Detail {

typedef void     (*Void_t)();
typedef void     (*LockFn_t)(void*);
typedef void     (*SetTime_t)(int, int, int);
typedef void     (*Spawn_t)(uint64_t);
typedef uint8_t* (*GetComp_t)(uint32_t);
typedef uint8_t* (*GetPhys_t)(uint32_t);
typedef void     (*Handle_t)(uint32_t);
typedef void     (*Object_t)(uint8_t*);
typedef void     (*SetFlag_t)(uint8_t*, uint32_t, int);
typedef void     (*SetSubVel_t)(uint8_t*, __m128);
typedef void     (*ColliderSetVel_t)(uint8_t*, __m128);
typedef void     (*SetEngine_t)(uint8_t*, bool, bool, bool, float);
typedef void     (*RemoveCustomItem_t)(uint8_t*, uint32_t, int);
typedef void     (*SetXform_t)(uint8_t*, const void*, int, int, int);
typedef void     (*StreamRequest_t)(uint16_t*, uint32_t*, void*, int, int, int, int, void*);
typedef bool     (*StreamReady_t)(uint16_t*);
typedef void     (*StreamRelease_t)(uint16_t*);
typedef void     (*ExplodeFn_t)(void*, int, int);
typedef void     (*ExplodeRel_t)(void*, void**);
struct CloneArg { uint64_t zeroBuf, vtblA, vtblB, vtblA2; };
typedef uint32_t (*SpawnClone_t)(uint8_t*, int, int, int, int, int, CloneArg, CloneArg);
typedef void     (*SetStat_t)(void*, int);
typedef uint8_t* (*GetPtrNoArg_t)();
typedef int      (*GetIntNoArg_t)();
typedef float    (*GetCrimMax_t)(uint32_t, float);
typedef void     (*CallArgPtr_t)(void*);
typedef int64_t  (*GetInvCount_t)(uint8_t*, uint32_t, uint32_t);
typedef bool     (*UpdateInvStack_t)(uint8_t*, uint8_t*, uint32_t*, uint8_t*, void*);

struct VelTracker {
	uint8_t* ent;
	float x, y, z;
	float vx, vy, vz;
	uint64_t tsMs;
};

struct VehEntry {
	uint8_t* ent;
	float distSq;
};

struct SavedSpot {
	bool valid;
	float x, y, z;
};

struct PendingTp {
	float x, y, z;
};

// Core shared engine state (defined in EngineCore.cpp)
extern uint64_t g_base;
extern bool g_versionOk;
extern std::atomic<bool> g_online;
extern std::atomic<bool> g_inGame;

extern std::atomic<bool> g_neverWanted;
extern std::atomic<bool> g_freezeTime;
extern std::atomic<bool> g_timeLapse;
extern std::atomic<bool> g_godMode;
extern std::atomic<bool> g_noFall;
extern std::atomic<bool> g_superJump;
extern std::atomic<bool> g_superSprint;
extern std::atomic<bool> g_moonGravity;
extern std::atomic<bool> g_noClip;
extern std::atomic<bool> g_vehGodMode;
extern std::atomic<bool> g_vehAutoFix;
extern std::atomic<bool> g_autoRemoveTracker;
extern std::atomic<bool> g_hornBoost;
extern std::atomic<bool> g_replacePrevVeh;
extern std::atomic<int>  g_boostSpeed;
extern std::atomic<bool> g_meteorShower;
extern std::atomic<bool> g_blackHole;
extern std::atomic<bool> g_weatherFix;
extern std::atomic<int>  g_weatherSeason;
extern std::atomic<bool> g_weatherDirty;

extern bool g_freezeArmed;
extern int g_frozenH, g_frozenM;
extern int g_wantedTarget;
extern int g_wantedStepsLeft;
extern uint64_t g_wantedStepMs;
extern VelTracker g_pedVel;
extern VelTracker g_vehVel;
extern uint32_t g_lastSpawnHandle;
extern bool g_spawnSettleActive;
extern SavedSpot g_savedSpot;
extern PendingTp g_pendingTp;
extern Status g_status;

template <typename T> inline T Fn(uint64_t offset) { return (T)(g_base + offset); }
template <typename T> inline T& Var(uint64_t offset) { return *(T*)(g_base + offset); }
inline uint64_t NowMs() { return sceKernelGetProcessTime() / 1000; }
inline uint8_t* PlayerPed() { return *(uint8_t* volatile*)(g_base + Offsets::LocalPlayerPed); }
inline uint8_t* PlayerVeh() { return *(uint8_t* volatile*)(g_base + Offsets::LocalPlayerVeh); }
inline uint32_t HandleOf(uint8_t* ent) { return *(uint32_t*)(ent + 0x9C); }
inline void PhysLock()   { Fn<LockFn_t>(Offsets::PhysicsLock)((void*)(g_base + Offsets::PhysicsLockSingleton)); }
inline void PhysUnlock() { Fn<LockFn_t>(Offsets::PhysicsUnlock)((void*)(g_base + Offsets::PhysicsLockSingleton)); }

// Core helpers (EngineCore.cpp)
uint32_t NextRand();
float FastSqrt(float x);
bool Readable(uint64_t addr, uint64_t len);
bool WritablePtr(uint64_t addr, uint64_t len);
void PublishActionEvent(const char* title, const char* sub, uint8_t icon, bool isError = false);
void PublishSpawnEvent(const char* name, bool ok, bool replaced, int modelIndex);

// Player, entity kinematics, wanted, cash, stats, chaos (EnginePlayer.cpp)
void GetEntityWorldPos(const uint8_t* ent, float* ox, float* oy, float* oz);
float DistSqBetween(const uint8_t* a, const uint8_t* b);
void UpdateVel(VelTracker* vt, uint8_t* ent, uint64_t now);
float ApproxSpeedKmh(const VelTracker& vt);
void ApplyEntityVelocity(uint8_t* ent, float vx, float vy, float vz);
void ApplyEntityXform(uint8_t* ent, uint8_t* xform, float wx, float wy, float wz);
void TeleportEntity(uint8_t* ent, float wx, float wy, float wz);
uint8_t* ActiveTeleportTarget(uint8_t* ped, uint8_t* veh);
uint8_t* ResolveEntityHandle(uint32_t handle);
bool HasPhysicsCollider(uint32_t handle);
void GrantFallProtection(uint8_t* ped, uint64_t now, uint64_t ms);
void SpawnExplosion(int type, float x, float y, float z);
int ReadWanted(uint8_t* ped);
void StepWanted(uint8_t* ped, uint64_t now);
void ApplyAllMoneyAction(uint8_t* ped, bool resetZero);
void ApplyMaxStats();
void SpawnPlayerClone(uint8_t* ped);
void TickGodMode(uint8_t* ped, uint64_t now);
void TickNoClip(uint8_t* ped, uint8_t* veh, uint64_t now);
void TickMovementAndFall(uint8_t* ped, uint8_t* veh, uint64_t now);
void TickChaos(uint8_t* ped, uint8_t* veh, uint64_t now);

// Vehicle streaming spawner, repair, physics & cheats (EngineVehicle.cpp)
bool SafeVehicleValid(uint8_t* ped, uint8_t* veh);
bool IsVehicleDamaged(uint8_t* veh);
void SafeCheatHealRepair(uint64_t now);
void RestoreVehiclePartsHealth(uint8_t* veh);
void SafeRepairVehicle(uint8_t* ped, uint8_t* veh, uint64_t now);
uint8_t DetectVehicleTracker(uint8_t* veh, uint32_t* outHash = nullptr);
void RemoveVehicleTracker(uint8_t* ped, uint8_t* veh, bool manualTrigger);
void FlipVehicleUpright(uint8_t* veh);
int CollectNearbyVehicles(uint8_t* refEnt, uint8_t* skipVeh, float maxDistSq, VehEntry* out, int capOut);
void StartSpawn(int index, uint64_t now);
void StepSpawn(uint8_t* ped, uint8_t* veh, uint64_t now);
void StepSpawnSettle(uint64_t now);
void TickVehicleCheats(uint8_t* ped, uint8_t* veh, uint64_t now);

// World weather & season sync (EngineWorld.cpp)
void ApplyManualSeason(int choice, bool immediateTrigger);
void UnlockWeatherPinNow();
void RequestAutoSeasonSync();
void TickWeather(uint64_t now);

// Quick GPS navigation & blip scanner (EngineNav.cpp)
void ApplyQueuedWaypoint(uint8_t* ped, uint8_t* veh);
void ApplyClearWaypoint();
void TickNav(uint8_t* ped, uint8_t* veh, uint64_t now);

} // namespace Detail
} // namespace Engine
