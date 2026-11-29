#include "game/EngineInternal.h"
#include "core/Log.h"
#include "menu/Menu.h"
#include <stdio.h>
#include <string.h>

using namespace Offsets;

namespace Engine {
namespace Detail {

namespace {
	struct WeatherClock {
		int32_t weekday, day, month, year, hour, minute, second, ms;
	};
	struct WeatherSetEntry {
		uint32_t hash, pad;
		uint64_t cycles;
		uint16_t count, capacity;
		uint32_t pad2;
	};
	struct WeatherCycleEntry {
		uint32_t hash;
		int32_t start;
		uint64_t days;
		uint16_t count, capacity;
		uint8_t rest[20];
	};
	static_assert(sizeof(WeatherSetEntry) == 0x18, "WeatherSetEntry");
	static_assert(sizeof(WeatherCycleEntry) == 0x28, "WeatherCycleEntry");

	uint64_t s_lastWeatherMs = 0;
	uint64_t s_cachedWeatherSetsPtr = 0;
	bool s_weatherHaveLast = false;
	bool s_weatherPending = true;
	int64_t s_weatherLastMin = 0;
	int32_t s_weatherLastDay = -1;
	int32_t s_weatherPinType = -1;
	int64_t s_weatherPinSince = 0;

	const char* SeasonNameByHash(uint32_t h)
	{
		switch (h) {
		case SeasonWinterHash: return "Winter";
		case SeasonSpringHash: return "Spring";
		case SeasonSummerHash: return "Summer";
		case SeasonAutumnHash: return "Autumn";
		default: return nullptr;
		}
	}

	uint32_t SeasonHashByChoice(int choice)
	{
		switch (choice) {
		case 1: return SeasonWinterHash;
		case 2: return SeasonSpringHash;
		case 3: return SeasonSummerHash;
		case 4: return SeasonAutumnHash;
		default: return 0;
		}
	}

	bool WeatherClockValid(const WeatherClock& c)
	{
		return c.month >= 0 && c.month < 12 && c.day >= 1 && c.day <= 31 &&
			c.hour >= 0 && c.hour < 24 && c.minute >= 0 && c.minute < 60 &&
			c.year > 1900 && c.year < 2600;
	}

	int WeatherDayOfYear(const WeatherClock& c)
	{
		static const int kBefore[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
		int leap = ((c.year % 4 == 0 && c.year % 100 != 0) || c.year % 400 == 0) ? 1 : 0;
		return kBefore[c.month] + c.day + (c.month >= 2 ? leap : 0);
	}

	int64_t WeatherClockMinutes(const WeatherClock& c)
	{
		return (((int64_t)c.year * 12 + c.month) * 31 + c.day) * 1440 + c.hour * 60 + c.minute;
	}

	bool ReadWeatherSets(WeatherSetEntry outSets[4], uint16_t* outPatCount)
	{
		uint16_t setCnt = *(const volatile uint16_t*)(g_base + WeatherSetCount);
		uint16_t patCnt = *(const volatile uint16_t*)(g_base + WeatherPatternCount);
		uint64_t setsPtr = *(const volatile uint64_t*)(g_base + WeatherSets);
		if (setCnt != 4 || !patCnt || !setsPtr) return false;
		if (setsPtr != s_cachedWeatherSetsPtr) {
			if (!Readable(setsPtr, sizeof(WeatherSetEntry) * 4u)) return false;
			s_cachedWeatherSetsPtr = setsPtr;
		}
		memcpy(outSets, (const void*)setsPtr, sizeof(WeatherSetEntry) * 4u);
		for (int i = 0; i < 4; i++) {
			if (!SeasonNameByHash(outSets[i].hash) || outSets[i].count == 0 || outSets[i].count > 8)
				return false;
		}
		if (outPatCount) *outPatCount = patCnt;
		return true;
	}
}

void ApplyManualSeason(int choice, bool immediateTrigger)
{
	WeatherSetEntry sets[4];
	if (!ReadWeatherSets(sets, nullptr)) {
		if (immediateTrigger)
			PublishActionEvent("Season", "Weather data not loaded yet", Menu::ICON_SEASON, true);
		return;
	}
	uint32_t wantHash = SeasonHashByChoice(choice);
	int wantSet = -1;
	for (int i = 0; i < 4; i++) {
		if (sets[i].hash == wantHash) { wantSet = i; break; }
	}
	if (wantSet < 0) return;

	if (immediateTrigger) {
		*(volatile int32_t*)(g_base + WeatherPinned) = -1;
		*(volatile int32_t*)(g_base + WeatherTarget) = -1;
		*(volatile int32_t*)(g_base + WeatherForced) = 0;
	}
	uint32_t* active = (uint32_t*)(g_base + WeatherActive);
	active[0] = (uint32_t)wantSet;
	active[1] = 0;
	*(volatile uint64_t*)(g_base + WeatherDayOffset) = 0;
	if (immediateTrigger) {
		Fn<Void_t>(CheatWeather)();
		char sub[48];
		snprintf(sub, sizeof(sub), "Switched to %s", SeasonNameByHash(wantHash));
		PublishActionEvent("Season", sub, Menu::ICON_SEASON);
		Log("season set -> %s (set %d)", SeasonNameByHash(wantHash), wantSet);
	}
}

void RequestAutoSeasonSync()
{
	s_weatherPending = true;
	g_weatherDirty.store(true);
	PublishActionEvent("Season", "Auto calendar sync active", Menu::ICON_SEASON);
}

void UnlockWeatherPinNow()
{
	*(volatile int32_t*)(g_base + WeatherPinned) = -1;
	*(volatile int32_t*)(g_base + WeatherTarget) = -1;
	*(volatile int32_t*)(g_base + WeatherForced) = 0;
	s_weatherPinType = -1;
	s_weatherPending = true;
	g_weatherDirty.store(true);
	PublishActionEvent("Weather unlocked", "Cleared active script weather lock", Menu::ICON_CLOUD);
}

void TickWeather(uint64_t now)
{
	bool fixOn = g_weatherFix.load();
	int manualSeason = g_weatherSeason.load();
	bool forceNow = g_weatherDirty.load();
	if (forceNow) g_weatherDirty.store(false);
	if (!fixOn && manualSeason == 0 && !forceNow) return;
	if (!forceNow && now - s_lastWeatherMs < 2500) return;
	s_lastWeatherMs = now;

	WeatherClock clk;
	memcpy(&clk, (const void*)(g_base + GameClock), sizeof(clk));
	if (!WeatherClockValid(clk)) return;

	WeatherSetEntry sets[4];
	uint16_t patCnt = 0;
	if (!ReadWeatherSets(sets, &patCnt)) return;

	uint32_t* active = (uint32_t*)(g_base + WeatherActive);
	int32_t pinned = *(const volatile int32_t*)(g_base + WeatherPinned);
	int32_t target = *(const volatile int32_t*)(g_base + WeatherTarget);
	int32_t forced = *(const volatile int32_t*)(g_base + WeatherForced);

	int64_t minutes = WeatherClockMinutes(clk);
	bool jumped = !s_weatherHaveLast || minutes < s_weatherLastMin || (minutes - s_weatherLastMin > 15);
	if (jumped || clk.day != s_weatherLastDay || forceNow) s_weatherPending = true;
	s_weatherHaveLast = true;
	s_weatherLastMin = minutes;
	s_weatherLastDay = clk.day;

	if (fixOn) {
		if (pinned < 0 || target >= 0 || forced != 0) {
			s_weatherPinType = -1;
		} else if (pinned != s_weatherPinType || jumped) {
			s_weatherPinType = pinned;
			s_weatherPinSince = minutes;
		} else if (minutes - s_weatherPinSince >= 480) {
			*(volatile int32_t*)(g_base + WeatherPinned) = -1;
			pinned = -1;
			s_weatherPinType = -1;
			PublishActionEvent("Weather unlocked", "Released stale script weather pin", Menu::ICON_CLOUD);
			Log("weather: released stale pin");
		}
	}

	if (!s_weatherPending) return;
	if (pinned >= 0 || target >= 0 || forced != 0) return;

	if (manualSeason >= 1 && manualSeason <= 4) {
		uint32_t wantHash = SeasonHashByChoice(manualSeason);
		for (uint32_t i = 0; i < 4; i++) {
			if (sets[i].hash == wantHash) {
				if (active[0] != i) {
					active[0] = i;
					active[1] = 0;
					*(volatile uint64_t*)(g_base + WeatherDayOffset) = 0;
				}
				s_weatherPending = false;
				break;
			}
		}
		return;
	}

	if (!fixOn) { s_weatherPending = false; return; }
	int today = WeatherDayOfYear(clk);
	bool found = false;
	uint32_t bestSet = 0, bestCyc = 0, bestHash = 0;
	int32_t bestStart = -1;
	uint32_t latSet = 0, latCyc = 0, latHash = 0;
	int32_t latStart = -1;

	for (uint32_t s = 0; s < 4; s++) {
		uint16_t n = sets[s].count;
		if (!sets[s].cycles || !Readable(sets[s].cycles, (uint64_t)n * sizeof(WeatherCycleEntry)))
			return;
		const WeatherCycleEntry* cyc = (const WeatherCycleEntry*)sets[s].cycles;
		for (uint32_t i = 0; i < n; i++) {
			if (cyc[i].start < 1 || cyc[i].start > 366 || !cyc[i].count || cyc[i].count > (uint32_t)patCnt * 4u)
				return;
			if (cyc[i].start <= today && cyc[i].start > bestStart) {
				bestSet = s; bestCyc = i; bestHash = sets[s].hash; bestStart = cyc[i].start;
				found = true;
			}
			if (cyc[i].start > latStart) {
				latSet = s; latCyc = i; latHash = sets[s].hash; latStart = cyc[i].start;
			}
		}
	}
	uint32_t wantSet = found ? bestSet : latSet;
	uint32_t wantCyc = found ? bestCyc : latCyc;
	uint32_t wantHash = found ? bestHash : latHash;
	if (active[0] != wantSet || active[1] != wantCyc) {
		active[0] = wantSet;
		active[1] = wantCyc;
		*(volatile uint64_t*)(g_base + WeatherDayOffset) = 0;
		Log("weather auto-season -> %s (set %u cyc %u)", SeasonNameByHash(wantHash), wantSet, wantCyc);
	}
	s_weatherPending = false;
}

} // namespace Detail
} // namespace Engine
