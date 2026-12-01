#pragma once
#include <stdint.h>

namespace PinStore {

const int kMaxPins = 16;
const int kMaxFavVehicles = 16;
const int kMaxSavedLocs = 5;
const int kPinKeyLen = 40;
const int kVehNameLen = 32;

struct SavedLocation {
	bool valid;
	float x, y, z;
};

void Load();
void Save();

int PinCount();
const char* PinKey(int index);
bool IsPinned(const char* key);
bool TogglePin(const char* key);
void ClearPins();

int FavVehicleCount();
const char* FavVehicleName(int index);
bool IsFavVehicle(const char* name);
bool ToggleFavVehicle(const char* name);

int GetOpacity();
void SetOpacity(int pct);

int GetSoundVol();
void SetSoundVol(int pct);

int GetSpeedoMode(); // 0=Off, 1=km/h, 2=mph
void SetSpeedoMode(int mode);

enum CheatBit : uint32_t {
	CHEAT_GOD_MODE         = 1u << 0,
	CHEAT_NO_FALL          = 1u << 1,
	CHEAT_SUPER_JUMP       = 1u << 2,
	CHEAT_SUPER_SPRINT     = 1u << 3,
	CHEAT_INF_STAMINA      = 1u << 4,
	CHEAT_MOON_GRAVITY     = 1u << 5,
	CHEAT_NO_MONEY_DEC     = 1u << 6,
	CHEAT_NEVER_WANTED     = 1u << 7,
	CHEAT_INF_AMMO         = 1u << 8,
	CHEAT_VEH_GOD          = 1u << 9,
	CHEAT_VEH_AUTO_FIX     = 1u << 10,
	CHEAT_HORN_BOOST       = 1u << 11,
	CHEAT_FREEZE_TIME      = 1u << 12,
	CHEAT_TIME_LAPSE       = 1u << 13,
	CHEAT_WEATHER_FIX      = 1u << 14,
	CHEAT_NO_VIGNETTE      = 1u << 15,
	CHEAT_NO_DOF           = 1u << 16,
	CHEAT_NO_LENS_FLARE    = 1u << 17,
	CHEAT_NO_MOTION_BLUR   = 1u << 18,
	CHEAT_CLOSE_FIX        = 1u << 19,
	CHEAT_AUTO_NO_TRACKER  = 1u << 20
};

bool GetSavedLocation(int slot, SavedLocation* out);
void SetSavedLocation(int slot, float x, float y, float z);
void ClearSavedLocation(int slot);
int SavedLocationCount();

bool GetAutoRestore();
void SetAutoRestore(bool on);
uint32_t GetSavedCheats();
void SetSavedCheats(uint32_t mask);
int GetWeatherSeason(); // 0=Auto, 1=Winter, 2=Spring, 3=Summer, 4=Autumn
void SetWeatherSeason(int season);
bool GetCloseOnSpawn();
void SetCloseOnSpawn(bool on);
bool GetQuickGpsCap();
void SetQuickGpsCap(bool on);

}
