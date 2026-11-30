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
	UnlockWeatherPin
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
	int speedKmh;
	uint8_t vehTracker;
	bool inVeh;
	bool hasLastSpawn;
};
Status GetStatus();

}
