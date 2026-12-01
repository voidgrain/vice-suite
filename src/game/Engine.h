#pragma once
#include <stdint.h>

// Game calls. Menu code only queues work; GameTick (on the game's own thread) runs it.

namespace Engine {

enum class Op {
	HealRepair,
	SetWanted,
	WantedUp,
	WantedDown,
	NextWeather,
	SetHour,
	SetTime,
	SpawnVehicle,
	VehFix,
	VehBoost,
	VehJump,
	VehStop,
	VehFlip,
	VehEngineOn,
	VehEngineOff,
	VehRemoveTracker,
	TeleportFwd5,
	TeleportUp50,
	TeleportNearestVeh,
	TeleportLastSpawn,
	TeleportCoords,
	SaveSpot,
	TeleportSavedSpot,
	ExplodeAhead,
	ExplodeNearbyVehs,
	VehShockwave,
	SpawnClone,
	MaxAllMoney,
	ResetAllMoney,
	MaxStats,
	ApplySeason,
	UnlockWeatherPin,
	SetWaypoint,
	ClearWaypoint
};

bool Init(uint64_t base, uint64_t end);
bool Ready();
bool InGame();
const char* LockReason();
bool HasSavedSpot();

void Queue(Op op, int64_t arg = 0);
void QueueTeleport(float x, float y, float z);
void GameTick();

void SetNeverWanted(bool on);
void SetFreezeTime(bool on);
void SetTimeLapse(bool on);
void SetGodMode(bool on);
void SetNoFall(bool on);
void SetSuperJump(bool on);
void SetSuperSprint(bool on);
void SetMoonGravity(bool on);
void SetNoClip(bool on);
void SetVehGodMode(bool on);
void SetVehAutoFix(bool on);
void SetAutoRemoveTracker(bool on);
void SetHornBoost(bool on);
void SetReplacePrevVeh(bool on);
void SetBoostSpeed(int speedMs);
void SetMeteorShower(bool on);
void SetBlackHole(bool on);
void SetWeatherFix(bool on);
void SetWeatherSeason(int season); // 0=Auto, 1=Winter, 2=Spring, 3=Summer, 4=Autumn

// .text code-patch toggles (return false on byte-mismatch conflict or patch failure)
bool SetInfAmmo(bool on);
bool SetNoMoneyDecrease(bool on);
bool SetInfStamina(bool on);
bool SetNoVignette(bool on);
bool SetNoDof(bool on);
bool SetNoLensFlare(bool on);
bool SetNoMotionBlur(bool on);
bool SetCloseGameFix(bool on);

struct SpawnEvent {
	bool ok;
	bool replaced;
	int modelIndex;
	char name[48];
};
bool PollSpawnEvent(SpawnEvent* out);

struct ActionEvent {
	char title[44];
	char sub[64];
	uint8_t icon;
	bool isError;
};
bool PollActionEvent(ActionEvent* out);

enum TrackerKind : uint8_t {
	TRACKER_NONE     = 0,
	TRACKER_BASIC    = 1,
	TRACKER_ADVANCED = 2,
	TRACKER_ALARM    = 3,
	TRACKER_MILITARY = 4,
	TRACKER_AIRCRAFT = 5
};

const char* TrackerKindName(uint8_t kind);
const char* TrackerKindTitle(uint8_t kind);

struct Status {
	uint64_t ped;
	uint64_t veh;
	uint32_t handle;
	uint32_t vehHandle;
	int wanted;
	int hour, minute;
	int posX, posY, posZ;
	float posXf, posYf, posZf;
	float headingDeg;
	int speedKmh;
	uint8_t vehTracker;
	bool inVeh;
	bool vehDamaged;
	bool hasLastSpawn;
};
Status GetStatus();

// Quick GPS navigation types & API
enum NavGroup : uint8_t {
	NAV_GRP_STORY    = 0,
	NAV_GRP_SERVICES = 1,
	NAV_GRP_SHOPS    = 2,
	NAV_GRP_TRANSIT  = 3,
	NAV_GRP_SAVED    = 4,
	NAV_GRP_COUNT    = 5
};

enum NavCat : uint8_t {
	NAV_CAT_MISSION   = 0,
	NAV_CAT_MODSHOP   = 1,
	NAV_CAT_SAFEHOUSE = 2,
	NAV_CAT_AMMU      = 3,
	NAV_CAT_STORE     = 4,
	NAV_CAT_VEHICLE   = 5,
	NAV_CAT_CLOTHING  = 6,
	NAV_CAT_GAS       = 7,
	NAV_CAT_BARBER    = 8,
	NAV_CAT_HOSPITAL  = 9,
	NAV_CAT_CLUB      = 10,
	NAV_CAT_RACE      = 11,
	NAV_CAT_HELIPAD   = 12,
	NAV_CAT_MARINA    = 13,
	NAV_CAT_SAVED     = 14,
	NAV_CAT_COUNT     = 15
};

constexpr int kNavMaxSpotsPerCat = 6;

struct NavSpot {
	char name[40];
	char place[32];
	float x, y, z;
	float distM;
	int16_t relDeg;    // -180..+180 relative to player's live nose heading
	uint16_t etaSec;
	uint8_t cat;
	bool valid;
};

struct NavCatState {
	uint8_t cat;
	uint8_t group;
	uint8_t icon;
	uint8_t accentRgb[3];
	char label[20];
	int spotCount;
	NavSpot spots[kNavMaxSpotsPerCat];
};

struct ActiveRoute {
	bool active;
	bool nativeLinked;
	uint8_t cat;
	uint8_t icon;
	uint8_t accentRgb[3];
	char name[40];
	char place[32];
	float x, y, z;
	float startDistM;
	float curDistM;
	int16_t relDeg;
	uint16_t etaSec;
};

struct NavSnapshot {
	float headingDeg;
	int catCount;
	NavCatState cats[NAV_CAT_COUNT];
	ActiveRoute route;
	bool nativeBlipsReady;
	bool nativeWaypointReady;
	uint32_t rev;
};

const char* NavGroupName(uint8_t group);
void QueueWaypoint(float x, float y, float z, uint8_t cat, uint8_t icon,
	const uint8_t accentRgb[3], const char* name, const char* place);
void QueueClearWaypoint();
void GetNavSnapshot(NavSnapshot* out);
bool PollArrivalEvent(char* outName, int outCap);

}
