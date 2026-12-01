#include "menu/FeaturesInternal.h"
#include "overlay/Overlay.h"
#include "version_gen.h"
#include <stdio.h>
#include <string.h>

using Engine::Op;

namespace Features {
namespace Detail {

namespace {
	void SavedLocationsPage()
	{
		const bool locked = Off();
		const Engine::Status st = Engine::GetStatus();

		for (int i = 0; i < PinStore::kMaxSavedLocs; i++) {
			char label[24], badge[24], toastTitle[28];
			snprintf(label, sizeof(label), "Slot %d", i + 1);
			PinStore::SavedLocation loc;
			if (PinStore::GetSavedLocation(i, &loc)) {
				float dx = loc.x - st.posXf;
				float dy = loc.y - st.posYf;
				float dz = loc.z - st.posZf;
				float dist = FastSqrt(dx * dx + dy * dy + dz * dz);
				if (dist >= 1000.0f) {
					int tenths = (int)(dist / 100.0f);
					snprintf(badge, sizeof(badge), "%d.%d km", tenths / 10, tenths % 10);
				} else {
					snprintf(badge, sizeof(badge), "%d m", (int)dist);
				}
				Menu::SlotResult act = Menu::SlotAction(label, true, locked, Menu::ICON_PIN, badge,
					"Cross to warp, Triangle to overwrite, Square to clear.");
				if (act == Menu::SLOT_CROSS) {
					Engine::QueueTeleport(loc.x, loc.y, loc.z);
					snprintf(toastTitle, sizeof(toastTitle), "Slot %d", i + 1);
					Overlay::ShowToast(toastTitle, "Warped to saved spot", Menu::ICON_COMPASS);
				} else if (act == Menu::SLOT_TRIANGLE) {
					PinStore::SetSavedLocation(i, st.posXf, st.posYf, st.posZf);
					snprintf(toastTitle, sizeof(toastTitle), "Slot %d saved", i + 1);
					Overlay::ShowToast(toastTitle, "Coordinates updated", Menu::ICON_PIN, true);
				} else if (act == Menu::SLOT_SQUARE) {
					PinStore::ClearSavedLocation(i);
					snprintf(toastTitle, sizeof(toastTitle), "Slot %d cleared", i + 1);
					Overlay::ShowToast(toastTitle, "Bookmark removed", Menu::ICON_BOOKMARK);
				}
			} else {
				Menu::SlotResult act = Menu::SlotAction(label, false, locked, Menu::ICON_BOOKMARK, "Empty",
					"Empty slot. Press Cross to bookmark your current coordinates.");
				if (act == Menu::SLOT_CROSS || act == Menu::SLOT_TRIANGLE) {
					PinStore::SetSavedLocation(i, st.posXf, st.posYf, st.posZf);
					snprintf(toastTitle, sizeof(toastTitle), "Slot %d saved", i + 1);
					Overlay::ShowToast(toastTitle, "Ready for instant warp", Menu::ICON_PIN, true);
				}
			}
		}
	}

	void VisualCleanupPage()
	{
		RenderCheatByKey("novig");
		RenderCheatByKey("nodof");
		RenderCheatByKey("noflare");
		RenderCheatByKey("noblur");
	}

	void SeasonsAndSkiesPage()
	{
		static const char* const kSeasonLabels[5] = { "Auto", "Winter", "Spring", "Summer", "Autumn" };
		if (Menu::Choice("Season", &g_st.weatherSeason, kSeasonLabels, 5, Off(), Menu::ICON_SEASON,
			"Switch between Auto calendar sync or force Winter/Spring/Summer/Autumn.")) {
			Engine::SetWeatherSeason(g_st.weatherSeason);
			PinStore::SetWeatherSeason(g_st.weatherSeason);
			Engine::Queue(Op::ApplySeason, g_st.weatherSeason);
		}
		RenderCheatByKey("timelapse");
		RenderCheatByKey("weather_unlock");
	}
}

bool RenderWorldVisualCheat(const char* key)
{
	const bool locked = Off();
	const Engine::Status engSt = Engine::GetStatus();

	if (strcmp(key, "tp_fwd") == 0) {
		if (Menu::Action("Teleport forward 5 m", locked, Menu::ICON_ARROW_FWD, "tp_fwd",
			"Warps you 5 metres ahead through walls or gates.")) {
			Engine::Queue(Op::TeleportFwd5);
		}
		return true;
	}
	if (strcmp(key, "tp_up") == 0) {
		if (Menu::Action("Teleport up 50 m", locked, Menu::ICON_ARROW_UP, "tp_up",
			"Warps you 50 metres straight into the air.")) {
			Engine::Queue(Op::TeleportUp50);
		}
		return true;
	}
	if (strcmp(key, "tp_last") == 0) {
		if (Menu::Action("Teleport to last spawned", locked || !engSt.hasLastSpawn, Menu::ICON_SUPERCAR, "tp_last",
			engSt.hasLastSpawn ? "Warps you right beside your last spawned vehicle." : "Spawn a vehicle first to warp back to it.",
			false, Menu::BTN_NONE, (!locked && !engSt.hasLastSpawn) ? "Spawn first" : nullptr)) {
			Engine::Queue(Op::TeleportLastSpawn);
			Overlay::ShowToast("Teleport", "Moved to spawned ride", Menu::ICON_SUPERCAR);
		}
		return true;
	}
	if (strcmp(key, "tp_veh") == 0) {
		if (Menu::Action("Teleport to nearest car", locked, Menu::ICON_CAR, "tp_veh",
			"Warps you right beside the closest vehicle.")) {
			Engine::Queue(Op::TeleportNearestVeh);
			Overlay::ShowToast("Teleport", "Moved to nearest car", Menu::ICON_CAR);
		}
		return true;
	}
	if (strcmp(key, "save_spot") == 0) {
		if (Menu::Action("Save to Slot 1", locked, Menu::ICON_PIN, "save_spot",
			"Bookmarks your exact coordinates into persistent Slot 1.")) {
			PinStore::SetSavedLocation(0, engSt.posXf, engSt.posYf, engSt.posZf);
			Overlay::ShowToast("Slot 1 saved", "Ready for instant warp", Menu::ICON_PIN, true);
		}
		return true;
	}
	if (strcmp(key, "tp_spot") == 0) {
		PinStore::SavedLocation loc;
		bool has = PinStore::GetSavedLocation(0, &loc);
		if (Menu::Action("Warp to Slot 1", locked || !has, Menu::ICON_COMPASS, "tp_spot",
			has ? "Teleports straight back to persistent Slot 1." : "Save a location to Slot 1 first.",
			false, Menu::BTN_NONE, (!locked && !has) ? "Empty" : nullptr)) {
			Engine::QueueTeleport(loc.x, loc.y, loc.z);
			Overlay::ShowToast("Slot 1", "Warped to saved spot", Menu::ICON_COMPASS);
		}
		return true;
	}
	if (strcmp(key, "freeze") == 0) {
		if (Menu::Toggle("Freeze time", &g_st.freezeTime, locked, Menu::ICON_SNOWFLAKE, "freeze",
			"Locks Leonida's sun angle and time of day.")) {
			if (g_st.freezeTime && g_st.timeLapse) {
				g_st.timeLapse = false;
				Engine::SetTimeLapse(false);
			}
			Engine::SetFreezeTime(g_st.freezeTime);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "timelapse") == 0) {
		if (Menu::Toggle("Time-lapse skies", &g_st.timeLapse, locked, Menu::ICON_FAST_FWD, "timelapse",
			"Smoothly fast-forwards Leonida daylight and clouds.")) {
			if (g_st.timeLapse && g_st.freezeTime) {
				g_st.freezeTime = false;
				Engine::SetFreezeTime(false);
			}
			Engine::SetTimeLapse(g_st.timeLapse);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "weatherfix") == 0) {
		if (Menu::Toggle("Stuck-weather fix", &g_st.weatherFix, locked, Menu::ICON_SEASON, "weatherfix",
			"Syncs seasons to the in-game date & unlocks stale weather pins.")) {
			Engine::SetWeatherFix(g_st.weatherFix);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "weather_unlock") == 0) {
		if (Menu::Action("Unlock stuck weather", locked, Menu::ICON_CLOUD, "weather_unlock",
			"Clears any stale script weather pin locking clear skies.")) {
			Engine::Queue(Op::UnlockWeatherPin);
		}
		return true;
	}
	if (strcmp(key, "weather") == 0) {
		if (Menu::Action("Next weather", locked, Menu::ICON_CLOUD, "weather",
			"Cycles Leonida weather conditions immediately.")) {
			Engine::Queue(Op::NextWeather);
			Overlay::ShowToast("Weather", "Switched to next preset", Menu::ICON_CLOUD);
		}
		return true;
	}
	if (strcmp(key, "novig") == 0) {
		if (Menu::Toggle("No vignette", &g_st.noVignette, locked, Menu::ICON_EYE, "novig",
			"Removes dark corner vignette shading around the screen.")) {
			ApplyPatchToggle(&g_st.noVignette, Engine::SetNoVignette, Menu::ICON_EYE);
		}
		return true;
	}
	if (strcmp(key, "nodof") == 0) {
		if (Menu::Toggle("No depth of field", &g_st.noDof, locked, Menu::ICON_EYE, "nodof",
			"Keeps distant Vice City skylines sharp without blur.")) {
			ApplyPatchToggle(&g_st.noDof, Engine::SetNoDof, Menu::ICON_EYE);
		}
		return true;
	}
	if (strcmp(key, "noflare") == 0) {
		if (Menu::Toggle("No lens flare", &g_st.noLensFlare, locked, Menu::ICON_SUN, "noflare",
			"Disables bright headlight and sun lens flare streaks.")) {
			ApplyPatchToggle(&g_st.noLensFlare, Engine::SetNoLensFlare, Menu::ICON_SUN);
		}
		return true;
	}
	if (strcmp(key, "noblur") == 0) {
		if (Menu::Toggle("No motion blur", &g_st.noMotionBlur, locked, Menu::ICON_EYE, "noblur",
			"Eliminates camera and high-speed driving motion blur.")) {
			ApplyPatchToggle(&g_st.noMotionBlur, Engine::SetNoMotionBlur, Menu::ICON_EYE);
		}
		return true;
	}
	if (strcmp(key, "closefix") == 0) {
		if (Menu::Toggle("Close-game hang fix", &g_st.closeFix, locked, Menu::ICON_SHIELD, "closefix",
			"Prevents CE-108255-1 hang when closing GTA VI.")) {
			ApplyPatchToggle(&g_st.closeFix, Engine::SetCloseGameFix, Menu::ICON_SHIELD);
		}
		return true;
	}
	return false;
}

void WorldPage()
{
	if (!g_st.freezeTime && NowMs() >= g_st.hourHoldUntilMs) {
		int liveH = Engine::GetStatus().hour;
		if (liveH >= 0 && liveH <= 23) g_st.hour = liveH;
	}

	static const char* const kPresetLabels[4] = { "Dawn", "Noon", "Golden Hour", "Midnight" };
	static const int kPresetHM[4][2] = { { 6, 0 }, { 12, 0 }, { 18, 30 }, { 0, 0 } };
	static const char* const kSeasonShort[5] = { nullptr, "Winter", "Spring", "Summer", "Autumn" };

	Menu::Section("TIME & WEATHER");
	if (Menu::Choice("Time preset", &g_st.timePreset, kPresetLabels, 4, Off(), Menu::ICON_SUN,
		"Jump straight to Dawn, Noon, Golden Hour, or Midnight.")) {
		int h = kPresetHM[g_st.timePreset][0];
		int m = kPresetHM[g_st.timePreset][1];
		g_st.hour = h;
		g_st.hourHoldUntilMs = NowMs() + 700;
		Engine::Queue(Op::SetTime, ((int64_t)h << 8) | (int64_t)m);
		char sub[40];
		snprintf(sub, sizeof(sub), "Set to %s (%02d:%02d)", kPresetLabels[g_st.timePreset], h, m);
		Overlay::ShowToast("Time of day", sub, Menu::ICON_SUN);
	}
	if (Menu::Int("Set hour", &g_st.hour, 0, 23, 1, Off(), Menu::ICON_CLOCK, "%02d:00", nullptr,
		Menu::INT_SLIDER, "Changes Leonida sun angle and time of day.")) {
		g_st.hourHoldUntilMs = NowMs() + 700;
		Engine::Queue(Op::SetHour, g_st.hour);
	}
	RenderCheatByKey("weather");
	RenderCheatByKey("freeze");
	Menu::Sub("Seasons & skies", SeasonsAndSkiesPage, Menu::ICON_SEASON,
		kSeasonShort[g_st.weatherSeason >= 0 && g_st.weatherSeason <= 4 ? g_st.weatherSeason : 0],
		"Force a season, toggle time-lapse skies, or unlock stuck weather.");

	char savedBadge[16];
	int savedCnt = PinStore::SavedLocationCount();
	snprintf(savedBadge, sizeof(savedBadge), "%d / %d", savedCnt, PinStore::kMaxSavedLocs);

	Menu::Section("TELEPORT");
	Menu::Sub("Saved locations", SavedLocationsPage, Menu::ICON_BOOKMARK,
		savedCnt > 0 ? savedBadge : nullptr,
		"Warp to or manage up to 5 persistent Leonida bookmarks.");
	RenderCheatByKey("tp_last");
	RenderCheatByKey("tp_veh");
	RenderCheatByKey("tp_fwd");
	RenderCheatByKey("tp_up");
}

void SettingsPage()
{
	static const char* const kSpeedoLabels[3] = { "Off", "km/h", "mph" };

	char actBadge[20];
	int actCnt = CountActiveCheats();
	if (actCnt > 0) snprintf(actBadge, sizeof(actBadge), "%d active", actCnt);
	else snprintf(actBadge, sizeof(actBadge), "None active");

	Menu::Section("SESSION");
	if (Menu::Action("Disable all active cheats", actCnt == 0, Menu::ICON_POWER_OFF, nullptr,
		actCnt > 0 ? "Turns off every active gameplay cheat cleanly before missions." : "No gameplay cheats are currently active.",
		false, Menu::BTN_NONE, actBadge)) {
		int turnedOff = DisableAllActiveCheats();
		if (turnedOff > 0) {
			char sub[48];
			snprintf(sub, sizeof(sub), "Turned off %d active cheat%s", turnedOff, turnedOff == 1 ? "" : "s");
			Overlay::ShowToast("Session clean", sub, Menu::ICON_POWER_OFF);
		} else {
			Overlay::ShowToast("Patch skipped", "ps5debug busy, try again", Menu::ICON_POWER_OFF);
		}
	}

	char visBadge[16];
	int visCnt = CountActiveVisuals();
	snprintf(visBadge, sizeof(visBadge), "%d on", visCnt);

	Menu::Section("VISUALS & FIXES");
	Menu::Sub("Visual clean-up", VisualCleanupPage, Menu::ICON_EYE,
		visCnt > 0 ? visBadge : nullptr,
		"Disable Vignette, Depth of Field, Lens Flare, and Motion Blur.");
	RenderCheatByKey("closefix");
	RenderCheatByKey("weatherfix");

	Menu::Section("HUD & DRIVING");
	if (Menu::Choice("Speedometer HUD", &g_st.speedoMode, kSpeedoLabels, 3, false, Menu::ICON_DASH,
		"Minimal frosted bottom-right speed pill while driving.")) {
		PinStore::SetSpeedoMode(g_st.speedoMode);
	}
	if (Menu::Toggle("Quick GPS route bar", &g_st.quickGpsCap, false, Menu::ICON_COMPASS, nullptr,
		"Shows a slim minimap cap with live distance, ETA & arrow (open: R3 + Left).")) {
		PinStore::SetQuickGpsCap(g_st.quickGpsCap);
	}
	if (Menu::Int("Boost power", &g_st.boostSpeed, 15, 75, 10, Off(), Menu::ICON_GAUGE, "%d m/s", nullptr,
		Menu::INT_SLIDER, "Forward impulse for Speed boost and Horn boost.")) {
		Engine::SetBoostSpeed(g_st.boostSpeed);
	}

	Menu::Section("SPAWNER & MENU");
	if (Menu::Toggle("Close menu on spawn", &g_st.closeOnSpawn, false, Menu::ICON_CHECK, nullptr,
		"Closes Vice Suite automatically as soon as you spawn a vehicle.")) {
		PinStore::SetCloseOnSpawn(g_st.closeOnSpawn);
	}
	if (Menu::Toggle("Replace previous spawn", &g_st.replacePrevVeh, Off(), Menu::ICON_SWAP, nullptr,
		"Deletes your previous spawned vehicle when spawning a new one.")) {
		Engine::SetReplacePrevVeh(g_st.replacePrevVeh);
	}
	if (Menu::Toggle("Auto-restore active cheats", &g_st.autoRestore, false, Menu::ICON_SAVE, nullptr,
		"Automatically re-applies active cheats & visual fixes on launch.")) {
		PinStore::SetAutoRestore(g_st.autoRestore);
		if (g_st.autoRestore) SyncSavedCheats();
	}
	if (Menu::Int("Panel opacity", &g_st.panelOpacity, 20, 100, 5, false, Menu::ICON_EYE, "%d%%", nullptr,
		Menu::INT_SLIDER, "Adjusts frosted glass opacity for panel, toasts, and speedo.")) {
		PinStore::SetOpacity(g_st.panelOpacity);
	}
	if (Menu::Int("UI sound volume", &g_st.soundVol, 0, 100, 10, false, Menu::ICON_SLIDERS, "%d%%", nullptr,
		Menu::INT_SLIDER, "Adjusts Vice Suite navigation and confirmation audio cues.")) {
		PinStore::SetSoundVol(g_st.soundVol);
	}
	Menu::Label("Vice Suite v" VICE_SUITE_SEMVER, "by voidgrain", Menu::ICON_USER,
		"Build " VICE_SUITE_VERSION " - Native GTA VI story-mode suite by voidgrain.");
}

} // namespace Detail
} // namespace Features
