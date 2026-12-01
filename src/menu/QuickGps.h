#pragma once
#include "game/Engine.h"
#include <stdint.h>

namespace QuickGps {

constexpr int kMaxRows = 16;
constexpr int kMaxVis  = 5;

struct RowView {
	bool present;
	bool selected;
	uint8_t cat;
	uint8_t icon;
	uint8_t accentRgb[3];
	char title[28];      // Primary 44px label ("Mod Shop", "Ammu-Nation", or "Saved Slot 1")
	char subtitle[44];   // Secondary 36px real place name ("Mitchel Auto Center", "Guns Aplenty!")
	char distStr[16];    // Right-aligned 44px distance ("304 m", "1.2 km")
	int spotIdx;
	int spotCount;
};

struct View {
	bool open;
	bool nativeWaypointActive;
	int opacity;

	uint8_t activeGroup; // Engine::NavGroup (0=ALL, 1=STORY, 2=SERVICES, 3=SHOPS, 4=SAVED)
	int rowCount;
	int selRow;          // 0..rowCount-1
	int scroll;          // top visible row index (0..max(0, rowCount - kMaxVis))

	char contextTag[16];
	uint8_t contextRgb[3];

	RowView rows[kMaxRows];

	uint32_t rev;
};

void Tick();
bool IsOpen();
void Close(uint32_t releaseMask = 0);
void FormatDist(float distM, char* out, int cap);

} // namespace QuickGps
