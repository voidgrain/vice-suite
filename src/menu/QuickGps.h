#pragma once
#include "game/Engine.h"
#include <stdint.h>

namespace QuickGps {

struct SlotView {
	bool present;
	bool isCenter;
	bool isFar;
	bool hasActiveRoute;
	uint8_t cat;
	uint8_t group;
	uint8_t icon;
	uint8_t accentRgb[3];
	char label[20];
	char name[40];
	char place[32];
	char distStr[16];
	char shortDist[12];
	char etaStr[12];
	int spotIdx;
	int spotCount;
	int16_t relDeg;
};

struct CompassDot {
	int16_t relDeg;
	uint8_t rgb[3];
	bool selected;
};

struct View {
	bool open;
	bool showCap;
	bool nativeBlipsReady;
	bool nativeWaypointReady;
	bool routeActive;
	int opacity;

	float headingDeg;
	int catCount;
	int selCat;
	uint8_t selGroup;
	char contextTag[16];
	uint8_t contextRgb[3];
	int16_t lockRelDeg;
	int8_t lastSlideDir;
	uint32_t slideSeq;

	SlotView slots[5]; // 0=-2(farL), 1=-1(L), 2=0(Center Lens), 3=+1(R), 4=+2(farR)

	int dotCount;
	CompassDot dots[Engine::NAV_CAT_COUNT];

	Engine::ActiveRoute route;
	char routeDistStr[16];
	char routeEtaStr[12];
	uint8_t routeProg255;

	uint32_t rev;
};

void Tick();
bool IsOpen();
void Close(uint32_t releaseMask = 0);
void FormatDist(float distM, char* out, int cap, bool compact);
void FormatEta(uint16_t etaSec, char* out, int cap);

} // namespace QuickGps
