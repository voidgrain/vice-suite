#include "menu/FeaturesInternal.h"
#include "game/Vehicles.h"
#include "overlay/Overlay.h"
#include <pad.h>
#include <stdio.h>
#include <string.h>

using Engine::Op;

namespace Features {
namespace Detail {

namespace {
	const char* const kCatShort[VehicleCatalog::kCategoryCount] = {
		"Super", "Sports", "Muscle", "Sedan", "SUV", "Off-Road",
		"Bike", "Air", "Boat", "Service", "Truck"
	};

	void RenderVehicleRow(int model, bool showClass = false)
	{
		if (model < 0 || model >= kVehicleModelCount) return;
		const char* id = kVehicleModels[model].id;
		const char* name = kVehicleModels[model].name;
		char key[40];
		snprintf(key, sizeof(key), "veh:%s", id);
		const char* desc = g_st.replacePrevVeh
			? "Spawns ahead of you, replacing your previous vehicle."
			: "Spawns this vehicle right ahead of your current position.";
		const char* clsTag = nullptr;
		if (showClass) {
			int cat = VehicleCatalog::CategoryForModel(model);
			if (cat >= 0 && cat < VehicleCatalog::kCategoryCount) clsTag = kCatShort[cat];
		}
		if (Menu::Action(name, Off(), IconForModel(model), key, desc, true, Menu::BTN_NONE, clsTag)) {
			RequestVehicle(model);
		}
	}

	void CategoryListPage()
	{
		const VehicleCatalog::Category& cat = VehicleCatalog::kCategories[g_st.selectedCat];
		if (cat.count >= 8) Menu::SetLetterNav(true);
		for (int i = 0; i < cat.count; i++) {
			RenderVehicleRow(VehicleCatalog::kCategoryModels[cat.offset + i], false);
		}
	}

	void OpenCat0()  { g_st.selectedCat = 0;  CategoryListPage(); }
	void OpenCat1()  { g_st.selectedCat = 1;  CategoryListPage(); }
	void OpenCat2()  { g_st.selectedCat = 2;  CategoryListPage(); }
	void OpenCat3()  { g_st.selectedCat = 3;  CategoryListPage(); }
	void OpenCat4()  { g_st.selectedCat = 4;  CategoryListPage(); }
	void OpenCat5()  { g_st.selectedCat = 5;  CategoryListPage(); }
	void OpenCat6()  { g_st.selectedCat = 6;  CategoryListPage(); }
	void OpenCat7()  { g_st.selectedCat = 7;  CategoryListPage(); }
	void OpenCat8()  { g_st.selectedCat = 8;  CategoryListPage(); }
	void OpenCat9()  { g_st.selectedCat = 9;  CategoryListPage(); }
	void OpenCat10() { g_st.selectedCat = 10; CategoryListPage(); }

	const Menu::Page kCatPages[VehicleCatalog::kCategoryCount] = {
		OpenCat0, OpenCat1, OpenCat2, OpenCat3, OpenCat4, OpenCat5,
		OpenCat6, OpenCat7, OpenCat8, OpenCat9, OpenCat10
	};

	void CategoriesPage()
	{
		char badge[16];
		for (int i = 0; i < VehicleCatalog::kCategoryCount; i++) {
			snprintf(badge, sizeof(badge), "%d", VehicleCatalog::kCategories[i].count);
			Menu::Sub(VehicleCatalog::kCategories[i].name, kCatPages[i], kCatIcons[i], badge,
				"Open this class and press Cross on any model to spawn.");
		}
	}

	void AllVehiclesAZPage()
	{
		Menu::SetLetterNav(true);
		for (int i = 0; i < kVehicleModelCount; i++) {
			RenderVehicleRow(VehicleCatalog::kAllModelsAZ[i], true);
		}
	}

	void PinnedVehiclesPage()
	{
		int shown = 0;
		for (int i = 0; i < PinStore::PinCount(); i++) {
			const char* key = PinStore::PinKey(i);
			if (key[0] == 'v' && key[1] == 'e' && key[2] == 'h' && key[3] == ':') {
				int idx = FindVehicle(key + 4);
				if (idx >= 0) {
					RenderVehicleRow(idx, true);
					shown++;
				}
			}
		}
		if (shown == 0) Menu::Label("Press Square on any vehicle to pin", nullptr, Menu::ICON_PIN);
	}

	void RecentVehiclesPage()
	{
		if (g_st.recentCount == 0) {
			Menu::Label("No vehicles spawned yet", nullptr, Menu::ICON_CLOCK);
			return;
		}
		for (int i = 0; i < g_st.recentCount; i++) {
			RenderVehicleRow(g_st.recents[i], true);
		}
	}

	void VehicleStuntsEnginePage()
	{
		RenderCheatByKey("vjump");
		RenderCheatByKey("vstop");
		RenderCheatByKey("eng_on");
		RenderCheatByKey("eng_off");
	}
}

int CountPinnedVehicles()
{
	int n = 0;
	for (int i = 0; i < PinStore::PinCount(); i++) {
		const char* key = PinStore::PinKey(i);
		if (key[0] == 'v' && key[1] == 'e' && key[2] == 'h' && key[3] == ':') n++;
	}
	return n;
}

int FindVehicle(const char* name)
{
	for (int i = 0; i < kVehicleModelCount; i++) {
		if (StrEqCI(kVehicleModels[i].id, name) || StrEqCI(kVehicleModels[i].name, name)) {
			return i;
		}
	}
	return -1;
}

uint8_t IconForModel(int modelIndex)
{
	int cat = VehicleCatalog::CategoryForModel(modelIndex);
	if (cat >= 0 && cat < VehicleCatalog::kCategoryCount) return kCatIcons[cat];
	return Menu::ICON_CAR;
}

void RequestVehicle(int model)
{
	if (model < 0 || model >= kVehicleModelCount) return;
	Engine::Queue(Op::SpawnVehicle, model);

	int index = 0;
	while (index < g_st.recentCount && g_st.recents[index] != model) index++;
	if (index == State::kRecentLimit) index--;
	else if (index == g_st.recentCount) g_st.recentCount++;
	for (int i = index; i > 0; i--) g_st.recents[i] = g_st.recents[i - 1];
	g_st.recents[0] = model;

	if (g_st.closeOnSpawn) {
		Menu::Close(SCE_PAD_BUTTON_CROSS, true);
	}
}

bool RenderVehicleCheat(const char* key)
{
	const bool locked = Off();
	if (strcmp(key, "vgod") == 0) {
		if (Menu::Toggle("Vehicle god mode", &g_st.vehGodMode, locked, Menu::ICON_SHIELD, "vgod",
			"Current vehicle ignores crash, bullet, and fire damage.")) {
			Engine::SetVehGodMode(g_st.vehGodMode);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "vafix") == 0) {
		if (Menu::Toggle("Auto repair car", &g_st.vehAutoFix, locked, Menu::ICON_GEAR, "vafix",
			"Continuously repairs dents and engine wear while driving.")) {
			Engine::SetVehAutoFix(g_st.vehAutoFix);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "vnotrk") == 0) {
		if (Menu::Toggle("Auto-disable trackers", &g_st.autoRemoveTracker, locked, Menu::ICON_SHIELD, "vnotrk",
			"Automatically strips GPS trackers the moment you enter a stolen vehicle.")) {
			Engine::SetAutoRemoveTracker(g_st.autoRemoveTracker);
			SyncSavedCheats();
		}
		return true;
	}
	if (strcmp(key, "hboost") == 0) {
		if (Menu::Toggle("Horn boost", &g_st.hornBoost, locked, Menu::ICON_NITRO, "hboost",
			"Press L3 while driving for an instant speed burst.", Menu::BTN_L3)) {
			Engine::SetHornBoost(g_st.hornBoost);
			SyncSavedCheats();
		}
		return true;
	}

	const Engine::Status engSt = Engine::GetStatus();
	const bool vehLocked = locked || !engSt.inVeh;
	const char* needVehDesc = "Get into a vehicle to use this.";
	const char* needVehBadge = (!locked && !engSt.inVeh) ? "In car only" : nullptr;
	if (strcmp(key, "vfix") == 0) {
		if (Menu::Action("Repair vehicle", vehLocked, Menu::ICON_WRENCH, "vfix",
			engSt.inVeh ? "Fixes body damage, tires, and engine immediately." : needVehDesc,
			false, Menu::BTN_NONE, needVehBadge)) {
			Engine::Queue(Op::VehFix);
			Overlay::ShowToast("Vehicle", "Repaired to pristine", Menu::ICON_WRENCH);
		}
		return true;
	}
	if (strcmp(key, "vtrk") == 0) {
		bool hasTrk = engSt.inVeh && engSt.vehTracker != Engine::TRACKER_NONE;
		const char* trkBadge = needVehBadge ? needVehBadge
			: (engSt.inVeh ? Engine::TrackerKindName(engSt.vehTracker) : nullptr);
		const char* trkDesc = !engSt.inVeh ? needVehDesc
			: (hasTrk ? "Removes the active GPS tracker from your current vehicle."
			          : "No tracker detected on this vehicle. Press Cross to clear anyway.");
		if (Menu::Action("Disable vehicle tracker", vehLocked, Menu::ICON_SHIELD, "vtrk",
			trkDesc, false, Menu::BTN_NONE, trkBadge)) {
			Engine::Queue(Op::VehRemoveTracker);
		}
		return true;
	}
	if (strcmp(key, "vflip") == 0) {
		if (Menu::Action("Flip upright", vehLocked, Menu::ICON_FLIP, "vflip",
			engSt.inVeh ? "Sets your overturned vehicle cleanly back on its wheels." : needVehDesc,
			false, Menu::BTN_NONE, needVehBadge)) {
			Engine::Queue(Op::VehFlip);
		}
		return true;
	}
	if (strcmp(key, "vboost") == 0) {
		if (Menu::Action("Speed boost", vehLocked, Menu::ICON_BOLT, "vboost",
			engSt.inVeh ? "Launches your vehicle forward using Boost power." : needVehDesc,
			false, Menu::BTN_NONE, needVehBadge)) {
			Engine::Queue(Op::VehBoost);
		}
		return true;
	}
	if (strcmp(key, "vjump") == 0) {
		if (Menu::Action("Vehicle jump", vehLocked, Menu::ICON_JUMP, "vjump",
			engSt.inVeh ? "Launches your current vehicle straight upward." : needVehDesc,
			false, Menu::BTN_NONE, needVehBadge)) {
			Engine::Queue(Op::VehJump);
		}
		return true;
	}
	if (strcmp(key, "vstop") == 0) {
		if (Menu::Action("Instant stop", vehLocked, Menu::ICON_STOP, "vstop",
			engSt.inVeh ? "Zeroes your current vehicle velocity immediately." : needVehDesc,
			false, Menu::BTN_NONE, needVehBadge)) {
			Engine::Queue(Op::VehStop);
		}
		return true;
	}
	if (strcmp(key, "eng_on") == 0) {
		if (Menu::Action("Engine on", vehLocked, Menu::ICON_POWER, "eng_on",
			engSt.inVeh ? "Starts and keeps your current vehicle engine running." : needVehDesc,
			false, Menu::BTN_NONE, needVehBadge)) {
			Engine::Queue(Op::VehEngineOn);
		}
		return true;
	}
	if (strcmp(key, "eng_off") == 0) {
		if (Menu::Action("Engine off", vehLocked, Menu::ICON_POWER_OFF, "eng_off",
			engSt.inVeh ? "Cuts ignition on your current vehicle immediately." : needVehDesc,
			false, Menu::BTN_NONE, needVehBadge)) {
			Engine::Queue(Op::VehEngineOff);
		}
		return true;
	}
	if (key[0] == 'v' && key[1] == 'e' && key[2] == 'h' && key[3] == ':') {
		int idx = FindVehicle(key + 4);
		if (idx >= 0) {
			char label[56];
			snprintf(label, sizeof(label), "Spawn: %s", kVehicleModels[idx].name);
			int cat = VehicleCatalog::CategoryForModel(idx);
			const char* clsTag = (cat >= 0 && cat < VehicleCatalog::kCategoryCount) ? kCatShort[cat] : nullptr;
			if (Menu::Action(label, locked, IconForModel(idx), key,
				"Spawns your pinned vehicle right ahead of you.", true, Menu::BTN_NONE, clsTag)) {
				RequestVehicle(idx);
			}
			return true;
		}
	}
	return false;
}

void VehicleSpawnerPage()
{
	char recBadge[12], pinBadge[12];
	snprintf(recBadge, sizeof(recBadge), "%d", g_st.recentCount);
	snprintf(pinBadge, sizeof(pinBadge), "%d", CountPinnedVehicles());

	Menu::Sub("Browse by Class", CategoriesPage, Menu::ICON_GRID, "11",
		"Filter all 254 Leonida vehicles across 11 classes.");
	Menu::Sub("Recent Spawns", RecentVehiclesPage, Menu::ICON_CLOCK,
		g_st.recentCount > 0 ? recBadge : nullptr,
		"Quickly re-spawn your last 10 vehicles.");
	Menu::Sub("Pinned Vehicles", PinnedVehiclesPage, Menu::ICON_PIN,
		CountPinnedVehicles() > 0 ? pinBadge : nullptr,
		"Your starred favorite models saved across sessions.");
	Menu::Sub("All Vehicles (A-Z)", AllVehiclesAZPage, Menu::ICON_LIST, "254",
		"Full alphabetical catalog with D-Pad Left/Right jump.");
}

void VehicleCheatsPage()
{
	RenderCheatByKey("vfix");
	RenderCheatByKey("vtrk");
	RenderCheatByKey("vnotrk");
	RenderCheatByKey("vgod");
	RenderCheatByKey("vafix");
	RenderCheatByKey("hboost");
	RenderCheatByKey("vflip");
	RenderCheatByKey("vboost");
	Menu::Sub("Stunts & engine", VehicleStuntsEnginePage, Menu::ICON_SLIDERS, nullptr,
		"Vehicle jump, instant stop, and ignition controls.");
}

} // namespace Detail
} // namespace Features
