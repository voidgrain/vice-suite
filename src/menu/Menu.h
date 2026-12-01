#pragma once
#include <stdint.h>

namespace Menu {

typedef void (*Page)();
typedef bool (*ActiveCheck)();

enum Icon : uint8_t {
	ICON_NONE      = 0,
	ICON_USER      = 1,
	ICON_SHIELD    = 2,
	ICON_HEART     = 3,
	ICON_BOLT      = 4,
	ICON_STAR      = 5,
	ICON_CROSSHAIR = 6,
	ICON_CAR       = 7,
	ICON_SLIDERS   = 8,
	ICON_WRENCH    = 9,
	ICON_FLIP      = 10,
	ICON_GAUGE     = 11,
	ICON_GLOBE     = 12,
	ICON_CLOCK     = 13,
	ICON_CLOUD     = 14,
	ICON_PIN       = 15,
	ICON_CHECK     = 16,
	ICON_PLUS      = 17,
	ICON_MINUS     = 18,
	ICON_PARACHUTE = 19,
	ICON_JUMP      = 20,
	ICON_SPRINT    = 21,
	ICON_EYE_OFF   = 22,
	ICON_STAR_OFF  = 23,
	ICON_EXPLOSION = 24,
	ICON_BOMB      = 25,
	ICON_FLAME     = 26,
	ICON_METEOR    = 27,
	ICON_VORTEX    = 28,
	ICON_CLONE     = 29,
	ICON_GRID      = 30,
	ICON_LIST      = 31,
	ICON_SWAP      = 32,
	ICON_GEAR      = 33,
	ICON_STOP      = 34,
	ICON_POWER     = 35,
	ICON_POWER_OFF = 36,
	ICON_SNOWFLAKE = 37,
	ICON_COMPASS   = 38,
	ICON_ARROW_FWD = 39,
	ICON_ARROW_UP  = 40,
	ICON_SUPERCAR  = 41,
	ICON_MUSCLE    = 42,
	ICON_SEDAN     = 43,
	ICON_SUV       = 44,
	ICON_OFFROAD   = 45,
	ICON_BIKE      = 46,
	ICON_AIRCRAFT  = 47,
	ICON_BOAT      = 48,
	ICON_SIREN     = 49,
	ICON_TRUCK     = 50,
	ICON_SUN       = 51,
	ICON_FAST_FWD  = 52,
	ICON_DASH      = 53,
	ICON_NITRO     = 54,
	ICON_BOOKMARK  = 55,
	ICON_CASH      = 56,
	ICON_CASH_OFF  = 57,
	ICON_AMMO      = 58,
	ICON_INFINITY  = 59,
	ICON_NOCLIP    = 60,
	ICON_STAMINA   = 61,
	ICON_TROPHY    = 62,
	ICON_MOON      = 63,
	ICON_SHOCKWAVE = 64,
	ICON_SEASON    = 65,
	ICON_EYE       = 66,
	ICON_SAVE      = 67,
	ICON_HOME      = 68,
	ICON_BAG       = 69,
	ICON_SHIRT     = 70,
	ICON_GAS       = 71,
	ICON_SCISSORS  = 72,
	ICON_HOSPITAL  = 73,
	ICON_MUSIC     = 74,
	ICON_FLAG      = 75
};

enum ButtonHint : uint8_t {
	BTN_NONE   = 0,
	BTN_CROSS  = 1,
	BTN_CIRCLE = 2,
	BTN_SQUARE = 3,
	BTN_L3     = 4
};

enum IntStyle : uint8_t {
	INT_PLAIN  = 0,
	INT_STARS  = 1,
	INT_SLIDER = 2
};

enum SlotResult : uint8_t {
	SLOT_NONE     = 0,
	SLOT_CROSS    = 1,
	SLOT_TRIANGLE = 2,
	SLOT_SQUARE   = 3
};

struct Item {
	char text[56];
	char value[28];
	char desc[92];
	char pinKey[40];
	char crossLabel[16];
	uint8_t icon;
	uint8_t keyBtn;
	uint8_t intStyle;
	int16_t intVal;
	int16_t intMin;
	int16_t intMax;
	bool disabled;
	bool pinned;
	bool isSection;
	bool activeVal;
	bool hasChevron;
	bool isToggle;
	bool isInt;
	bool isSpawn;
	bool hasTriSave;
	bool hasSqClear;
	bool confirming;
};

struct TabInfo {
	char title[40];
	uint8_t icon;
	bool active;
	bool hasActiveCheats;
};

void ClearTabs();
void AddTab(const char* title, const char* subtitle, Page page, uint8_t icon,
	ActiveCheck hasActive = nullptr, bool autoHideEmpty = false);

void Tick();
bool IsOpen();
void Close(uint32_t releaseMask = 0, bool resetPosition = false);

bool Action(const char* text, bool disabled = false, uint8_t icon = ICON_NONE,
	const char* pinKey = nullptr, const char* desc = nullptr, bool isSpawn = false,
	uint8_t keyBtn = BTN_NONE, const char* badge = nullptr);
bool ConfirmAction(const char* text, const char* confirmText, bool disabled = false,
	uint8_t icon = ICON_NONE, const char* pinKey = nullptr, const char* desc = nullptr);
SlotResult SlotAction(const char* text, bool occupied, bool disabled = false,
	uint8_t icon = ICON_NONE, const char* badge = nullptr, const char* desc = nullptr);
bool Toggle(const char* text, bool* value, bool disabled = false, uint8_t icon = ICON_NONE,
	const char* pinKey = nullptr, const char* desc = nullptr, uint8_t keyBtn = BTN_NONE);
bool Int(const char* text, int* value, int min, int max, int step = 1, bool disabled = false,
	uint8_t icon = ICON_NONE, const char* fmt = nullptr, const char* zeroLabel = nullptr,
	uint8_t style = INT_PLAIN, const char* desc = nullptr);
bool Choice(const char* text, int* value, const char* const* labels, int count,
	bool disabled = false, uint8_t icon = ICON_NONE, const char* desc = nullptr);
void Sub(const char* text, Page page, uint8_t icon = ICON_NONE, const char* badge = nullptr,
	const char* desc = nullptr);
void Section(const char* text);
void Label(const char* text, const char* value = nullptr, uint8_t icon = ICON_NONE,
	const char* desc = nullptr);

void SetLetterNav(bool on = true);
bool LetterNav();

int VisibleTabCount();
void GetVisibleTab(int visIdx, TabInfo* out);

int Depth();
const char* CurrentTitle();
const char* SubTitle();
int ItemCount();
const Item& GetItem(int i);
int Selected();
int ScrollFirst();
void SetScrollFirst(int first);
int8_t DeniedShakeOffset();

}
