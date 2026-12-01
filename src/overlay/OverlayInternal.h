#pragma once
#include "overlay/Overlay.h"
#include "overlay/HdrLut.h"
#include "menu/Menu.h"
#include "menu/QuickGps.h"
#include "core/PinStore.h"
#include <kernel.h>
#include <stdint.h>

namespace Overlay {
namespace Detail {

// Display: 3840x2160, 64 KB tiles of 128x128 pixels
constexpr uint32_t kBlocksPerRow = 30;
constexpr uint64_t kBufferBytes  = 0x1FE0000;

inline uint64_t TiledOffset(uint32_t x, uint32_t y)
{
	uint32_t o =
		((x & 3) << 2) | ((y & 7) << 4) | (((x >> 2) & 1) << 7) |
		((((x >> 3) ^ (y >> 3)) & 1) << 8) | ((((x >> 4) ^ (y >> 4)) & 1) << 9) |
		((((x >> 6) ^ (y >> 5)) & 1) << 10) | ((((x >> 5) ^ (y >> 6)) & 1) << 11) |
		(((y >> 3) & 1) << 12) | (((x >> 4) & 1) << 13) | (((y >> 6) & 1) << 14) |
		(((x >> 6) & 1) << 15);
	uint64_t block = (uint64_t)(y >> 7) * kBlocksPerRow + (x >> 7);
	return (block << 16) | o;
}

// 4K Panel Layout (symmetric 52px padding, right-aligned to native GTA VI 56px HUD rail)
constexpr uint32_t kW           = 916;
constexpr uint32_t kX           = 3840 - 56 - kW; // 2868
constexpr uint32_t kY           = 416;            // clears top-right HUD (wanted/ammo/weapon)
constexpr uint32_t kCornerR     = 28;
constexpr uint32_t kHeaderH     = 168;
constexpr uint32_t kTabBarH     = 104;
constexpr uint32_t kAzBarH      = 72;
constexpr uint32_t kSecH        = 62;
constexpr uint32_t kRowH        = 98;
constexpr uint32_t kContentPadY = 20;
constexpr uint32_t kScrollFadeH = 96;
constexpr uint32_t kMaxBodyH    = 736; // 168+104+736+104 = 1112 (fits 7 Vehicle rows without scroll)
constexpr uint32_t kMaxBodyAzH  = 664; // 168+104+72+664+104 = 1112
constexpr uint32_t kDescH       = 104;
constexpr uint32_t kPromptZoneH = 88;
constexpr uint32_t kMaxCardH    = 1120;
constexpr uint32_t kMaxH        = kMaxCardH + kPromptZoneH; // 1208
constexpr uint32_t kShadowR     = 16;

constexpr int kMaxVis  = 16;
constexpr int kMaxTabs = 8;
constexpr int kPadL    = 52;
constexpr int kPadR    = 52;

constexpr uint32_t kBlockCols     = kW / 4;
constexpr uint32_t kMaxBlockRows  = kMaxH / 8;
constexpr uint32_t kMaxBlockCount = kBlockCols * kMaxBlockRows;

static_assert(kW % 4 == 0 && kMaxH % 8 == 0, "panel dimensions aligned");
static_assert(kX % 4 == 0 && kY % 8 == 0, "panel origin aligned");
static_assert(kX + kW <= 3840 && kY + kMaxH <= 2160, "panel fits 4K");

// Bottom-right Frosted Toast
constexpr uint32_t kToastW        = 656;
constexpr uint32_t kToastH        = 160;
constexpr uint32_t kToastX        = 3840 - 56 - kToastW; // 3128
constexpr uint32_t kToastY        = 1944;
constexpr uint32_t kToastR        = kCornerR;
constexpr uint32_t kToastCols     = kToastW / 4;
constexpr uint32_t kToastRows     = kToastH / 8;
constexpr uint32_t kToastBlocks   = kToastCols * kToastRows;
constexpr uint64_t kPanelFadeInMs   = 110;
constexpr uint64_t kPanelFadeOutMs  = 85;
constexpr uint64_t kToastDurationMs = 2700;
constexpr uint64_t kToastFadeInMs   = 110;
constexpr uint64_t kToastFadeMs     = 280;

// Bottom-right Frosted Speedometer Pill
constexpr uint32_t kSpeedoW      = 248;
constexpr uint32_t kSpeedoH      = 120;
constexpr uint32_t kSpeedoX      = 3840 - 56 - kSpeedoW; // 3536
constexpr uint32_t kSpeedoY      = 2160 - 56 - kSpeedoH; // 1984
constexpr uint32_t kToastStackedY = kSpeedoY - 32 - kToastH; // 1792 (32px cleanly above speedo, zero shadow overlap)
constexpr uint32_t kSpeedoR      = kCornerR;
constexpr uint32_t kSpeedoCols   = kSpeedoW / 4;
constexpr uint32_t kSpeedoRows   = kSpeedoH / 8;
constexpr uint32_t kSpeedoBlocks = kSpeedoCols * kSpeedoRows;

// Bottom-left Quick GPS Optical Lens Carousel (flush on native GTA VI 604px minimap rail, shares g_fgCache & g_panelBlur)
constexpr uint32_t kQgpsW        = 604;
constexpr uint32_t kQgpsX        = 64;   // matches minimap x = 64..668
constexpr uint32_t kQgpsCardH    = 248;  // 44px live compass + 148px 5-slot optical ribbon + 56px dot rail
constexpr uint32_t kQgpsPromptH  = 56;   // floating prompt strip clearing minimap N badge
constexpr uint32_t kQgpsTotalH   = kQgpsCardH + kQgpsPromptH; // 304
constexpr uint32_t kQgpsY        = 1440; // bottom = 1744 (24px cleanly above minimap y=1768 & N badge)
constexpr uint32_t kQgpsCols     = kQgpsW / 4;          // 151
constexpr uint32_t kQgpsCardRows = kQgpsCardH / 8;      // 31
constexpr uint32_t kQgpsRows     = kQgpsTotalH / 8;     // 38
constexpr uint32_t kQgpsBlocks   = kQgpsCols * kQgpsRows;

// Bottom-left Auto-Collapsed Ambient Route Cap (shares g_fgCache & g_panelBlur when menu & Quick GPS closed)
constexpr uint32_t kCapW         = kQgpsW; // 604
constexpr uint32_t kCapX         = kQgpsX; // 64
constexpr uint32_t kCapH         = 64;
constexpr uint32_t kCapY         = 1680;   // bottom = 1744 (exact same rail as Quick GPS, clears N badge)
constexpr uint32_t kCapCols      = kCapW / 4;
constexpr uint32_t kCapRows      = kCapH / 8;
constexpr uint32_t kCapBlocks    = kCapCols * kCapRows;

static_assert(kQgpsW % 4 == 0 && kQgpsCardH % 8 == 0 && kQgpsTotalH % 8 == 0, "qgps aligned");
static_assert(kQgpsX % 4 == 0 && kQgpsY % 8 == 0 && kCapY % 8 == 0 && kCapH % 8 == 0, "qgps origin aligned");
static_assert(kQgpsBlocks <= kMaxBlockCount && kCapBlocks <= kMaxBlockCount, "qgps fits inside shared g_fgCache");

// Smooth 64x64 blur grids
constexpr uint32_t kBlurStep    = 64;
constexpr int kBlurW            = (int)(kW / kBlurStep) + 3;          // 16
constexpr int kBlurH            = (int)(kMaxCardH / kBlurStep) + 3;   // 20
constexpr int kQgpsBlurW        = (int)(kQgpsW / kBlurStep) + 3;      // 12
constexpr int kQgpsBlurH        = (int)(kQgpsCardH / kBlurStep) + 3;  // 6
constexpr int kCapBlurW         = kQgpsBlurW;                         // 12
constexpr int kCapBlurH         = (int)(kCapH / kBlurStep) + 3;       // 4
constexpr int kToastBlurW       = (int)(kToastW / kBlurStep) + 3;     // 13
constexpr int kToastBlurH       = (int)(kToastH / kBlurStep) + 3;     // 5
constexpr int kSpeedoBlurW      = (int)(kSpeedoW / kBlurStep) + 3;    // 6
constexpr int kSpeedoBlurH      = (int)(kSpeedoH / kBlurStep) + 3;    // 4

static_assert(kQgpsBlurW * kQgpsBlurH <= kBlurW * kBlurH, "qgps blur fits shared g_panelBlur");
static_assert(kCapBlurW * kCapBlurH <= kBlurW * kBlurH, "cap blur fits shared g_panelBlur");

// Sentinel pixels placed across top, middle & bottom of panel, and top & bottom of toast, speedo & qgps
// so we detect when the GPU has completely finished sweeping the region (0/N matches = clean, N/N = intact).
inline const uint32_t kSentX[6]       = { 120, 796, 12, 908, 120, 796 };
inline const uint32_t kSentTopY       = 8;
inline const uint32_t kSentMidY       = 320;
inline const uint32_t kToastSentX[4]  = { 160, 520, 160, 520 };
inline const uint32_t kToastSentY[4]  = { 6, 6, kToastH - 6, kToastH - 6 };
inline const uint32_t kSpeedoSentX[4] = { 60, 188, 60, 188 };
inline const uint32_t kSpeedoSentY[4] = { 6, 6, kSpeedoH - 6, kSpeedoH - 6 };
inline const uint32_t kQgpsSentX[4]   = { 120, 484, 120, 484 };
inline const uint32_t kQgpsSentY[4]   = { 6, 6, kQgpsCardH - 6, kQgpsCardH - 6 };
inline const uint32_t kCapSentY[4]    = { 6, 6, kCapH - 6, kCapH - 6 };

enum FontKind {
	FONT_MAIN  = 0,
	FONT_TITLE = 1,
	FONT_SMALL = 2,
	FONT_COND  = 3,
	FONT_MICRO = 4
};

struct Palette {
	uint8_t bgTop[3], bgBot[3];
	uint8_t border[3], accent[3], accentDark[3];
	uint8_t selL[3], selR[3];
	uint8_t textLight[3], textDark[3], textDim[3];
	uint8_t amber[3], amberDark[3];
};

// Native GTA VI Plum-Slate palette
inline const Palette kPalette = {
	{ 42, 40, 54 },    // bgTop (#2A2836)
	{ 33, 31, 44 },    // bgBot (#211F2C)
	{ 74, 72, 90 },    // subtle hairline rim
	{ 230, 130, 164 }, // rose-pink VI monogram & accent (#E682A4)
	{ 207, 70, 118 },  // darker rose-pink dot on light focus bar (#CF4676)
	{ 248, 247, 252 }, // selL (#F8F7FC)
	{ 227, 225, 236 }, // selR (#E3E1EC)
	{ 242, 241, 247 }, // textLight (#F2F1F7)
	{ 22, 21, 30 },    // textDark (#16151E)
	{ 152, 150, 168 }, // textDim
	{ 240, 196, 90 },  // Rockstar amber (#F0C45A)
	{ 216, 159, 34 },  // deeper amber on white bar (#D89F22)
};

struct Snapshot {
	bool open;
	bool selPinnable, selPinned, selDisabled;
	bool selIsToggle, selIsInt, selIsSpawn;
	bool selHasTriSave, selHasSqClear, selConfirming;
	bool letterNav;
	int opacity;
	uint32_t rev;

	int tabCount;
	Menu::TabInfo tabs[kMaxTabs];
	char title[48];
	char subTitle[48];
	char counter[24];
	char desc[92];
	char selCrossLbl[16];
	uint32_t counterW;

	int azCount;
	char azChars[10];
	int azActive;

	int depth;
	int count, selected, first;
	int selPos, selTotal, visSel;
	Menu::Item items[kMaxVis];
	uint32_t valueW[kMaxVis];
	int16_t  rowY[kMaxVis];
	uint16_t rowH[kMaxVis];

	uint32_t scrollPx, maxScroll, contentH, viewH;
	uint8_t  fadeTopStrength, fadeBotStrength;
	int16_t  selBarY;
	int16_t  tabBarX0, tabBarX1;
	int8_t   selShakeX;
	uint32_t bodyTop, bodyBot, cardH, activeH;
};

struct ToastState {
	char title[44];
	char subtitle[64];
	char credit[32];
	uint8_t icon;
	bool amberDot, isWelcome, isTrackerPrompt, skipFadeIn;
	uint32_t rev;
	uint64_t startMs, untilMs;
};

template <int kCells>
struct BlurState {
	uint32_t out[kCells];
	uint32_t spatial[kCells];
	uint32_t tmp[kCells];
	uint16_t accumR[kCells];
	uint16_t accumG[kCells];
	uint16_t accumB[kCells];
	bool     captured;
	bool     hasPrevCand;
	uint32_t avgLuma;
	uint32_t prevCandLuma;
	uint8_t  pendingBlackCount;
	uint8_t  stableFrames;
	uint64_t lastCaptureMs;

	void Reset()
	{
		captured = false;
		hasPrevCand = false;
		avgLuma = 0;
		prevCandLuma = 0;
		pendingBlackCount = 0;
		stableFrames = 0;
		lastCaptureMs = 0;
	}
};

// Shared overlay state (defined in Overlay.cpp)
extern Snapshot g_snap;
extern Snapshot g_nextSnap;
extern ToastState g_toast;

extern BlurState<kBlurW * kBlurH>             g_panelBlur;
extern BlurState<kToastBlurW * kToastBlurH>   g_toastBlur;
extern BlurState<kSpeedoBlurW * kSpeedoBlurH> g_speedoBlur;

extern uint32_t g_tileOffs[kMaxBlockCount];
extern uint32_t g_qgpsTileOffs[kQgpsBlocks];
extern uint32_t g_capTileOffs[kCapBlocks];
extern uint32_t g_toastTileOffs[kToastBlocks];
extern uint32_t g_toastStackedTileOffs[kToastBlocks];
extern uint32_t g_speedoTileOffs[kSpeedoBlocks];
extern uint32_t* g_fgCache;
extern uint32_t* g_toastCache;
extern uint32_t* g_speedoCache;

extern QuickGps::View g_qgps;
extern bool     g_qgpsCacheValid;
extern bool     g_qgpsClosing;
extern uint64_t g_qgpsOpenStartMs;
extern uint64_t g_qgpsCloseStartMs;
extern uint32_t g_qgpsSentPx[2];
extern uint64_t g_qgpsFadeSeq[2];

extern uint8_t g_cornerCov[kCornerR * kCornerR];
extern uint8_t g_cornerRim[kCornerR * kCornerR];
extern uint32_t g_hdrR[256];
extern uint32_t g_hdrG[256];
extern uint32_t g_hdrB[256];

struct DrawStats {
	uint64_t blurUs;
	uint64_t cardUs;
	uint64_t cornersUs;
	uint64_t promptsUs;
	uint64_t shadowUs;
	uint64_t rebuildUs;
};

extern bool     g_cacheValid;
extern bool     g_toastCacheValid;
extern bool     g_speedoCacheValid;
extern bool     g_closing;
extern uint64_t g_closeStartMs;
extern uint32_t g_sentinelPx[2];
extern uint32_t g_sentBotY[2];
extern uint32_t g_toastSentPx[2];
extern uint32_t g_toastSentY[2];
extern uint32_t g_speedoSentPx[2];
extern uint64_t g_toastDrawSeq[2];
extern uint32_t g_toastDrawRev[2];
extern uint64_t g_speedoDrawSeq[2];
extern uint32_t g_toastCachedRev;
extern int      g_speedoCachedVal;
extern uint64_t g_openStartMs;
extern uint64_t g_panelFadeSeq[2];

extern uint64_t g_buffers[2];
extern bool     g_writable[2];
extern bool     g_readable[2];
extern bool     g_hdrMode;
extern uint32_t g_hdrAlphaBits;

inline uint64_t NowMs() { return sceKernelGetProcessTime() / 1000; }

inline char ToUpperCh(char c)
{
	return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

inline uint8_t OpacityToTintAlpha(int opacity)
{
	if (opacity >= 100) return 242u;
	if (opacity < 20) opacity = 20;
	if (opacity >= 80) {
		// 80..100 -> 209..242 (exact match to default 80% = 209)
		return (uint8_t)(209u + (((uint32_t)(opacity - 80) * 33u + 10u) / 20u));
	}
	// 20..80 -> 52..209 (~20%..82% frosted glass tint)
	return (uint8_t)(52u + (((uint32_t)(opacity - 20) * 157u + 30u) / 60u));
}

// Dual SDR (RGBA8) / HDR (A2B10G10R10 BT.2020 PQ) pixel codec
inline uint32_t PackRgb(uint8_t r, uint8_t g, uint8_t b)
{
	return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | 0xFF000000u;
}

inline uint32_t PackHdrRgb(uint8_t r8, uint8_t g8, uint8_t b8)
{
	uint32_t lr = HdrLut::kSrgb8ToLin12[r8];
	uint32_t lg = HdrLut::kSrgb8ToLin12[g8];
	uint32_t lb = HdrLut::kSrgb8ToLin12[b8];
	uint32_t r20 = (lr * 642u + lg * 337u + lb *  45u + 512u) >> 10;
	uint32_t g20 = (lr *  71u + lg * 941u + lb *  12u + 512u) >> 10;
	uint32_t b20 = (lr *  17u + lg *  90u + lb * 917u + 512u) >> 10;
	if (r20 > 4095u) r20 = 4095u;
	if (g20 > 4095u) g20 = 4095u;
	if (b20 > 4095u) b20 = 4095u;
	uint32_t r10 = HdrLut::kLin12ToPq10[r20];
	uint32_t g10 = HdrLut::kLin12ToPq10[g20];
	uint32_t b10 = HdrLut::kLin12ToPq10[b20];
	return r10 | (g10 << 10) | (b10 << 20) | g_hdrAlphaBits;
}

inline uint32_t PackFbRgb(uint8_t r8, uint8_t g8, uint8_t b8)
{
	return g_hdrMode ? PackHdrRgb(r8, g8, b8) : PackRgb(r8, g8, b8);
}

inline void UnpackFbRgb(uint32_t raw, uint32_t* r8, uint32_t* g8, uint32_t* b8)
{
	if (g_hdrMode) {
		*r8 = HdrLut::kPq10ToSrgb8[raw & 0x3FFu];
		*g8 = HdrLut::kPq10ToSrgb8[(raw >> 10) & 0x3FFu];
		*b8 = HdrLut::kPq10ToSrgb8[(raw >> 20) & 0x3FFu];
	} else {
		*r8 = raw & 0xFFu;
		*g8 = (raw >> 8) & 0xFFu;
		*b8 = (raw >> 16) & 0xFFu;
	}
}

inline uint32_t Div255Round(uint32_t v)
{
	uint32_t t = v + 128u;
	return (t + (t >> 8)) >> 8;
}

inline uint32_t BlendFbPx(uint32_t dstPx, uint32_t srcPx, uint8_t a)
{
	if (a == 0) return dstPx;
	if (a == 255) return srcPx;
	uint32_t inv = 255u - a;
	if (g_hdrMode) {
		uint32_t r = Div255Round((dstPx & 0x3FFu) * inv + (srcPx & 0x3FFu) * a);
		uint32_t g = Div255Round(((dstPx >> 10) & 0x3FFu) * inv + ((srcPx >> 10) & 0x3FFu) * a);
		uint32_t b = Div255Round(((dstPx >> 20) & 0x3FFu) * inv + ((srcPx >> 20) & 0x3FFu) * a);
		return r | (g << 10) | (b << 20) | g_hdrAlphaBits;
	}
	uint8_t r = (uint8_t)Div255Round((dstPx & 0xFFu) * inv + (srcPx & 0xFFu) * a);
	uint8_t g = (uint8_t)Div255Round(((dstPx >> 8) & 0xFFu) * inv + ((srcPx >> 8) & 0xFFu) * a);
	uint8_t b = (uint8_t)Div255Round(((dstPx >> 16) & 0xFFu) * inv + ((srcPx >> 16) & 0xFFu) * a);
	return PackRgb(r, g, b);
}

inline uint32_t MakeSentinelFb(uint32_t tag6)
{
	if (g_hdrMode) {
		uint32_t base = PackHdrRgb(kPalette.bgTop[0], kPalette.bgTop[1], kPalette.bgTop[2]);
		uint32_t r10 = ((base & 0x3FFu) & ~3u) | (tag6 & 3u);
		uint32_t g10 = (((base >> 10) & 0x3FFu) & ~3u) | ((tag6 >> 2) & 3u);
		uint32_t b10 = (((base >> 20) & 0x3FFu) & ~3u) | ((tag6 >> 4) & 3u);
		return r10 | (g10 << 10) | (b10 << 20) | g_hdrAlphaBits;
	}
	return PackRgb(
		(uint8_t)((kPalette.bgTop[0] & 0xFCu) | (tag6 & 3u)),
		(uint8_t)((kPalette.bgTop[1] & 0xFCu) | ((tag6 >> 2) & 3u)),
		(uint8_t)((kPalette.bgTop[2] & 0xFCu) | ((tag6 >> 4) & 3u))
	);
}

// BlurEngine.cpp
bool CaptureSmoothBg(uint64_t buffer, uint64_t nowMs, uint32_t cardH);
bool CaptureQuickGpsBg(uint64_t buffer, uint64_t nowMs);
bool CaptureCapBg(uint64_t buffer, uint64_t nowMs);
bool CaptureToastBg(uint64_t buffer, uint64_t nowMs, uint32_t toastY);
bool CaptureSpeedoBg(uint64_t buffer, uint64_t nowMs);
int  CountPanelSentinels(uint64_t buffer, uint32_t expect, uint32_t botY);
int  CountQuickGpsSentinels(uint64_t buffer, uint32_t expect);
int  CountCapSentinels(uint64_t buffer, uint32_t expect);
int  CountToastSentinels(uint64_t buffer, uint32_t expect, uint32_t toastY);
int  CountSpeedoSentinels(uint64_t buffer, uint32_t expect);

// Rasterizer.cpp
uint32_t MeasureText(FontKind fk, const char* s);
uint32_t MeasureUpperText(FontKind fk, const char* s);
void BlendBandPxBuf(uint32_t* band, uint8_t* wBand, uint32_t idx, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha);
void BlitMask4Buf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	const uint8_t* mask, uint32_t maskW, uint32_t maskH, int ox, int oy,
	uint32_t bandY, int maxRight, uint8_t r, uint8_t g, uint8_t b, uint8_t alphaScale = 255);
void DrawTextBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	FontKind fk, const char* s, int ox, int oy, uint32_t bandY, int maxRight,
	uint8_t r, uint8_t g, uint8_t b, uint8_t alphaScale = 255, bool forceUpper = false);
void DrawDotBandBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	int cx, int cy, int rad, uint32_t bandY, uint8_t r, uint8_t g, uint8_t b, uint8_t maxA = 255);
void DrawRoundedRectBandBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	int x0, int y0, int x1, int y1, int rad, uint32_t bandY,
	uint8_t fillR, uint8_t fillG, uint8_t fillB, uint8_t fillA);
void DrawRoundedBorderBandBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	int x0, int y0, int x1, int y1, int rad, uint32_t bandY,
	uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void DrawNavArrowBandBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	int cx, int cy, int rad, int deg, uint32_t bandY,
	uint8_t r, uint8_t g, uint8_t b, uint8_t maxA = 255);
void CompositeBlockGrid(uint32_t* dst32, const uint32_t* fg32, uint32_t bx, uint32_t by,
	const uint32_t* blurGrid, int blurW, bool useBlur);
void BlendCornerBlockBuf(uint32_t* group, const uint32_t* cur,
	uint32_t bx, uint32_t by, uint32_t cardW, uint32_t cardH, uint32_t fade255 = 255, bool drawShadow = true);
void DrawBatchedCorners(uint64_t buffer, const uint32_t* fbCache, const uint32_t* tileOffs,
	uint32_t cols, uint32_t cardRows, uint32_t cardW, uint32_t cardH,
	bool canRead, uint32_t fade255, bool drawShadow);
void DrawBatchedPrompts(uint64_t buffer, const uint32_t* fgCache, const uint32_t* tileOffs,
	const uint32_t* activeBlocks, uint32_t activeCount, bool canRead, uint32_t fade255);
void DrawOuterDropShadow(uint64_t buffer, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh, uint32_t fade255 = 255);
void InitCornerMasks();
void RefreshHdrLut1D();

// PanelRenderer.cpp
uint64_t PreparePanelCache();
uint32_t PanelCacheRev();
uint32_t PanelCacheCardH();
bool DrawPanel(uint64_t buffer, int bufIdx, bool allowBlur, uint64_t nowMs, uint64_t fseq, bool isFrontBuf, DrawStats* stats = nullptr);

// QuickGpsRenderer.cpp
void InvalidateQuickGpsCache();
void PrepareQuickGpsCache(bool isCap);
uint32_t QuickGpsCacheRev();
bool DrawQuickGps(uint64_t buffer, int bufIdx, bool isCap, bool allowBlur, uint64_t nowMs, uint64_t fseq, bool isFrontBuf);

// HudRenderer.cpp
void PrepareToastCache();
void PrepareSpeedoCache(int dispSpd, int rawKmh, int mode);
bool DrawToast(uint64_t buffer, int bufIdx, uint64_t nowMs, bool allowBlur, bool stacked, bool isFrontBuf);
bool DrawSpeedo(uint64_t buffer, int bufIdx, uint64_t nowMs, uint32_t fade255,
	int dispSpd, int rawKmh, int mode, bool allowBlur, bool isFrontBuf);

} // namespace Detail
} // namespace Overlay
