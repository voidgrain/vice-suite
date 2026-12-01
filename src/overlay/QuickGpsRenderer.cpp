#include "overlay/OverlayInternal.h"
#include "overlay/UiAssets.h"
#include <smmintrin.h>
#include <stdio.h>
#include <string.h>

namespace Overlay {

using namespace Detail;

namespace {
	uint32_t s_band[kQgpsW * 8];
	uint8_t  s_wBand[kQgpsW * 8];

	uint32_t s_renderRev = 0;
	uint32_t s_cacheRev = 0;
	uint32_t s_cacheCardH = kQgpsMaxCardH;
	uint32_t s_cachePromptKey = 0;
	bool     s_cacheHasBlur = false;
	bool     s_cacheHdr = false;
	uint32_t s_cacheSentinel = 0;
	uint32_t s_fadeSentinel = 0;
	uint32_t s_lastCardH[2] = {};
	uint32_t s_lastPromptKey[2] = {};

	uint32_t s_promptActiveBlocks[kQgpsCols * (kQgpsPromptH / 8u)];
	uint32_t s_promptActiveCount = 0;
	alignas(16) uint32_t s_fadeChunk[64][32];

	inline void BlendBandPx(uint32_t idx, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
	{
		BlendBandPxBuf(s_band, s_wBand, idx, r, g, b, a);
	}
	inline void BlitMask4(const uint8_t* mask, uint32_t w, uint32_t h, int ox, int oy,
		uint32_t bandY, int maxRight, uint8_t r, uint8_t g, uint8_t b, uint8_t alphaScale = 255)
	{
		BlitMask4Buf(s_band, s_wBand, kQgpsW, mask, w, h, ox, oy, bandY, maxRight, r, g, b, alphaScale);
	}
	inline void DrawTextBand(FontKind fk, const char* s, int ox, int oy, uint32_t bandY, int maxRight,
		uint8_t r, uint8_t g, uint8_t b, uint8_t alphaScale = 255, bool forceUpper = false)
	{
		DrawTextBuf(s_band, s_wBand, kQgpsW, fk, s, ox, oy, bandY, maxRight, r, g, b, alphaScale, forceUpper);
	}
	inline void DrawRoundedRect(int x0, int y0, int x1, int y1, int rad, uint32_t bandY,
		uint8_t r, uint8_t g, uint8_t b, uint8_t a)
	{
		DrawRoundedRectBandBuf(s_band, s_wBand, kQgpsW, x0, y0, x1, y1, rad, bandY, r, g, b, a);
	}
	inline void DrawRoundedBorder(int x0, int y0, int x1, int y1, int rad, uint32_t bandY,
		uint8_t r, uint8_t g, uint8_t b, uint8_t a)
	{
		DrawRoundedBorderBandBuf(s_band, s_wBand, kQgpsW, x0, y0, x1, y1, rad, bandY, r, g, b, a);
	}

	uint32_t ComputeQgpsCardH(const QuickGps::View& v)
	{
		int vis = (v.rowCount <= 0) ? 1 : ((v.rowCount > QuickGps::kMaxVis) ? QuickGps::kMaxVis : v.rowCount);
		uint32_t h = kQgpsHeaderH + kQgpsTabBarH + kQgpsPadTop + (uint32_t)vis * kQgpsRowH + kQgpsPadBot;
		h = (h + 7u) & ~7u;
		if (h > kQgpsMaxCardH) h = kQgpsMaxCardH;
		return h;
	}

	uint32_t ComputePromptKey(const QuickGps::View& v)
	{
		uint32_t k = 1u;
		if (v.rowCount > 0) k |= 2u;
		if (v.nativeWaypointActive) k |= 4u;
		if (!v.nativeWaypointActive && v.rowCount > 0 && v.selRow >= 0 && v.selRow < v.rowCount &&
			v.rows[v.selRow].spotCount > 1) {
			k |= 8u;
		}
		return k;
	}

	void RenderQgpsBand(uint32_t gy, uint32_t cardH)
	{
		const QuickGps::View& v = g_qgps;
		const Palette& pal = kPalette;

		// 0. Floating PlayStation prompt strip below card (matches Main Menu drop-shadowed prompts)
		if (gy >= cardH) {
			memset(s_band, 0, sizeof(s_band));
			memset(s_wBand, 255, sizeof(s_wBand));

			int pyText = (int)cardH + 26;
			int pyBtn  = (int)cardH + 23;
			int rx = (int)kQgpsW - 6;

			auto drawPromptCircle = [&](const char* lbl, int btnIdx) {
				int btnX = rx - (int)UiAssets::kBtnSize;
				int tw = (int)MeasureUpperText(FONT_COND, lbl);
				int txtX = btnX - 14 - tw;
				if (txtX < 4) return;
				const uint8_t* bMask = UiAssets::kBtnData + btnIdx * UiAssets::kBtnStrideBytes;
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX + 2, pyBtn + 4, gy, (int)kQgpsW, 8, 7, 12, 235);
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX - 1, pyBtn + 2, gy, (int)kQgpsW, 8, 7, 12, 175);
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX - 1, pyBtn - 1, gy, (int)kQgpsW, 8, 7, 12, 130);
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX + 2, pyBtn - 1, gy, (int)kQgpsW, 8, 7, 12, 130);
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX, pyBtn, gy, (int)kQgpsW, 240, 240, 246, 255);

				DrawTextBand(FONT_COND, lbl, txtX + 2, pyText + 4, gy, (int)kQgpsW, 8, 7, 12, 240, true);
				DrawTextBand(FONT_COND, lbl, txtX - 1, pyText + 2, gy, (int)kQgpsW, 8, 7, 12, 185, true);
				DrawTextBand(FONT_COND, lbl, txtX - 1, pyText - 1, gy, (int)kQgpsW, 8, 7, 12, 140, true);
				DrawTextBand(FONT_COND, lbl, txtX + 2, pyText - 1, gy, (int)kQgpsW, 8, 7, 12, 140, true);
				DrawTextBand(FONT_COND, lbl, txtX, pyText, gy, (int)kQgpsW, 246, 246, 250, 255, true);
				rx = txtX - 30;
			};

			auto drawPromptDpad = [&](const char* lbl) {
				int btnX = rx - (int)UiAssets::kDpadW;
				int tw = (int)MeasureUpperText(FONT_COND, lbl);
				int txtX = btnX - 14 - tw;
				if (txtX < 4) return;
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX + 2, pyBtn + 4, gy, (int)kQgpsW, 8, 7, 12, 235);
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX - 1, pyBtn + 2, gy, (int)kQgpsW, 8, 7, 12, 175);
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX - 1, pyBtn - 1, gy, (int)kQgpsW, 8, 7, 12, 130);
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX + 2, pyBtn - 1, gy, (int)kQgpsW, 8, 7, 12, 130);
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX, pyBtn, gy, (int)kQgpsW, 240, 240, 246, 255);

				DrawTextBand(FONT_COND, lbl, txtX + 2, pyText + 4, gy, (int)kQgpsW, 8, 7, 12, 240, true);
				DrawTextBand(FONT_COND, lbl, txtX - 1, pyText + 2, gy, (int)kQgpsW, 8, 7, 12, 185, true);
				DrawTextBand(FONT_COND, lbl, txtX - 1, pyText - 1, gy, (int)kQgpsW, 8, 7, 12, 140, true);
				DrawTextBand(FONT_COND, lbl, txtX + 2, pyText - 1, gy, (int)kQgpsW, 8, 7, 12, 140, true);
				DrawTextBand(FONT_COND, lbl, txtX, pyText, gy, (int)kQgpsW, 246, 246, 250, 255, true);
				rx = txtX - 30;
			};

			drawPromptCircle("CLOSE", 1);
			if (v.rowCount > 0) {
				drawPromptCircle("ROUTE", 0);
				drawPromptCircle("WARP", 3);
			}
			if (v.nativeWaypointActive) {
				drawPromptCircle("CLEAR", 2);
			} else if (v.rowCount > 0 && v.selRow >= 0 && v.selRow < v.rowCount && v.rows[v.selRow].spotCount > 1) {
				drawPromptDpad("SPOT");
			}
			return;
		}

		// 1. Matte frosted plum-slate card background (exact Vice Suite glass palette)
		uint8_t tintA = OpacityToTintAlpha(v.opacity);
		uint8_t w0 = (uint8_t)(255u - tintA);

		for (uint32_t dy = 0; dy < 8; dy++) {
			uint32_t y = gy + dy;
			uint32_t t = (cardH > 1) ? ((y * 255u) / (cardH - 1u)) : 0u;
			uint32_t inv = 255u - t;
			uint8_t bgR = (uint8_t)((pal.bgTop[0] * inv + pal.bgBot[0] * t) / 255u);
			uint8_t bgG = (uint8_t)((pal.bgTop[1] * inv + pal.bgBot[1] * t) / 255u);
			uint8_t bgB = (uint8_t)((pal.bgTop[2] * inv + pal.bgBot[2] * t) / 255u);
			uint32_t initBg =
				((bgR * tintA + 127u) / 255u) |
				(((bgG * tintA + 127u) / 255u) << 8) |
				(((bgB * tintA + 127u) / 255u) << 16);
			uint32_t bandRow = dy * kQgpsW;

			for (uint32_t x = 0; x < kQgpsW; x++) {
				s_band[bandRow + x] = initBg;
				s_wBand[bandRow + x] = w0;
			}

			if (y >= kCornerR && y + kCornerR < cardH) {
				BlendBandPx(bandRow + 0u, 255, 255, 255, 22);
				BlendBandPx(bandRow + (kQgpsW - 1u), 255, 255, 255, 22);
			}
			if (y == 0u) {
				for (uint32_t x = kCornerR; x + kCornerR < kQgpsW; x++)
					BlendBandPx(bandRow + x, 255, 255, 255, 32);
			} else if (y == cardH - 1u) {
				for (uint32_t x = kCornerR; x + kCornerR < kQgpsW; x++)
					BlendBandPx(bandRow + x, 255, 255, 255, 20);
			}
		}

		// 2. Clean Header (y = 0..108)
		if (gy < kQgpsHeaderH) {
			// Tinted Vice Pink compass badge + crisp 48px "Quick GPS" title
			DrawRoundedRect(36, 26, 92, 82, 14, gy, pal.accent[0], pal.accent[1], pal.accent[2], 42);
			DrawRoundedBorder(36, 26, 92, 82, 14, gy, pal.accent[0], pal.accent[1], pal.accent[2], 82);
			const uint8_t* cMask = UiAssets::kIconData + ((uint32_t)Menu::ICON_COMPASS * 2u + 1u) * UiAssets::kIconStrideBytes;
			BlitMask4(cMask, UiAssets::kIconSize, UiAssets::kIconSize, 44, 34, gy, 92, 246, 162, 192, 255);

			int rightEdge = (int)kQgpsW - 36;
			int titleMaxX = rightEdge;
			if (v.rowCount > 0) {
				char cntStr[20];
				snprintf(cntStr, sizeof(cntStr), "%d / %d", v.selRow + 1, v.rowCount);
				int cw = (int)MeasureText(FONT_SMALL, cntStr);
				int cx = rightEdge - cw;
				DrawTextBand(FONT_SMALL, cntStr, cx, 38, gy, rightEdge,
					pal.textDim[0], pal.textDim[1], pal.textDim[2], 215);
				titleMaxX = cx - 18;
			}
			if (v.contextTag[0]) {
				int tagW = (int)MeasureUpperText(FONT_SMALL, v.contextTag);
				int pillW = tagW + 28;
				int px1 = titleMaxX;
				int px0 = px1 - pillW;
				if (px0 > 320) {
					DrawRoundedRect(px0, 32, px1, 76, 12, gy, v.contextRgb[0], v.contextRgb[1], v.contextRgb[2], 48);
					DrawRoundedBorder(px0, 32, px1, 76, 12, gy, v.contextRgb[0], v.contextRgb[1], v.contextRgb[2], 125);
					DrawTextBand(FONT_SMALL, v.contextTag, px0 + 14, 38, gy, px1 - 10,
						v.contextRgb[0], v.contextRgb[1], v.contextRgb[2], 255, true);
					titleMaxX = px0 - 16;
				}
			}

			DrawTextBand(FONT_TITLE, "Quick GPS", 112, 30, gy, titleMaxX, 248, 247, 252, 255);
		}

		// 3. Recessed L1 / R1 Filter Tab Bar (y = 108..184)
		const uint32_t tabTop = kQgpsHeaderH;
		const uint32_t tabBot = kQgpsHeaderH + kQgpsTabBarH;
		if (gy + 8 > tabTop && gy < tabBot) {
			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				if (y < tabTop || y >= tabBot) continue;
				uint32_t bandRow = dy * kQgpsW;
				for (uint32_t x = 1; x + 1 < kQgpsW; x++) BlendBandPx(bandRow + x, 14, 13, 22, 56);
				if (y == tabTop) {
					for (uint32_t x = 1; x + 1 < kQgpsW; x++) BlendBandPx(bandRow + x, 255, 255, 255, 16);
				} else if (y == tabBot - 1) {
					for (uint32_t x = 1; x + 1 < kQgpsW; x++) BlendBandPx(bandRow + x, 255, 255, 255, 22);
				}
			}

			const int capW = 58;
			const int capY0 = (int)tabTop + 17;
			const int capY1 = (int)tabTop + 59;
			DrawRoundedRect(36, capY0, 36 + capW, capY1, 10, gy, 255, 255, 255, 28);
			int l1w = (int)MeasureText(FONT_COND, "L1");
			DrawTextBand(FONT_COND, "L1", 36 + (capW - l1w) / 2, capY0 - 1, gy, 36 + capW, 244, 243, 249, 215);

			int r1x0 = (int)kQgpsW - 36 - capW;
			DrawRoundedRect(r1x0, capY0, (int)kQgpsW - 36, capY1, 10, gy, 255, 255, 255, 28);
			int r1w = (int)MeasureText(FONT_COND, "R1");
			DrawTextBand(FONT_COND, "R1", r1x0 + (capW - r1w) / 2, capY0 - 1, gy, (int)kQgpsW - 36, 244, 243, 249, 215);

			// 5 proportionally-spaced uppercase filter tabs: ALL · STORY · SERVICES · SHOPS · SAVED
			const int areaX0 = 36 + capW + 14;
			const int areaX1 = r1x0 - 14;
			const int areaW = areaX1 - areaX0;
			int tws[Engine::NAV_GRP_COUNT];
			int sumW = 0;
			for (int i = 0; i < Engine::NAV_GRP_COUNT; i++) {
				tws[i] = (int)MeasureUpperText(FONT_SMALL, Engine::NavGroupName((uint8_t)i));
				sumW += tws[i];
			}
			int extra = (areaW > sumW) ? (areaW - sumW) : 0;
			int curX = areaX0;
			for (int i = 0; i < Engine::NAV_GRP_COUNT; i++) {
				int pad = (i == Engine::NAV_GRP_COUNT - 1) ? (areaX1 - curX - tws[i]) : (extra / Engine::NAV_GRP_COUNT);
				int slotW = tws[i] + pad;
				int sx0 = curX;
				int sx1 = curX + slotW;
				bool active = ((uint8_t)i == v.activeGroup);
				if (active) {
					DrawRoundedRect(sx0 + 2, (int)tabTop + 12, sx1 - 2, (int)tabBot - 12, 12, gy, 255, 255, 255, 24);
					DrawRoundedRect(sx0 + 10, (int)tabBot - 5, sx1 - 10, (int)tabBot, 2, gy,
						pal.accent[0], pal.accent[1], pal.accent[2], 255);
				}
				int tx = sx0 + (slotW - tws[i]) / 2;
				DrawTextBand(FONT_SMALL, Engine::NavGroupName((uint8_t)i), tx, (int)tabTop + 22, gy, sx1 - 2,
					active ? 250 : 236, active ? 249 : 235, active ? 254 : 242, active ? 255 : 132, true);
				curX = sx1;
			}
		}

		// 4. Destination Rows (y = 200 .. cardH)
		const uint32_t listTop = tabBot + kQgpsPadTop;
		if (gy + 8 > listTop && gy < cardH) {
			if (v.rowCount <= 0) {
				const char* msg = (v.activeGroup == Engine::NAV_GRP_SAVED)
					? "No saved locations yet" : "Scanning Leonida...";
				const char* sub = (v.activeGroup == Engine::NAV_GRP_SAVED)
					? "Save spots in World -> Saved locations" : "Loading nearby map destinations";
				int mw = (int)MeasureText(FONT_MAIN, msg);
				int sw = (int)MeasureText(FONT_SMALL, sub);
				DrawTextBand(FONT_MAIN, msg, ((int)kQgpsW - mw) / 2, (int)listTop + 18, gy, (int)kQgpsW - 36, 236, 235, 244, 210);
				DrawTextBand(FONT_SMALL, sub, ((int)kQgpsW - sw) / 2, (int)listTop + 66, gy, (int)kQgpsW - 36,
					pal.textDim[0], pal.textDim[1], pal.textDim[2], 195);
			} else {
				int vis = (v.rowCount > QuickGps::kMaxVis) ? QuickGps::kMaxVis : v.rowCount;
				for (int i = 0; i < vis; i++) {
					int rIdx = v.scroll + i;
					if (rIdx < 0 || rIdx >= v.rowCount) continue;
					const QuickGps::RowView& r = v.rows[rIdx];
					int ry0 = (int)listTop + i * (int)kQgpsRowH;
					int ry1 = ry0 + (int)kQgpsRowH;
					if ((int)(gy + 8) <= ry0 || (int)gy >= ry1) continue;

					bool sel = r.selected;
					uint8_t ar = r.accentRgb[0], ag = r.accentRgb[1], ab = r.accentRgb[2];

					if (sel) {
						// Signature Vice Suite crisp white selection pill + vibrant category left edge
						DrawRoundedRect(28, ry0 + 4, (int)kQgpsW - 28, ry1 - 4, 18, gy, 248, 249, 251, 255);
						DrawRoundedRect(28, ry0 + 20, 35, ry1 - 20, 3, gy, ar, ag, ab, 255);
					} else if (i + 1 < vis) {
						// Clean hairline divider between unselected rows (skip right above a selected pill)
						bool nextSel = (rIdx + 1 < v.rowCount) && v.rows[rIdx + 1].selected;
						if (!nextSel) {
							for (uint32_t dy = 0; dy < 8; dy++) {
								if ((int)(gy + dy) == ry1 - 1) {
									uint32_t bandRow = dy * kQgpsW;
									for (uint32_t x = 128; x < kQgpsW - 44; x++) {
										BlendBandPx(bandRow + x, 255, 255, 255, 16);
									}
								}
							}
						}
					}

					// Left 60x60 rounded icon badge + crisp 40x40 category icon
					int bx0 = 50, by0 = ry0 + 26, bx1 = 110, by1 = ry0 + 86;
					if (sel) {
						DrawRoundedRect(bx0, by0, bx1, by1, 14, gy, ar, ag, ab, 42);
					} else {
						DrawRoundedRect(bx0, by0, bx1, by1, 14, gy, ar, ag, ab, 36);
					}
					if (r.icon > 0 && r.icon < UiAssets::kIconCount) {
						uint32_t iconIdx = (uint32_t)r.icon * 2u + (sel ? 1u : 0u);
						const uint8_t* iMask = UiAssets::kIconData + iconIdx * UiAssets::kIconStrideBytes;
						uint8_t ir = sel ? (uint8_t)((ar * 155u) >> 8) : ar;
						uint8_t ig = sel ? (uint8_t)((ag * 155u) >> 8) : ag;
						uint8_t ib = sel ? (uint8_t)((ab * 155u) >> 8) : ab;
						BlitMask4(iMask, UiAssets::kIconSize, UiAssets::kIconSize,
							bx0 + 10, by0 + 10, gy, bx1, ir, ig, ib, 255);
					}

					// Right Column: Big crisp 44px distance + bottom spot switcher / spot count
					const int rightX = (int)kQgpsW - 48;
					int distW = (int)MeasureText(FONT_MAIN, r.distStr);
					int distX = rightX - distW;
					DrawTextBand(FONT_MAIN, r.distStr, distX, ry0 + 14, gy, rightX + 2,
						sel ? 20 : 238, sel ? 18 : 236, sel ? 28 : 246, sel ? 255 : 242);

					int subMaxX = distX - 24;
					if (r.spotCount > 1) {
						if (sel) {
							char spStr[16];
							snprintf(spStr, sizeof(spStr), "%d / %d", r.spotIdx + 1, r.spotCount);
							int spW = (int)MeasureText(FONT_SMALL, spStr);
							int chevR_x = rightX - (int)UiAssets::kChevW;
							int spX = chevR_x - 8 - spW;
							int chevL_x = spX - 8 - (int)UiAssets::kChevW;
							BlitMask4(UiAssets::kChevLeftData, UiAssets::kChevW, UiAssets::kChevH,
								chevL_x, ry0 + 65, gy, rightX + 2, 184, 52, 102, 235);
							DrawTextBand(FONT_SMALL, spStr, spX, ry0 + 62, gy, rightX + 2, 172, 46, 94, 255);
							BlitMask4(UiAssets::kChevRightData, UiAssets::kChevW, UiAssets::kChevH,
								chevR_x, ry0 + 65, gy, rightX + 2, 184, 52, 102, 235);
							if (chevL_x - 20 < subMaxX) subMaxX = chevL_x - 20;
						} else {
							char spStr[16];
							snprintf(spStr, sizeof(spStr), "%d spots", r.spotCount);
							int spW = (int)MeasureText(FONT_SMALL, spStr);
							int spX = rightX - spW;
							DrawTextBand(FONT_SMALL, spStr, spX, ry0 + 62, gy, rightX + 2, 168, 162, 186, 175);
							if (spX - 20 < subMaxX) subMaxX = spX - 20;
						}
					}

					// Left Column: Primary 44px Category Title + Secondary 36px Real Place Name
					DrawTextBand(FONT_MAIN, r.title, 128, ry0 + 14, gy, distX - 24,
						sel ? 20 : 246, sel ? 18 : 245, sel ? 28 : 250, 255);
					DrawTextBand(FONT_SMALL, r.subtitle, 128, ry0 + 62, gy, subMaxX,
						sel ? 76 : 194, sel ? 70 : 189, sel ? 94 : 208, sel ? 245 : 225);
				}
			}
		}
	}

	void RebuildQuickGpsCache()
	{
		if (!g_fgCache) return;
		const QuickGps::View& v = g_qgps;
		const uint32_t cardH = ComputeQgpsCardH(v);
		const uint32_t cardRows = cardH / 8u;
		const uint32_t totalRows = (cardH + kQgpsPromptH) / 8u;
		bool useBlur = g_panelBlur.captured && (v.opacity < 100);
		if (g_hdrMode) RefreshHdrLut1D();

		s_promptActiveCount = 0;

		for (uint32_t by = 0; by < totalRows; by++) {
			uint32_t gy = by * 8u;
			RenderQgpsBand(gy, cardH);

			bool isCard = (by < cardRows);
			for (uint32_t bx = 0; bx < kQgpsCols; bx++) {
				uint32_t gx = bx * 4u;
				uint32_t blkIdx = by * kQgpsCols + bx;
				uint32_t tmpFg[32];
				for (uint32_t j = 0; j < 8u; j++) {
					uint32_t row = j * kQgpsW + gx;
					for (uint32_t dx = 0; dx < 4u; dx++) {
						tmpFg[j * 4u + dx] = (s_band[row + dx] & 0x00FFFFFFu) | ((uint32_t)s_wBand[row + dx] << 24);
					}
				}
				uint32_t* dst = g_fgCache + (size_t)blkIdx * 32u;
				if (isCard) {
					CompositeBlockGrid(dst, tmpFg, bx, by, g_panelBlur.out, kQgpsBlurW, useBlur);
				} else {
					bool hasPx = false;
					for (int p = 0; p < 32; p++) {
						dst[p] = tmpFg[p];
						if ((tmpFg[p] >> 24) < 255u) hasPx = true;
					}
					if (hasPx && s_promptActiveCount < (kQgpsCols * (kQgpsPromptH / 8u))) {
						s_promptActiveBlocks[s_promptActiveCount++] = blkIdx;
					}
				}
			}
		}

		s_cacheRev = s_renderRev;
		s_cacheCardH = cardH;
		s_cachePromptKey = ComputePromptKey(v);
		s_cacheHasBlur = useBlur;
		s_cacheHdr = g_hdrMode;
		g_qgpsCacheValid = true;
		s_cacheSentinel = MakeSentinelFb(((s_cacheRev & 63u) == 0u) ? 1u : (s_cacheRev & 63u));
	}
}

namespace Detail {

void InvalidateQuickGpsCache()
{
	g_qgpsCacheValid = false;
	s_cacheRev = 0;
	s_lastCardH[0] = s_lastCardH[1] = 0;
	s_lastPromptKey[0] = s_lastPromptKey[1] = 0;
}

uint32_t QuickGpsCacheRev() { return s_cacheRev; }
uint32_t QuickGpsCacheCardH() { return s_cacheCardH; }

void PrepareQuickGpsCache()
{
	if (!g_fgCache) return;
	bool wantBlur = g_panelBlur.captured && (g_qgps.opacity < 100);
	bool need = (!g_qgpsCacheValid) || (s_cacheRev != s_renderRev) ||
		(s_cacheHasBlur != wantBlur) || (s_cacheHdr != g_hdrMode);
	if (need) RebuildQuickGpsCache();
}

bool DrawQuickGps(uint64_t buffer, int bufIdx, bool allowBlur, uint64_t nowMs, uint64_t fseq, bool isFrontBuf)
{
	if (!g_fgCache) return false;
	const uint32_t cardH = ComputeQgpsCardH(g_qgps);
	const uint32_t cardRows = cardH / 8u;
	const bool canRead = g_readable[bufIdx];

	uint32_t fade255 = 255u;
	if (g_qgpsClosing) {
		uint64_t el = (nowMs >= g_qgpsCloseStartMs) ? (nowMs - g_qgpsCloseStartMs) : 0u;
		if (el >= kPanelFadeOutMs) return false;
		fade255 = (uint32_t)(((kPanelFadeOutMs - el) * 255u) / kPanelFadeOutMs);
	} else if (g_qgpsOpenStartMs > 0 && nowMs >= g_qgpsOpenStartMs) {
		uint64_t el = nowMs - g_qgpsOpenStartMs;
		if (el < kPanelFadeInMs) fade255 = (uint32_t)((el * 255u) / kPanelFadeInMs);
	}
	if (fade255 < 24u) fade255 = 24u;

	uint32_t prevSent = g_qgpsSentPx[bufIdx];
	uint32_t prevBotY = g_qgpsSentBotY[bufIdx];
	int sentHits = 0;
	if (canRead && prevSent != 0u) {
		sentHits = CountQuickGpsSentinels(buffer, prevSent, prevBotY);
	}
	bool hasAny = (sentHits > 0);
	bool hasAll = (sentHits == 4);

	if (isFrontBuf && hasAny && !hasAll) return false;

	bool capturedNow = false;
	if (allowBlur && canRead && !hasAny && g_qgps.opacity < 100) {
		capturedNow = CaptureQuickGpsBg(buffer, nowMs);
		if (capturedNow) g_qgpsCacheValid = false;
	}

	bool wantBlur = g_panelBlur.captured && (g_qgps.opacity < 100);
	if (!g_qgpsCacheValid || s_cacheRev != s_renderRev || s_cacheCardH != cardH ||
		s_cacheHasBlur != wantBlur || s_cacheHdr != g_hdrMode) {
		RebuildQuickGpsCache();
	}

	if (isFrontBuf && hasAll && (s_lastCardH[bufIdx] != cardH || s_lastPromptKey[bufIdx] != s_cachePromptKey)) {
		return capturedNow;
	}
	if (fade255 < 255u && hasAny && g_qgpsFadeSeq[bufIdx] == fseq) return capturedNow;
	if (fade255 >= 255u && hasAll && prevSent == s_cacheSentinel) return capturedNow;

	uint8_t* dst = (uint8_t*)buffer;
	const uint32_t kCornerCols = (kCornerR + 3u) / 4u;
	const uint32_t kCornerRows = (kCornerR + 7u) / 8u;

	if (fade255 >= 255u) {
		for (uint32_t by = 0; by < cardRows; by++) {
			bool yCorner = (by < kCornerRows) || (by >= cardRows - kCornerRows);
			uint32_t bxStart = yCorner ? kCornerCols : 0u;
			uint32_t bxEnd   = yCorner ? (kQgpsCols - kCornerCols) : kQgpsCols;
			uint32_t rowBase = by * kQgpsCols;
			for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
				uint32_t blkIdx = rowBase + bx;
				uint8_t* d = dst + g_qgpsTileOffs[blkIdx];
				const __m128i* s = (const __m128i*)(g_fgCache + (size_t)blkIdx * 32u);
				for (int j = 0; j < 8; j++) {
					_mm_stream_si128((__m128i*)(d + j * 16), _mm_loadu_si128(s + j));
				}
			}
		}
	} else {
		uint32_t inv = 255u - fade255;
		for (uint32_t by = 0; by < cardRows; by++) {
			bool yCorner = (by < kCornerRows) || (by >= cardRows - kCornerRows);
			uint32_t bxStart = yCorner ? kCornerCols : 0u;
			uint32_t bxEnd   = yCorner ? (kQgpsCols - kCornerCols) : kQgpsCols;
			uint32_t rowBase = by * kQgpsCols;
			uint32_t bx = bxStart;
			while (bx < bxEnd) {
				uint32_t cnt = bxEnd - bx;
				if (cnt > 64u) cnt = 64u;
				if (canRead) {
					for (uint32_t c = 0; c < cnt; c++) {
						const uint32_t* s32 = (const uint32_t*)(dst + g_qgpsTileOffs[rowBase + bx + c]);
						uint32_t* cur = s_fadeChunk[c];
						for (int p = 0; p < 32; p++) cur[p] = s32[p];
					}
				}
				for (uint32_t c = 0; c < cnt; c++) {
					uint32_t blkIdx = rowBase + bx + c;
					const uint32_t* fg = g_fgCache + (size_t)blkIdx * 32u;
					uint32_t out32[32];
					if (canRead) {
						const uint32_t* cur = s_fadeChunk[c];
						for (int p = 0; p < 32; p++) out32[p] = BlendFbPx(cur[p], fg[p], (uint8_t)fade255);
					} else {
						for (int p = 0; p < 32; p++) {
							uint32_t fr, fgC, fb;
							UnpackFbRgb(fg[p], &fr, &fgC, &fb);
							out32[p] = PackFbRgb((uint8_t)Div255Round(fr * fade255),
								(uint8_t)Div255Round(fgC * fade255), (uint8_t)Div255Round(fb * fade255));
						}
					}
					uint8_t* d = dst + g_qgpsTileOffs[blkIdx];
					for (int j = 0; j < 8; j++) {
						_mm_stream_si128((__m128i*)(d + j * 16), _mm_loadu_si128((const __m128i*)(out32 + j * 4)));
					}
				}
				bx += cnt;
			}
		}
		(void)inv;
	}

	if (!hasAny || fade255 < 255u) {
		DrawBatchedCorners(buffer, g_fgCache, g_qgpsTileOffs, kQgpsCols, cardRows,
			kQgpsW, cardH, canRead, fade255, !hasAny);
	}

	uint32_t stampSent = (fade255 >= 255u) ? s_cacheSentinel : s_fadeSentinel;
	uint32_t botY = cardH - 8u;
	if (stampSent != 0u) {
		uint32_t sy[4] = { kQgpsSentTopY, kQgpsSentTopY, botY, botY };
		for (int si = 0; si < 4; si++) {
			*(volatile uint32_t*)(dst + TiledOffset(kQgpsX + kQgpsSentX[si], kQgpsY + sy[si])) = stampSent;
		}
	}
	g_qgpsSentPx[bufIdx] = stampSent;
	g_qgpsSentBotY[bufIdx] = botY;
	s_lastCardH[bufIdx] = cardH;
	s_lastPromptKey[bufIdx] = s_cachePromptKey;
	g_qgpsFadeSeq[bufIdx] = fseq;

	if (!hasAny && canRead) {
		DrawOuterDropShadow(buffer, kQgpsX, kQgpsY, kQgpsW, cardH, fade255);
	}
	if (!hasAny && s_promptActiveCount > 0u) {
		DrawBatchedPrompts(buffer, g_fgCache, g_qgpsTileOffs,
			s_promptActiveBlocks, s_promptActiveCount, canRead, fade255);
	}
	return capturedNow;
}

} // namespace Detail

void PublishQuickGps(const QuickGps::View& view)
{
	uint64_t now = NowMs();
	bool wasOpen = g_qgps.open;
	if (view.open && !wasOpen) {
		g_qgpsOpenStartMs = now;
		g_qgpsClosing = false;
		s_fadeSentinel = MakeSentinelFb(63u);
	} else if (!view.open && wasOpen) {
		g_qgpsClosing = true;
		g_qgpsCloseStartMs = now;
		s_fadeSentinel = MakeSentinelFb(63u);
		g_qgps.open = false;
		return;
	}

	if (!view.open) {
		g_qgps.open = false;
		return;
	}

	g_qgps = view;
	s_renderRev++;
}

} // namespace Overlay
