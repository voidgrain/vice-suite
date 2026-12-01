#pragma once
#include "menu/Features.h"
#include "menu/Menu.h"
#include "game/Engine.h"
#include "game/VehicleCatalog.h"
#include "core/PinStore.h"
#include <kernel.h>
#include <stdint.h>

namespace Features {
namespace Detail {

struct State {
	bool godMode;
	bool noFall;
	bool superJump;
	bool superSprint;
	bool infStamina;
	bool moonGravity;
	bool noClip;
	bool noMoneyDec;
	bool neverWanted;
	bool infAmmo;
	bool vehGodMode;
	bool vehAutoFix;
	bool autoRemoveTracker;
	bool hornBoost;
	bool replacePrevVeh;
	bool closeOnSpawn;
	bool meteorShower;
	bool blackHole;
	bool freezeTime;
	bool timeLapse;
	bool weatherFix;
	bool noVignette;
	bool noDof;
	bool noLensFlare;
	bool noMotionBlur;
	bool closeFix;
	bool autoRestore;
	bool quickGpsCap;

	int wanted;
	int hour;
	int timePreset;
	int weatherSeason;
	int boostSpeed;
	int speedoMode;
	int panelOpacity;
	int soundVol;
	int explodeType;
	int selectedCat;
	int restoredToastCount;
	uint64_t wantedHoldUntilMs;
	uint64_t hourHoldUntilMs;

	static const int kRecentLimit = 10;
	int recents[kRecentLimit];
	int recentCount;
};

extern State g_st;
extern const uint8_t kCatIcons[VehicleCatalog::kCategoryCount];

inline uint64_t NowMs() { return sceKernelGetProcessTime() / 1000; }
inline bool Off() { return !Engine::Ready(); }

float FastSqrt(float x);
bool StrEqCI(const char* a, const char* b);
void SyncSavedCheats();
int CountActiveVisuals();
int CountActiveCheats();
int DisableAllActiveCheats();
bool ApplyPatchToggle(bool* flag, bool (*fn)(bool), uint8_t icon);
bool RenderCheatByKey(const char* key);

// Domain cheat-key dispatchers
bool RenderPlayerChaosCheat(const char* key);
bool RenderVehicleCheat(const char* key);
bool RenderWorldVisualCheat(const char* key);

// Vehicle helpers
int CountPinnedVehicles();
int FindVehicle(const char* name);
uint8_t IconForModel(int modelIndex);
void RequestVehicle(int model);

// Tab page entrypoints
void PinnedPage();
void PlayerPage();
void VehicleSpawnerPage();
void VehicleCheatsPage();
void WorldPage();
void ChaosPage();
void SettingsPage();

} // namespace Detail
} // namespace Features
