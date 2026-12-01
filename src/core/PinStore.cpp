#include "PinStore.h"
#include "Log.h"
#include <kernel.h>
#include <stdio.h>
#include <string.h>

namespace PinStore {

namespace {
	const char* kDirPath = "/data/ViceSuite";
	const char* kFilePath = "/data/ViceSuite/prefs.bin";
	const uint32_t kMagic = 0x56494D45u; // "VIME"
	const uint16_t kVersion = 3;

	struct SavedLocBin {
		uint8_t valid;
		uint8_t pad[3];
		float x, y, z;
	};

	struct PersistDataV1 {
		uint32_t magic;
		uint16_t version;
		uint8_t reserved0;
		uint8_t pinCount;
		char pins[kMaxPins][kPinKeyLen];
		uint8_t favCount;
		uint8_t opacity;
		uint8_t soundEnc;
		uint8_t pad;
		char favs[kMaxFavVehicles][kVehNameLen];
		uint32_t checksum;
	};

	struct PersistDataV2 {
		uint32_t magic;
		uint16_t version;
		uint8_t reserved0;
		uint8_t pinCount;
		char pins[kMaxPins][kPinKeyLen];
		uint8_t favCount;
		uint8_t opacity;
		uint8_t soundEnc;
		uint8_t speedoMode;
		char favs[kMaxFavVehicles][kVehNameLen];
		SavedLocBin locs[kMaxSavedLocs];
		uint32_t checksum;
	};

	struct PersistData {
		uint32_t magic;
		uint16_t version;
		uint8_t reserved0;
		uint8_t pinCount;
		char pins[kMaxPins][kPinKeyLen];
		uint8_t favCount;
		uint8_t opacity;       // 20..100 (0 -> default 80%)
		uint8_t soundEnc;      // 0 -> default 100%, 1..101 -> (pct + 1)
		uint8_t speedoMode;    // 0=Off, 1=km/h, 2=mph
		char favs[kMaxFavVehicles][kVehNameLen];
		SavedLocBin locs[kMaxSavedLocs];
		uint8_t autoRestore;     // 0=Off, 1=On (default 1)
		uint8_t weatherSeason;   // 0=Auto, 1=Winter, 2=Spring, 3=Summer, 4=Autumn
		uint8_t closeOnSpawnEnc; // 0=default On, 1=Off, 2=On
		uint8_t qgpsFlags;       // bits 0..1: ambient cap (0=default On, 1=Off, 2=On)
		uint32_t savedCheats;    // CheatBit bitmask
		uint32_t checksum;
	};

	PersistData s_data = {};
	bool s_loaded = false;

	bool EqualCI(const char* a, const char* b)
	{
		if (!a || !b) return false;
		while (*a && *b) {
			char ca = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
			char cb = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
			if (ca != cb) return false;
			a++; b++;
		}
		return *a == 0 && *b == 0;
	}

	uint32_t ComputeCsumBytes(const void* data, size_t n)
	{
		const uint8_t* p = (const uint8_t*)data;
		uint32_t h = 2166136261u;
		for (size_t i = 0; i < n; i++) {
			h ^= p[i];
			h *= 16777619u;
		}
		return h;
	}

	uint32_t ComputeCsum(const PersistData& d)
	{
		return ComputeCsumBytes(&d, sizeof(PersistData) - sizeof(uint32_t));
	}

	void ResetDefaults()
	{
		memset(&s_data, 0, sizeof(s_data));
		s_data.magic = kMagic;
		s_data.version = kVersion;
		s_data.reserved0 = 0;
		s_data.pinCount = 0;
		s_data.favCount = 0;
		s_data.opacity = 80;
		s_data.soundEnc = 0;
		s_data.speedoMode = 0;
		s_data.autoRestore = 1;
		s_data.weatherSeason = 0;
		s_data.savedCheats = 0;
	}
}

void Load()
{
	if (s_loaded) return;
	s_loaded = true;
	ResetDefaults();

	int fd = sceKernelOpen(kFilePath, SCE_KERNEL_O_RDONLY, 0);
	if (fd < 0) return;

	uint8_t raw[sizeof(PersistData)];
	memset(raw, 0, sizeof(raw));
	int64_t r = sceKernelRead(fd, raw, sizeof(raw));
	sceKernelClose(fd);

	if (r == (int64_t)sizeof(PersistData)) {
		PersistData tmp;
		memcpy(&tmp, raw, sizeof(tmp));
		if (tmp.magic != kMagic || tmp.version != kVersion) return;
		if (ComputeCsum(tmp) != tmp.checksum) return;
		s_data = tmp;
	} else if (r == (int64_t)sizeof(PersistDataV2)) {
		PersistDataV2 v2;
		memcpy(&v2, raw, sizeof(v2));
		if (v2.magic != kMagic || v2.version != 2) return;
		if (ComputeCsumBytes(&v2, sizeof(PersistDataV2) - sizeof(uint32_t)) != v2.checksum) return;
		s_data.reserved0 = 0;
		s_data.pinCount = v2.pinCount;
		memcpy(s_data.pins, v2.pins, sizeof(s_data.pins));
		s_data.favCount = v2.favCount;
		s_data.opacity = v2.opacity;
		s_data.soundEnc = v2.soundEnc;
		s_data.speedoMode = v2.speedoMode;
		memcpy(s_data.favs, v2.favs, sizeof(s_data.favs));
		memcpy(s_data.locs, v2.locs, sizeof(s_data.locs));
		s_data.autoRestore = 1;
		s_data.weatherSeason = 0;
		s_data.savedCheats = 0;
	} else if (r == (int64_t)sizeof(PersistDataV1)) {
		PersistDataV1 v1;
		memcpy(&v1, raw, sizeof(v1));
		if (v1.magic != kMagic || v1.version != 1) return;
		if (ComputeCsumBytes(&v1, sizeof(PersistDataV1) - sizeof(uint32_t)) != v1.checksum) return;
		s_data.reserved0 = 0;
		s_data.pinCount = v1.pinCount;
		memcpy(s_data.pins, v1.pins, sizeof(s_data.pins));
		s_data.favCount = v1.favCount;
		s_data.opacity = v1.opacity;
		s_data.soundEnc = v1.soundEnc;
		memcpy(s_data.favs, v1.favs, sizeof(s_data.favs));
	} else {
		return;
	}

	s_data.reserved0 = 0;
	if (s_data.pinCount > kMaxPins) s_data.pinCount = kMaxPins;
	if (s_data.favCount > kMaxFavVehicles) s_data.favCount = kMaxFavVehicles;
	if (s_data.opacity < 20 || s_data.opacity > 100) s_data.opacity = 80;
	if (s_data.soundEnc > 101) s_data.soundEnc = 0;
	if (s_data.speedoMode > 2) s_data.speedoMode = 0;
	s_data.autoRestore = s_data.autoRestore ? 1 : 0;
	if (s_data.weatherSeason > 4) s_data.weatherSeason = 0;
	if (s_data.closeOnSpawnEnc > 2) s_data.closeOnSpawnEnc = 0;
	for (int i = 0; i < kMaxPins; i++) s_data.pins[i][kPinKeyLen - 1] = 0;
	for (int i = 0; i < kMaxFavVehicles; i++) s_data.favs[i][kVehNameLen - 1] = 0;
	for (int i = 0; i < kMaxSavedLocs; i++) s_data.locs[i].valid = s_data.locs[i].valid ? 1 : 0;

	Log("prefs loaded: %d pins, %d locs, restore=%d, mask=0x%x, season=%d",
		s_data.pinCount, SavedLocationCount(), s_data.autoRestore, s_data.savedCheats, s_data.weatherSeason);
}

void Save()
{
	sceKernelMkdir(kDirPath, 0777);
	s_data.magic = kMagic;
	s_data.version = kVersion;
	s_data.checksum = ComputeCsum(s_data);

	int fd = sceKernelOpen(kFilePath, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0666);
	if (fd < 0) {
		Log("prefs save failed: open %d", fd);
		return;
	}
	int64_t w = sceKernelWrite(fd, &s_data, sizeof(s_data));
	sceKernelClose(fd);
	if (w != (int64_t)sizeof(s_data)) Log("prefs save short write: %lld", (long long)w);
}

int PinCount() { return s_data.pinCount; }

const char* PinKey(int index)
{
	if (index < 0 || index >= s_data.pinCount) return "";
	return s_data.pins[index];
}

bool IsPinned(const char* key)
{
	if (!key || !key[0]) return false;
	for (int i = 0; i < s_data.pinCount; i++) {
		if (EqualCI(s_data.pins[i], key)) return true;
	}
	return false;
}

bool TogglePin(const char* key)
{
	if (!key || !key[0]) return false;
	for (int i = 0; i < s_data.pinCount; i++) {
		if (EqualCI(s_data.pins[i], key)) {
			for (int j = i + 1; j < s_data.pinCount; j++) {
				snprintf(s_data.pins[j - 1], kPinKeyLen, "%s", s_data.pins[j]);
			}
			s_data.pinCount--;
			s_data.pins[s_data.pinCount][0] = 0;
			Save();
			return false;
		}
	}
	if (s_data.pinCount >= kMaxPins) return false;
	snprintf(s_data.pins[s_data.pinCount++], kPinKeyLen, "%s", key);
	Save();
	return true;
}

void ClearPins()
{
	if (s_data.pinCount == 0) return;
	s_data.pinCount = 0;
	memset(s_data.pins, 0, sizeof(s_data.pins));
	Save();
}

int FavVehicleCount() { return s_data.favCount; }

const char* FavVehicleName(int index)
{
	if (index < 0 || index >= s_data.favCount) return "";
	return s_data.favs[index];
}

bool IsFavVehicle(const char* name)
{
	if (!name || !name[0]) return false;
	for (int i = 0; i < s_data.favCount; i++) {
		if (EqualCI(s_data.favs[i], name)) return true;
	}
	return false;
}

bool ToggleFavVehicle(const char* name)
{
	if (!name || !name[0]) return false;
	for (int i = 0; i < s_data.favCount; i++) {
		if (EqualCI(s_data.favs[i], name)) {
			for (int j = i + 1; j < s_data.favCount; j++) {
				snprintf(s_data.favs[j - 1], kVehNameLen, "%s", s_data.favs[j]);
			}
			s_data.favCount--;
			s_data.favs[s_data.favCount][0] = 0;
			Save();
			return false;
		}
	}
	if (s_data.favCount >= kMaxFavVehicles) return false;
	snprintf(s_data.favs[s_data.favCount++], kVehNameLen, "%s", name);
	Save();
	return true;
}

int GetOpacity()
{
	return (s_data.opacity >= 20 && s_data.opacity <= 100) ? s_data.opacity : 80;
}

void SetOpacity(int pct)
{
	if (pct < 20) pct = 20;
	if (pct > 100) pct = 100;
	if ((int)s_data.opacity == pct) return;
	s_data.opacity = (uint8_t)pct;
	Save();
}

int GetSoundVol()
{
	return (s_data.soundEnc == 0 || s_data.soundEnc > 101) ? 100 : (int)(s_data.soundEnc - 1);
}

void SetSoundVol(int pct)
{
	if (pct < 0) pct = 0;
	if (pct > 100) pct = 100;
	uint8_t enc = (uint8_t)(pct + 1);
	if (s_data.soundEnc == enc) return;
	s_data.soundEnc = enc;
	Save();
}

int GetSpeedoMode()
{
	return s_data.speedoMode <= 2 ? (int)s_data.speedoMode : 0;
}

void SetSpeedoMode(int mode)
{
	if (mode < 0) mode = 0;
	if (mode > 2) mode = 2;
	if ((int)s_data.speedoMode == mode) return;
	s_data.speedoMode = (uint8_t)mode;
	Save();
}

bool GetSavedLocation(int slot, SavedLocation* out)
{
	if (slot < 0 || slot >= kMaxSavedLocs || !s_data.locs[slot].valid) {
		if (out) { out->valid = false; out->x = out->y = out->z = 0.0f; }
		return false;
	}
	if (out) {
		out->valid = true;
		out->x = s_data.locs[slot].x;
		out->y = s_data.locs[slot].y;
		out->z = s_data.locs[slot].z;
	}
	return true;
}

void SetSavedLocation(int slot, float x, float y, float z)
{
	if (slot < 0 || slot >= kMaxSavedLocs) return;
	s_data.locs[slot].valid = 1;
	s_data.locs[slot].x = x;
	s_data.locs[slot].y = y;
	s_data.locs[slot].z = z;
	Save();
}

void ClearSavedLocation(int slot)
{
	if (slot < 0 || slot >= kMaxSavedLocs || !s_data.locs[slot].valid) return;
	s_data.locs[slot].valid = 0;
	s_data.locs[slot].x = s_data.locs[slot].y = s_data.locs[slot].z = 0.0f;
	Save();
}

int SavedLocationCount()
{
	int n = 0;
	for (int i = 0; i < kMaxSavedLocs; i++) {
		if (s_data.locs[i].valid) n++;
	}
	return n;
}

bool GetAutoRestore() { return s_data.autoRestore != 0; }

void SetAutoRestore(bool on)
{
	uint8_t v = on ? 1 : 0;
	if (s_data.autoRestore == v) return;
	s_data.autoRestore = v;
	Save();
}

uint32_t GetSavedCheats() { return s_data.savedCheats; }

void SetSavedCheats(uint32_t mask)
{
	if (s_data.savedCheats == mask) return;
	s_data.savedCheats = mask;
	Save();
}

int GetWeatherSeason() { return s_data.weatherSeason <= 4 ? (int)s_data.weatherSeason : 0; }

void SetWeatherSeason(int season)
{
	if (season < 0 || season > 4) season = 0;
	if ((int)s_data.weatherSeason == season) return;
	s_data.weatherSeason = (uint8_t)season;
	Save();
}

bool GetCloseOnSpawn() { return s_data.closeOnSpawnEnc != 1; }

void SetCloseOnSpawn(bool on)
{
	uint8_t enc = on ? 2 : 1;
	if (s_data.closeOnSpawnEnc == enc) return;
	s_data.closeOnSpawnEnc = enc;
	Save();
}

bool GetQuickGpsCap() { return (s_data.qgpsFlags & 3u) != 1u; }

void SetQuickGpsCap(bool on)
{
	uint8_t enc = on ? 2u : 1u;
	uint8_t next = (uint8_t)((s_data.qgpsFlags & ~3u) | enc);
	if (s_data.qgpsFlags == next) return;
	s_data.qgpsFlags = next;
	Save();
}

}
