#include "menu/FeaturesInternal.h"
#include "menu/QuickGps.h"
#include "overlay/Overlay.h"
#include "core/Input.h"
#include "core/Sound.h"
#include <pad.h>
#include <stdio.h>
#include <string.h>

namespace Features {

namespace Detail {
	State g_st = {
		false, false, false, false, false, false, false, false, false, false,
		false, false, false, false, false, true,  false, false, false, false, false,
		false, false, false, false, false, true,  true,
		0, 12, 1, 0, 45, 0, 80, 100, 0, 0, 0, 0, 0,
		{}, 0
	};

	const uint8_t kCatIcons[VehicleCatalog::kCategoryCount] = {
		Menu::ICON_SUPERCAR, // Super & Hyper
		Menu::ICON_CAR,      // Sports & Tuners
		Menu::ICON_MUSCLE,   // Muscle
		Menu::ICON_SEDAN,    // Classics & Sedans
		Menu::ICON_SUV,      // SUVs & Pickups
		Menu::ICON_OFFROAD,  // Off-Road & Buggies
		Menu::ICON_BIKE,     // Motorcycles & Bikes
		Menu::ICON_AIRCRAFT, // Aircraft & Helis
		Menu::ICON_BOAT,     // Boats & Airboats
		Menu::ICON_SIREN,    // Emergency & Military
		Menu::ICON_TRUCK     // Vans, Trucks & Utility
	};

	float FastSqrt(float x)
	{
		if (x <= 0.0001f) return 0.0f;
		float g = x * 0.5f;
		for (int i = 0; i < 6; i++) g = 0.5f * (g + x / g);
		return g;
	}

	bool StrEqCI(const char* a, const char* b)
	{
		if (!a || !b) return false;
		while (*a && *b) {
			char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
			char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
			if (ca != cb) return false;
			a++; b++;
		}
		return !*a && !*b;
	}

	static uint32_t ComputeSavedCheatMask()
	{
		uint32_t m = 0;
		if (g_st.godMode)      m |= PinStore::CHEAT_GOD_MODE;
		if (g_st.noFall)       m |= PinStore::CHEAT_NO_FALL;
		if (g_st.superJump)    m |= PinStore::CHEAT_SUPER_JUMP;
		if (g_st.superSprint)  m |= PinStore::CHEAT_SUPER_SPRINT;
		if (g_st.infStamina)   m |= PinStore::CHEAT_INF_STAMINA;
		if (g_st.moonGravity)  m |= PinStore::CHEAT_MOON_GRAVITY;
		if (g_st.noMoneyDec)   m |= PinStore::CHEAT_NO_MONEY_DEC;
		if (g_st.neverWanted)  m |= PinStore::CHEAT_NEVER_WANTED;
		if (g_st.infAmmo)      m |= PinStore::CHEAT_INF_AMMO;
		if (g_st.vehGodMode)   m |= PinStore::CHEAT_VEH_GOD;
		if (g_st.vehAutoFix)   m |= PinStore::CHEAT_VEH_AUTO_FIX;
		if (g_st.autoRemoveTracker) m |= PinStore::CHEAT_AUTO_NO_TRACKER;
		if (g_st.hornBoost)    m |= PinStore::CHEAT_HORN_BOOST;
		if (g_st.freezeTime)   m |= PinStore::CHEAT_FREEZE_TIME;
		if (g_st.timeLapse)    m |= PinStore::CHEAT_TIME_LAPSE;
		if (g_st.weatherFix)   m |= PinStore::CHEAT_WEATHER_FIX;
		if (g_st.noVignette)   m |= PinStore::CHEAT_NO_VIGNETTE;
		if (g_st.noDof)        m |= PinStore::CHEAT_NO_DOF;
		if (g_st.noLensFlare)  m |= PinStore::CHEAT_NO_LENS_FLARE;
		if (g_st.noMotionBlur) m |= PinStore::CHEAT_NO_MOTION_BLUR;
		if (g_st.closeFix)     m |= PinStore::CHEAT_CLOSE_FIX;
		return m;
	}

	void SyncSavedCheats()
	{
		PinStore::SetSavedCheats(ComputeSavedCheatMask());
	}

	int CountActiveVisuals()
	{
		int n = 0;
		if (g_st.noVignette)   n++;
		if (g_st.noDof)        n++;
		if (g_st.noLensFlare)  n++;
		if (g_st.noMotionBlur) n++;
		return n;
	}

	int CountActiveCheats()
	{
		int n = 0;
		if (g_st.godMode)          n++;
		if (g_st.infAmmo)          n++;
		if (g_st.neverWanted)      n++;
		if (g_st.noFall)           n++;
		if (g_st.superJump)        n++;
		if (g_st.superSprint)      n++;
		if (g_st.infStamina)       n++;
		if (g_st.moonGravity)      n++;
		if (g_st.noClip)           n++;
		if (g_st.noMoneyDec)       n++;
		if (g_st.vehGodMode)       n++;
		if (g_st.vehAutoFix)       n++;
		if (g_st.autoRemoveTracker) n++;
		if (g_st.hornBoost)        n++;
		if (g_st.freezeTime)       n++;
		if (g_st.timeLapse)        n++;
		if (g_st.weatherSeason > 0) n++;
		if (g_st.meteorShower)     n++;
		if (g_st.blackHole)        n++;
		return n;
	}

	int DisableAllActiveCheats()
	{
		int n = 0;
		if (g_st.godMode)          { g_st.godMode = false;      Engine::SetGodMode(false);        n++; }
		if (g_st.infAmmo && Engine::SetInfAmmo(false)) { g_st.infAmmo = false; n++; }
		if (g_st.neverWanted)      { g_st.neverWanted = false;  Engine::SetNeverWanted(false);    n++; }
		if (g_st.noFall)           { g_st.noFall = false;       Engine::SetNoFall(false);         n++; }
		if (g_st.superJump)        { g_st.superJump = false;    Engine::SetSuperJump(false);      n++; }
		if (g_st.superSprint)      { g_st.superSprint = false;  Engine::SetSuperSprint(false);    n++; }
		if (g_st.infStamina && Engine::SetInfStamina(false)) { g_st.infStamina = false; n++; }
		if (g_st.moonGravity)      { g_st.moonGravity = false;  Engine::SetMoonGravity(false);    n++; }
		if (g_st.noClip)           { g_st.noClip = false;       Engine::SetNoClip(false);         n++; }
		if (g_st.noMoneyDec && Engine::SetNoMoneyDecrease(false)) { g_st.noMoneyDec = false; n++; }
		if (g_st.vehGodMode)       { g_st.vehGodMode = false;   Engine::SetVehGodMode(false);     n++; }
		if (g_st.vehAutoFix)       { g_st.vehAutoFix = false;   Engine::SetVehAutoFix(false);     n++; }
		if (g_st.autoRemoveTracker) { g_st.autoRemoveTracker = false; Engine::SetAutoRemoveTracker(false); n++; }
		if (g_st.hornBoost)        { g_st.hornBoost = false;    Engine::SetHornBoost(false);      n++; }
		if (g_st.freezeTime)       { g_st.freezeTime = false;   Engine::SetFreezeTime(false);     n++; }
		if (g_st.timeLapse)        { g_st.timeLapse = false;    Engine::SetTimeLapse(false);      n++; }
		if (g_st.weatherSeason > 0) {
			g_st.weatherSeason = 0;
			Engine::SetWeatherSeason(0);
			PinStore::SetWeatherSeason(0);
			Engine::Queue(Engine::Op::ApplySeason, 0);
			n++;
		}
		if (g_st.meteorShower)     { g_st.meteorShower = false; Engine::SetMeteorShower(false);   n++; }
		if (g_st.blackHole)        { g_st.blackHole = false;    Engine::SetBlackHole(false);      n++; }
		if (n > 0) SyncSavedCheats();
		return n;
	}

	bool ApplyPatchToggle(bool* flag, bool (*fn)(bool), uint8_t icon)
	{
		if (!fn(*flag)) {
			*flag = !*flag;
			Sound::Play(Sound::DENIED);
			Overlay::ShowToast("Patch skipped", "Modified externally or ps5debug busy", icon);
			return false;
		}
		SyncSavedCheats();
		return true;
	}

	bool RenderCheatByKey(const char* key)
	{
		if (RenderPlayerChaosCheat(key)) return true;
		if (RenderVehicleCheat(key)) return true;
		if (RenderWorldVisualCheat(key)) return true;
		return false;
	}
}

using namespace Detail;

namespace {
	bool HasActivePlayer()
	{
		return g_st.godMode || g_st.infAmmo || g_st.neverWanted || g_st.noFall ||
			g_st.superJump || g_st.superSprint || g_st.infStamina || g_st.moonGravity ||
			g_st.noClip || g_st.noMoneyDec;
	}
	bool HasActiveVeh()      { return g_st.vehGodMode || g_st.vehAutoFix || g_st.autoRemoveTracker || g_st.hornBoost; }
	bool HasActiveWorld()    { return g_st.freezeTime || g_st.timeLapse || g_st.weatherSeason > 0; }
	bool HasActiveChaos()    { return g_st.meteorShower || g_st.blackHole; }
	bool HasActiveSettings() { return CountActiveVisuals() > 0 || g_st.closeFix || g_st.weatherFix || g_st.speedoMode > 0; }

	bool HasActivePinned()
	{
		for (int i = 0; i < PinStore::PinCount(); i++) {
			const char* k = PinStore::PinKey(i);
			if ((strcmp(k, "god") == 0 && g_st.godMode) ||
				(strcmp(k, "nofall") == 0 && g_st.noFall) ||
				(strcmp(k, "sjump") == 0 && g_st.superJump) ||
				(strcmp(k, "ssprint") == 0 && g_st.superSprint) ||
				(strcmp(k, "stamina") == 0 && g_st.infStamina) ||
				(strcmp(k, "moon") == 0 && g_st.moonGravity) ||
				(strcmp(k, "noclip") == 0 && g_st.noClip) ||
				(strcmp(k, "nomoney") == 0 && g_st.noMoneyDec) ||
				(strcmp(k, "nw") == 0 && g_st.neverWanted) ||
				(strcmp(k, "infammo") == 0 && g_st.infAmmo) ||
				(strcmp(k, "meteor") == 0 && g_st.meteorShower) ||
				(strcmp(k, "bhole") == 0 && g_st.blackHole) ||
				(strcmp(k, "vgod") == 0 && g_st.vehGodMode) ||
				(strcmp(k, "vafix") == 0 && g_st.vehAutoFix) ||
				(strcmp(k, "vnotrk") == 0 && g_st.autoRemoveTracker) ||
				(strcmp(k, "hboost") == 0 && g_st.hornBoost) ||
				(strcmp(k, "freeze") == 0 && g_st.freezeTime) ||
				(strcmp(k, "timelapse") == 0 && g_st.timeLapse) ||
				(strcmp(k, "weatherfix") == 0 && g_st.weatherFix) ||
				(strcmp(k, "novig") == 0 && g_st.noVignette) ||
				(strcmp(k, "nodof") == 0 && g_st.noDof) ||
				(strcmp(k, "noflare") == 0 && g_st.noLensFlare) ||
				(strcmp(k, "noblur") == 0 && g_st.noMotionBlur) ||
				(strcmp(k, "closefix") == 0 && g_st.closeFix))
				return true;
		}
		return false;
	}
}

void Init()
{
	PinStore::Load();
	g_st.speedoMode   = PinStore::GetSpeedoMode();
	g_st.autoRestore  = PinStore::GetAutoRestore();
	g_st.closeOnSpawn = PinStore::GetCloseOnSpawn();
	g_st.quickGpsCap  = PinStore::GetQuickGpsCap();
	g_st.panelOpacity = PinStore::GetOpacity();
	g_st.soundVol     = PinStore::GetSoundVol();
	Engine::SetBoostSpeed(g_st.boostSpeed);

	if (g_st.autoRestore && Engine::Ready()) {
		uint32_t m = PinStore::GetSavedCheats();
		int restored = 0;

		if (m & PinStore::CHEAT_GOD_MODE)      { g_st.godMode = true;      Engine::SetGodMode(true);      restored++; }
		if (m & PinStore::CHEAT_NO_FALL)       { g_st.noFall = true;       Engine::SetNoFall(true);       restored++; }
		if (m & PinStore::CHEAT_SUPER_JUMP)    { g_st.superJump = true;    Engine::SetSuperJump(true);    restored++; }
		if (m & PinStore::CHEAT_SUPER_SPRINT)  { g_st.superSprint = true;  Engine::SetSuperSprint(true);  restored++; }
		if (m & PinStore::CHEAT_MOON_GRAVITY)  { g_st.moonGravity = true;  Engine::SetMoonGravity(true);  restored++; }
		if (m & PinStore::CHEAT_NEVER_WANTED)  { g_st.neverWanted = true;  Engine::SetNeverWanted(true);  restored++; }
		if (m & PinStore::CHEAT_VEH_GOD)       { g_st.vehGodMode = true;   Engine::SetVehGodMode(true);   restored++; }
		if (m & PinStore::CHEAT_VEH_AUTO_FIX)  { g_st.vehAutoFix = true;   Engine::SetVehAutoFix(true);   restored++; }
		if (m & PinStore::CHEAT_AUTO_NO_TRACKER) { g_st.autoRemoveTracker = true; Engine::SetAutoRemoveTracker(true); restored++; }
		if (m & PinStore::CHEAT_HORN_BOOST)    { g_st.hornBoost = true;    Engine::SetHornBoost(true);    restored++; }
		if (m & PinStore::CHEAT_FREEZE_TIME)   { g_st.freezeTime = true;   Engine::SetFreezeTime(true);   restored++; }
		else if (m & PinStore::CHEAT_TIME_LAPSE) { g_st.timeLapse = true;  Engine::SetTimeLapse(true);    restored++; }
		if (m & PinStore::CHEAT_WEATHER_FIX)   { g_st.weatherFix = true;   Engine::SetWeatherFix(true);   restored++; }

		if (m & PinStore::CHEAT_INF_STAMINA)    { if (Engine::SetInfStamina(true))      { g_st.infStamina = true;   restored++; } }
		if (m & PinStore::CHEAT_NO_MONEY_DEC)   { if (Engine::SetNoMoneyDecrease(true)) { g_st.noMoneyDec = true;   restored++; } }
		if (m & PinStore::CHEAT_INF_AMMO)       { if (Engine::SetInfAmmo(true))         { g_st.infAmmo = true;      restored++; } }
		if (m & PinStore::CHEAT_NO_VIGNETTE)    { if (Engine::SetNoVignette(true))      { g_st.noVignette = true;   restored++; } }
		if (m & PinStore::CHEAT_NO_DOF)         { if (Engine::SetNoDof(true))           { g_st.noDof = true;        restored++; } }
		if (m & PinStore::CHEAT_NO_LENS_FLARE)  { if (Engine::SetNoLensFlare(true))     { g_st.noLensFlare = true;  restored++; } }
		if (m & PinStore::CHEAT_NO_MOTION_BLUR) { if (Engine::SetNoMotionBlur(true))    { g_st.noMotionBlur = true; restored++; } }
		if (m & PinStore::CHEAT_CLOSE_FIX)      { if (Engine::SetCloseGameFix(true))    { g_st.closeFix = true;     restored++; } }

		g_st.weatherSeason = PinStore::GetWeatherSeason();
		if (g_st.weatherSeason > 0) {
			Engine::SetWeatherSeason(g_st.weatherSeason);
			restored++;
		}
		g_st.restoredToastCount = restored;
	}

	Menu::ClearTabs();
	Menu::AddTab("Pinned",       "Your starred shortcuts ready to go.",       PinnedPage,         Menu::ICON_PIN,    HasActivePinned, true);
	Menu::AddTab("Player",       "Stay untouchable and shake the heat.",      PlayerPage,         Menu::ICON_USER,   HasActivePlayer);
	Menu::AddTab("Spawner",      "Call in any of Leonida's 254 rides.",       VehicleSpawnerPage, Menu::ICON_CAR,    nullptr);
	Menu::AddTab("Vehicle",      "Keep your ride mint and push the limit.",   VehicleCheatsPage,  Menu::ICON_WRENCH, HasActiveVeh);
	Menu::AddTab("World & Warp", "Shape Leonida's skies or warp anywhere.",   WorldPage,          Menu::ICON_GLOBE,  HasActiveWorld);
	Menu::AddTab("Chaos",        "Turn Vice City into pure mayhem.",          ChaosPage,          Menu::ICON_FLAME,  HasActiveChaos);
	Menu::AddTab("Settings",     "Fine-tune how Vice Suite looks and runs.",  SettingsPage,       Menu::ICON_GEAR,   HasActiveSettings);
}

void PollEvents()
{
	uint64_t now = NowMs();

	// 5-second interactive vehicle tracker toast (captures ONLY D-Pad Right while visible)
	static uint32_t s_trackerPromptVeh = 0;
	static bool     s_trackerPromptActive = false;
	static uint64_t s_trackerPromptUntilMs = 0;
	const Engine::Status engSt = Engine::GetStatus();
	const bool inGame = Engine::InGame();

	if (!inGame || !engSt.inVeh) {
		if (s_trackerPromptActive) {
			s_trackerPromptActive = false;
			Input::BlockPrompt(0);
			Overlay::DismissTrackerPromptToast();
		}
		s_trackerPromptVeh = 0;
	} else if (engSt.vehHandle != 0) {
		if (s_trackerPromptActive) {
			if (Menu::IsOpen() || QuickGps::IsOpen() || g_st.autoRemoveTracker ||
				engSt.vehHandle != s_trackerPromptVeh ||
				engSt.vehTracker == Engine::TRACKER_NONE ||
				now >= s_trackerPromptUntilMs) {
				s_trackerPromptActive = false;
				Input::BlockPrompt(0);
				if (Menu::IsOpen() || QuickGps::IsOpen()) Overlay::DismissTrackerPromptToast();
			} else if ((Input::Pressed() & SCE_PAD_BUTTON_RIGHT) && !(Input::Held() & SCE_PAD_BUTTON_R3)) {
				s_trackerPromptActive = false;
				Input::BlockPrompt(0);
				Input::BlockUntilReleased(SCE_PAD_BUTTON_RIGHT);
				Engine::Queue(Engine::Op::VehRemoveTracker);
				Sound::Play(Sound::ACTIVATE);
			}
		} else if (!Menu::IsOpen() && !QuickGps::IsOpen() && !g_st.autoRemoveTracker &&
			engSt.vehTracker != Engine::TRACKER_NONE &&
			engSt.vehHandle != s_trackerPromptVeh) {
			s_trackerPromptVeh = engSt.vehHandle;
			s_trackerPromptActive = true;
			s_trackerPromptUntilMs = now + 5000u;
			Input::BlockPrompt(SCE_PAD_BUTTON_RIGHT);
			Overlay::ShowTrackerPromptToast(Engine::TrackerKindTitle(engSt.vehTracker), 5000u);
			Sound::Play(Sound::SELECT);
		}
	}

	if (g_st.restoredToastCount > 0 && inGame && !Overlay::ToastActive()) {
		static uint64_t s_restoreReadyAt = 0;
		if (!s_restoreReadyAt) s_restoreReadyAt = now + 8000;
		if (now >= s_restoreReadyAt) {
			char sub[48];
			snprintf(sub, sizeof(sub), "Restored %d active setting%s",
				g_st.restoredToastCount, g_st.restoredToastCount == 1 ? "" : "s");
			Overlay::ShowToast("Auto-restore", sub, Menu::ICON_SAVE);
			g_st.restoredToastCount = 0;
		}
	}

	Engine::SpawnEvent ev;
	if (Engine::PollSpawnEvent(&ev)) {
		uint8_t vIcon = IconForModel(ev.modelIndex);
		if (ev.ok) {
			Overlay::ShowToast(ev.name,
				ev.replaced ? "Replaced previous vehicle" : "Spawned nearby",
				vIcon);
		} else {
			Sound::Play(Sound::DENIED);
			Overlay::ShowToast(ev.name, "Failed to load model", vIcon);
		}
	}

	Engine::ActionEvent aev;
	while (Engine::PollActionEvent(&aev)) {
		if (aev.isError) Sound::Play(Sound::DENIED);
		Overlay::ShowToast(aev.title, aev.sub, aev.icon);
	}
}

} // namespace Features
