#include "menu/FeaturesInternal.h"
#include "overlay/Overlay.h"
#include <string.h>

using Engine::Op;

namespace Features {
namespace Detail {

namespace {
	void DisableNeverWantedForManualHeat()
	{
		if (!g_st.neverWanted) return;
		g_st.neverWanted = false;
		Engine::SetNeverWanted(false);
		SyncSavedCheats();
		Overlay::ShowToast("Never wanted", "Turned off to apply stars", Menu::ICON_EYE_OFF);
	}

	void CashAndStatsPage()
	{
		RenderCheatByKey("nomoney");
		RenderCheatByKey("maxstats");
		RenderCheatByKey("cash_zero");
	}
}

bool RenderPlayerChaosCheat(const char* key)
{
	const bool locked = Off();
	if (strcmp(key, "god") == 0) {
		if (Menu::Toggle("God mode", &g_st.godMode, locked, Menu::ICON_SHIELD, "god",
			"Invulnerable to gunfire, impacts, and explosions.")) {
			Engine::SetGodMode(g_st.godMode);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "heal") == 0) {
		if (Menu::Action("Full Restore", locked, Menu::ICON_HEART, "heal",
			"Restores full health, armour, and your current vehicle.")) {
			Engine::Queue(Op::HealRepair);
			Overlay::ShowToast("Full Restore", "Health, armour & vehicle restored", Menu::ICON_HEART);
		}
		return true;
	}
	if (strcmp(key, "nofall") == 0) {
		if (Menu::Toggle("No fall damage", &g_st.noFall, locked, Menu::ICON_PARACHUTE, "nofall",
			"Prevents injury and ragdoll death from high drops.")) {
			Engine::SetNoFall(g_st.noFall);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "stamina") == 0) {
		if (Menu::Toggle("Unlimited stamina", &g_st.infStamina, locked, Menu::ICON_STAMINA, "stamina",
			"Sprint, swim, and climb forever without draining stamina.")) {
			ApplyPatchToggle(&g_st.infStamina, Engine::SetInfStamina, Menu::ICON_STAMINA);
		}
		return true;
	}
	if (strcmp(key, "sjump") == 0) {
		if (Menu::Toggle("Super jump", &g_st.superJump, locked, Menu::ICON_JUMP, "sjump",
			"Boosts vertical leap height when jumping on foot.", Menu::BTN_SQUARE)) {
			Engine::SetSuperJump(g_st.superJump);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "ssprint") == 0) {
		if (Menu::Toggle("Super sprint", &g_st.superSprint, locked, Menu::ICON_SPRINT, "ssprint",
			"Greatly increases sprint speed while held on foot.", Menu::BTN_CROSS)) {
			Engine::SetSuperSprint(g_st.superSprint);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "moon") == 0) {
		if (Menu::Toggle("Moon gravity", &g_st.moonGravity, locked, Menu::ICON_MOON, "moon",
			"Low-gravity jumps and floaty vehicle air across Leonida.")) {
			Engine::SetMoonGravity(g_st.moonGravity);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "noclip") == 0) {
		if (Menu::Toggle("No-clip / free-fly", &g_st.noClip, locked, Menu::ICON_NOCLIP, "noclip",
			"Fly freely: Left Stick move, Right Stick turn, R2/L2 alt, L3 turbo.")) {
			Engine::SetNoClip(g_st.noClip);
		}
		return true;
	}
	if (strcmp(key, "maxstats") == 0) {
		if (Menu::Action("Max character stats", locked, Menu::ICON_TROPHY, "maxstats",
			"Maxes Strength, Cardio, Focus, Relationship & Criminal Profile.")) {
			Engine::Queue(Op::MaxStats);
		}
		return true;
	}
	if (strcmp(key, "cash_add") == 0) {
		if (Menu::Action("Add $250,000", locked, Menu::ICON_CASH, "cash_add",
			"Adds $250,000 straight to your active character's cash wallet.")) {
			Engine::Queue(Op::AddCash, 250000);
		}
		return true;
	}
	if (strcmp(key, "cash_zero") == 0) {
		if (Menu::Action("Reset cash ($0)", locked, Menu::ICON_CASH_OFF, "cash_zero",
			"Resets your active character's cash balance to $0.")) {
			Engine::Queue(Op::ResetCash);
		}
		return true;
	}
	if (strcmp(key, "nomoney") == 0) {
		if (Menu::Toggle("No money decrease", &g_st.noMoneyDec, locked, Menu::ICON_CASH, "nomoney",
			"Blocks cash spending so purchases never drain your wallet.")) {
			ApplyPatchToggle(&g_st.noMoneyDec, Engine::SetNoMoneyDecrease, Menu::ICON_CASH);
		}
		return true;
	}
	if (strcmp(key, "nw") == 0) {
		if (Menu::Toggle("Never wanted", &g_st.neverWanted, locked, Menu::ICON_EYE_OFF, "nw",
			"Keeps police heat locked at zero stars permanently.")) {
			Engine::SetNeverWanted(g_st.neverWanted);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "wzero") == 0) {
		if (Menu::Action("Clear wanted level", locked, Menu::ICON_STAR_OFF, "wzero",
			"Instantly drops all active police stars and pursuit.")) {
			g_st.wanted = 0;
			g_st.wantedHoldUntilMs = NowMs() + 900;
			Engine::Queue(Op::SetWanted, 0);
			Overlay::ShowToast("Wanted level", "Cleared to 0 stars", Menu::ICON_STAR_OFF);
		}
		return true;
	}
	if (strcmp(key, "infammo") == 0) {
		if (Menu::Toggle("Infinite ammo & no reload", &g_st.infAmmo, locked, Menu::ICON_INFINITY, "infammo",
			"Never lose clip or reserve rounds when firing any weapon.")) {
			ApplyPatchToggle(&g_st.infAmmo, Engine::SetInfAmmo, Menu::ICON_INFINITY);
		}
		return true;
	}
	if (strcmp(key, "shockwave") == 0) {
		if (Menu::Action("Vehicle shockwave", locked, Menu::ICON_SHOCKWAVE, "shockwave",
			"Launches all nearby traffic vehicles outward and skyward safely.")) {
			Engine::Queue(Op::VehShockwave);
		}
		return true;
	}
	if (strcmp(key, "exp_fwd") == 0) {
		if (Menu::Action("Explode 10 m ahead", locked, Menu::ICON_EXPLOSION, "exp_fwd",
			"Detonates an explosion 10 metres in front of you.")) {
			Engine::Queue(Op::ExplodeAhead, g_st.explodeType);
			Overlay::ShowToast("Explosion", "Triggered 10 m ahead", Menu::ICON_EXPLOSION);
		}
		return true;
	}
	if (strcmp(key, "exp_vehs") == 0) {
		if (Menu::Action("Explode nearby vehicles", locked, Menu::ICON_FLAME, "exp_vehs",
			"Detonates surrounding traffic vehicles except yours.")) {
			Engine::Queue(Op::ExplodeNearbyVehs);
			Overlay::ShowToast("Nearby vehicles", "Detonated", Menu::ICON_FLAME);
		}
		return true;
	}
	if (strcmp(key, "meteor") == 0) {
		if (Menu::Toggle("Meteor shower", &g_st.meteorShower, locked, Menu::ICON_METEOR, "meteor",
			"Rains fiery blasts around your area continuously."))
			Engine::SetMeteorShower(g_st.meteorShower);
		return true;
	}
	if (strcmp(key, "bhole") == 0) {
		if (Menu::Toggle("Black hole vehicles", &g_st.blackHole, locked, Menu::ICON_VORTEX, "bhole",
			"Pulls nearby vehicles into a swirling gravity vortex."))
			Engine::SetBlackHole(g_st.blackHole);
		return true;
	}
	if (strcmp(key, "clone") == 0) {
		if (Menu::Action("Spawn player clone", locked, Menu::ICON_CLONE, "clone",
			"Spawns an autonomous lookalike copy beside you.")) {
			Engine::Queue(Op::SpawnClone);
			Overlay::ShowToast("Player clone", "Spawned nearby", Menu::ICON_CLONE);
		}
		return true;
	}
	return false;
}

void PinnedPage()
{
	if (const char* lock = Engine::LockReason()) {
		Menu::Label("Locked", lock, Menu::ICON_SHIELD, "Load into Story Mode to unlock cheats.");
	}
	for (int i = 0; i < PinStore::PinCount(); i++) {
		RenderCheatByKey(PinStore::PinKey(i));
	}
}

void PlayerPage()
{
	if (const char* lock = Engine::LockReason()) {
		Menu::Label("Locked", lock, Menu::ICON_SHIELD, "Load into Story Mode to unlock cheats.");
	}
	if (NowMs() >= g_st.wantedHoldUntilMs) {
		int liveW = Engine::GetStatus().wanted;
		if (liveW >= 0 && liveW <= 6) g_st.wanted = liveW;
	}

	Menu::Section("ESSENTIALS");
	RenderCheatByKey("god");
	RenderCheatByKey("infammo");
	RenderCheatByKey("nw");
	RenderCheatByKey("wzero");
	if (Menu::Int("Set wanted level", &g_st.wanted, 0, 6, 1, Off(), Menu::ICON_STAR, "%d", nullptr,
		Menu::INT_STARS, "Adjust active heat level (0-6 stars) with D-Pad Left and Right.")) {
		if (g_st.wanted > 0) DisableNeverWantedForManualHeat();
		g_st.wantedHoldUntilMs = NowMs() + 900;
		Engine::Queue(Op::SetWanted, g_st.wanted);
	}
	RenderCheatByKey("heal");

	Menu::Section("MOVEMENT & ABILITIES");
	RenderCheatByKey("stamina");
	RenderCheatByKey("nofall");
	RenderCheatByKey("noclip");
	RenderCheatByKey("ssprint");
	RenderCheatByKey("sjump");
	RenderCheatByKey("moon");

	Menu::Section("MONEY & STATS");
	RenderCheatByKey("cash_add");
	Menu::Sub("Cash & stats options", CashAndStatsPage, Menu::ICON_TROPHY, nullptr,
		"No money decrease, max character stats, and reset cash.");
}

void ChaosPage()
{
	RenderCheatByKey("shockwave");
	RenderCheatByKey("exp_fwd");
	RenderCheatByKey("exp_vehs");
	RenderCheatByKey("meteor");
	RenderCheatByKey("bhole");
	RenderCheatByKey("clone");
	Menu::Int("Explosion type", &g_st.explodeType, 0, 20, 1, Off(), Menu::ICON_BOMB, "#%d", nullptr,
		Menu::INT_SLIDER, "Selects explosion preset ID for Explode 10 m ahead.");
}

} // namespace Detail
} // namespace Features
