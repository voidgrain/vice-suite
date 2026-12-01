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
	uint32_t s_promptActiveBlocks[kQgpsCols * (kQgpsPromptH / 8u)];
	uint32_t s_promptActiveCount = 0;
	alignas(16) uint32_t s_fadeChunkCur[64][32];

	uint32_t s_cacheRev = 0;
	bool     s_cacheIsCap = false;
	bool     s_cacheHasBlur = false;
	bool     s_cacheHdr = false;
	bool     s_cacheBuilt = false;
	int      s_cacheOpacity = -1;
	uint32_t s_cacheSentinel = 0;
	uint32_t s_fadeSentinel = 0;
	uint32_t s_lastPromptKey = 0;
	uint32_t s_bufPromptKey[2] = {};

	// Weighted animation state (60 Hz fixed-point interpolation on MainThread)
	bool     s_animValid = false;
	uint64_t s_animLastMs = 0;
	uint32_t s_lastSlideSeq = 0;
	int      s_slideOff256 = 0;
	int      s_lockX256 = 302 << 8;
	int      s_animLockX = 302;
	int      s_animSlidePx = 0;
	uint32_t s_renderRev = 0;

	inline int EaseFixed256(int cur256, int targetPx, uint64_t dtMs, uint64_t tauMs)
	{
		int tgt256 = targetPx << 8;
		int diff = tgt256 - cur256;
		if (diff >= -384 && diff <= 384) return tgt256;
		int alpha = (int)((dtMs * 256u) / (dtMs + tauMs));
		if (alpha < 32) alpha = 32;
		if (alpha > 224) alpha = 224;
		int step = (diff * alpha) >> 8;
		if (step == 0) step = (diff > 0) ? 256 : -256;
		int next = cur256 + step;
		if ((diff > 0 && next > tgt256) || (diff < 0 && next < tgt256)) return tgt256;
		return next;
	}

	inline int RelDegToCompassX(int relDeg)
	{
		if (relDeg < -86) relDeg = -86;
		if (relDeg > 86) relDeg = 86;
		return 302 + (relDeg * 268) / 90;
	}

	inline uint32_t ComputeQgpsPromptKey(const QuickGps::View& v)
	{
		uint32_t k = 1u;
		if (v.catCount > 0) k |= 2u;
		if (v.catCount > 1) k |= 4u;
		if (v.slots[2].present && v.slots[2].spotCount > 1) k |= 8u;
		if (v.routeActive) k |= 16u;
		return k;
	}

	void DrawCardBase(uint32_t gy, uint32_t cardH, int opacity, bool routeGlow)
	{
		const Palette& pal = kPalette;
		uint8_t tintA = OpacityToTintAlpha(opacity);
		uint8_t w0 = (uint8_t)(255u - tintA);

		for (uint32_t dy = 0; dy < 8; dy++) {
			uint32_t y = gy + dy;
			if (y >= cardH) break;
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
				BlendBandPxBuf(s_band, s_wBand, bandRow + 0u, 255, 255, 255, 20);
				BlendBandPxBuf(s_band, s_wBand, bandRow + (kQgpsW - 1u), 255, 255, 255, 20);
			}
			if (y == 0u) {
				for (uint32_t x = kCornerR; x + kCornerR < kQgpsW; x++)
					BlendBandPxBuf(s_band, s_wBand, bandRow + x, 255, 255, 255, 32);
			} else if (y == cardH - 1u) {
				for (uint32_t x = kCornerR; x + kCornerR < kQgpsW; x++)
					BlendBandPxBuf(s_band, s_wBand, bandRow + x, 255, 255, 255, 22);
			}
			// Luminous violet-pink route link along bottom rim when a GPS route is active
			if (routeGlow && y >= cardH - 3u && y < cardH) {
				for (uint32_t x = 36u; x + 36u < kQgpsW; x++) {
					uint32_t u = ((x - 36u) * 255u) / (kQgpsW - 72u);
					uint32_t edgeFade = (u < 40u) ? (u * 255u / 40u) : ((u > 215u) ? ((255u - u) * 255u / 40u) : 255u);
					uint8_t rr = (uint8_t)(185u + (u * 45u) / 255u);
					uint8_t rg = (uint8_t)(124u + (u * 6u) / 255u);
					uint8_t rb = (uint8_t)(255u - (u * 91u) / 255u);
					uint8_t ra = (uint8_t)((edgeFade * 215u) / 255u);
					BlendBandPxBuf(s_band, s_wBand, bandRow + x, rr, rg, rb, ra);
				}
			}
		}
	}

	void RenderCarouselBand(uint32_t gy)
	{
		const QuickGps::View& v = g_qgps;
		const Palette& pal = kPalette;

		// 0. Floating prompt zone below card (transparent background)
		if (gy >= kQgpsCardH) {
			memset(s_band, 0, sizeof(s_band));
			memset(s_wBand, 255, sizeof(s_wBand));

			int pyText = (int)kQgpsCardH + 17;
			int pyBtn  = (int)kQgpsCardH + 14;
			int rx = (int)kQgpsW - 10;

			auto drawHaloText = [&](const char* lbl, int tx, int ty, uint8_t lr, uint8_t lg, uint8_t lb) {
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, lbl, tx + 2, ty + 3, gy, (int)kQgpsW, 8, 7, 12, 230, true);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, lbl, tx - 1, ty + 1, gy, (int)kQgpsW, 8, 7, 12, 165, true);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, lbl, tx - 1, ty - 1, gy, (int)kQgpsW, 8, 7, 12, 125, true);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, lbl, tx + 2, ty - 1, gy, (int)kQgpsW, 8, 7, 12, 125, true);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, lbl, tx, ty, gy, (int)kQgpsW, lr, lg, lb, 255, true);
			};

			auto drawPromptBtn = [&](const char* lbl, int inlineIdx, uint8_t lr, uint8_t lg, uint8_t lb) {
				int btnX = rx - (int)UiAssets::kBtnInlineSize;
				int tw = (int)MeasureUpperText(FONT_MICRO, lbl);
				int txtX = btnX - 6 - tw;
				if (txtX < 4) return;
				const uint8_t* m = UiAssets::kBtnInlineData + inlineIdx * UiAssets::kBtnInlineStrideBytes;
				BlitMask4Buf(s_band, s_wBand, kQgpsW, m, UiAssets::kBtnInlineSize, UiAssets::kBtnInlineSize,
					btnX + 2, pyBtn + 3, gy, (int)kQgpsW, 8, 7, 12, 225);
				BlitMask4Buf(s_band, s_wBand, kQgpsW, m, UiAssets::kBtnInlineSize, UiAssets::kBtnInlineSize,
					btnX - 1, pyBtn - 1, gy, (int)kQgpsW, 8, 7, 12, 125);
				BlitMask4Buf(s_band, s_wBand, kQgpsW, m, UiAssets::kBtnInlineSize, UiAssets::kBtnInlineSize,
					btnX, pyBtn, gy, (int)kQgpsW, 244, 243, 249, 255);
				drawHaloText(lbl, txtX, pyText, lr, lg, lb);
				rx = txtX - 15;
			};

			auto drawPromptTag = [&](const char* keyTxt, const char* lbl) {
				int kw = (int)MeasureUpperText(FONT_MICRO, keyTxt) + 12;
				int bx = rx - kw;
				int tw = (int)MeasureUpperText(FONT_MICRO, lbl);
				int txtX = bx - 6 - tw;
				if (txtX < 4) return;
				DrawRoundedRectBandBuf(s_band, s_wBand, kQgpsW, bx, pyBtn + 2, bx + kw, pyBtn + 32, 8, gy, 18, 16, 26, 210);
				DrawRoundedBorderBandBuf(s_band, s_wBand, kQgpsW, bx, pyBtn + 2, bx + kw, pyBtn + 32, 8, gy, 255, 255, 255, 58);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, keyTxt, bx + 6, pyText - 1, gy, bx + kw, 244, 243, 249, 245, true);
				drawHaloText(lbl, txtX, pyText, 240, 239, 246);
				rx = txtX - 15;
			};

			// Right-to-left native PlayStation prompt order (all 5 fit cleanly in 604px)
			drawPromptBtn("CLOSE", 1, 240, 239, 246);
			if (v.catCount > 0) drawPromptBtn("ROUTE", 0, 248, 247, 252);
			if (v.routeActive) drawPromptBtn("CLEAR", 2, 240, 239, 246);
			if (v.slots[2].present && v.slots[2].spotCount > 1) drawPromptTag("U/D", "ALT");
			if (v.catCount > 1) drawPromptTag("L/R", "GLIDE");
			return;
		}

		// 1. Frosted plum-slate card background
		DrawCardBase(gy, kQgpsCardH, v.opacity, v.routeActive);

		// 2. Band 1: Live 180-degree Horizon Compass Tape (y = 0..44)
		if (gy < 48u) {
			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				if (y >= 44u) continue;
				uint32_t bandRow = dy * kQgpsW;
				for (uint32_t x = 1; x + 1 < kQgpsW; x++) {
					BlendBandPxBuf(s_band, s_wBand, bandRow + x, 14, 13, 22, 108);
				}
				if (y == 43u) {
					for (uint32_t x = 1; x + 1 < kQgpsW; x++)
						BlendBandPxBuf(s_band, s_wBand, bandRow + x, 255, 255, 255, 24);
				}
			}

			// Scrolling degree ticks & cardinal labels synced live to player headingDeg
			int headInt = (int)(v.headingDeg + 0.5f) % 360;
			if (headInt < 0) headInt += 360;
			static const char* const kCards[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
			for (int worldDeg = 0; worldDeg < 360; worldDeg += 15) {
				int rel = worldDeg - headInt;
				while (rel > 180) rel -= 360;
				while (rel < -180) rel += 360;
				if (rel < -88 || rel > 88) continue;
				int tx = 302 + (rel * 270) / 90;
				int distEdge = (tx < 302) ? (tx - 16) : (588 - tx);
				if (distEdge <= 0) continue;
				uint8_t edgeA = (distEdge >= 48) ? 255u : (uint8_t)((distEdge * 255) / 48);

				bool isMajor = (worldDeg % 45 == 0);
				int tickTop = isMajor ? 32 : 36;
				for (uint32_t dy = 0; dy < 8; dy++) {
					int y = (int)(gy + dy);
					if (y >= tickTop && y < 43 && tx >= 2 && tx < (int)kQgpsW - 2) {
						uint8_t ta = (uint8_t)(((isMajor ? 92u : 46u) * edgeA) / 255u);
						BlendBandPxBuf(s_band, s_wBand, dy * kQgpsW + (uint32_t)tx, 232, 230, 245, ta);
					}
				}
				if (isMajor) {
					const char* cLbl = kCards[(worldDeg / 45) & 7];
					int cw = (int)MeasureText(FONT_MICRO, cLbl);
					uint8_t ca = (uint8_t)(((worldDeg == 0 ? 185u : 122u) * edgeA) / 255u);
					DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, cLbl,
						tx - cw / 2, 10, gy, (int)kQgpsW - 14, 224, 222, 240, ca);
				}
			}

			// Glowing POI micro-dots on compass tape
			for (int i = 0; i < v.dotCount; i++) {
				int dx = RelDegToCompassX(v.dots[i].relDeg);
				int rad = v.dots[i].selected ? 4 : 3;
				uint8_t da = v.dots[i].selected ? 250u : 175u;
				DrawDotBandBuf(s_band, s_wBand, kQgpsW, dx, 36, rad, gy,
					v.dots[i].rgb[0], v.dots[i].rgb[1], v.dots[i].rgb[2], da);
			}

			// Animated rose-pink lock-on targeting bar & chevron
			if (v.catCount > 0 || v.routeActive) {
				int lx = s_animLockX;
				DrawRoundedRectBandBuf(s_band, s_wBand, kQgpsW, lx - 15, 4, lx + 16, 9, 2, gy,
					pal.accent[0], pal.accent[1], pal.accent[2], 255);
				// Crisp downward triangle reticle (y = 10..16)
				for (uint32_t dy = 0; dy < 8; dy++) {
					int y = (int)(gy + dy);
					if (y >= 10 && y <= 16) {
						int half = 6 - (y - 10);
						for (int x = lx - half; x <= lx + half; x++) {
							if (x >= 2 && x < (int)kQgpsW - 2) {
								BlendBandPxBuf(s_band, s_wBand, dy * kQgpsW + (uint32_t)x,
									pal.accent[0], pal.accent[1], pal.accent[2], 245);
							}
						}
					}
				}
			}
		}

		// 3. Band 2: 5-Slot Optical Cover-Flow Ribbon (y = 54..196)
		if (gy + 8 > 52u && gy < 198u) {
			const int slide = s_animSlidePx;

			// Helper for flanking frosted mini-cards (slots 0, 1, 3, 4)
			auto drawFlank = [&](const QuickGps::SlotView& sl, int bx0, int bx1, int by0, int by1, int rad) {
				int x0 = bx0 + slide;
				int x1 = bx1 + slide;
				if (x1 <= 10 || x0 >= (int)kQgpsW - 10) return;
				int cx0 = x0 < 12 ? 12 : x0;
				int cx1 = x1 > (int)kQgpsW - 12 ? (int)kQgpsW - 12 : x1;
				if (cx1 - cx0 < 12) return;

				uint8_t fillA = sl.isFar ? 10u : (sl.present ? 17u : 8u);
				uint8_t rimA  = sl.isFar ? 18u : (sl.present ? 32u : 14u);
				DrawRoundedRectBandBuf(s_band, s_wBand, kQgpsW, cx0, by0, cx1, by1, rad, gy, 255, 255, 255, fillA);
				DrawRoundedBorderBandBuf(s_band, s_wBand, kQgpsW, cx0, by0, cx1, by1, rad, gy, 255, 255, 255, rimA);
				if (!sl.present) return;

				uint8_t ico = (sl.icon > 0 && sl.icon < UiAssets::kIconCount) ? sl.icon : (uint8_t)Menu::ICON_COMPASS;
				const uint8_t* mask = UiAssets::kIconData + ((uint32_t)ico * 2u) * UiAssets::kIconStrideBytes;
				int midX = (x0 + x1) / 2;
				int icoX = midX - (int)UiAssets::kIconSize / 2;
				int icoY = sl.isFar ? ((by0 + by1 - (int)UiAssets::kIconSize) / 2) : (by0 + 18);
				uint8_t icoA = sl.isFar ? 112u : 228u;
				if (icoX >= 8 && icoX + (int)UiAssets::kIconSize <= (int)kQgpsW - 8) {
					BlitMask4Buf(s_band, s_wBand, kQgpsW, mask, UiAssets::kIconSize, UiAssets::kIconSize,
						icoX, icoY, gy, cx1 - 2, sl.accentRgb[0], sl.accentRgb[1], sl.accentRgb[2], icoA);
				}

				if (!sl.isFar) {
					int dw = (int)MeasureText(FONT_MICRO, sl.shortDist);
					int tx = midX - dw / 2;
					if (tx < cx0 + 4) tx = cx0 + 4;
					DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, sl.shortDist,
						tx, by1 - 36, gy, cx1 - 4, 232, 230, 244, 190);
					if (sl.hasActiveRoute) {
						DrawDotBandBuf(s_band, s_wBand, kQgpsW, cx1 - 12, by0 + 12, 4, gy, 185, 124, 255, 255);
					}
				}
			};

			drawFlank(v.slots[0],  14,  64, 78, 170, 14);
			drawFlank(v.slots[1],  72, 154, 66, 182, 16);
			drawFlank(v.slots[3], 450, 532, 66, 182, 16);
			drawFlank(v.slots[4], 540, 590, 78, 170, 14);

			// CENTER WHITE OPTICAL LENS (x = 162..442, y = 56..192, w = 280, h = 136)
			const int lx0 = 162, lx1 = 442, ly0 = 56, ly1 = 192;
			DrawRoundedRectBandBuf(s_band, s_wBand, kQgpsW, lx0, ly0, lx1, ly1, 20, gy,
				pal.selL[0], pal.selL[1], pal.selL[2], 248);
			// Subtle vertical depth tint toward bottom of white optical lens
			for (uint32_t dy = 0; dy < 8; dy++) {
				int y = (int)(gy + dy);
				if (y >= ly0 + 4 && y < ly1 - 4) {
					uint8_t gradA = (uint8_t)(((y - ly0) * 32) / (ly1 - ly0));
					uint32_t bandRow = dy * kQgpsW;
					for (int x = lx0 + 12; x < lx1 - 12; x++) {
						BlendBandPxBuf(s_band, s_wBand, bandRow + (uint32_t)x, 198, 194, 214, gradA);
					}
				}
			}

			const int padX = 16;
			const int innerL = lx0 + padX;
			const int innerR = lx1 - padX;

			if (v.slots[2].present) {
				const QuickGps::SlotView& c = v.slots[2];

				// Row 1 (y = 67): Category uppercase (left) + live rotating nose arrow & distance (right)
				int distW = (int)MeasureText(FONT_MICRO, c.distStr);
				int distX = innerR - distW;
				int arrowCx = distX - 16;
				int catMaxX = arrowCx - 16;

				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, c.label,
					innerL, 67, gy, catMaxX, pal.accentDark[0], pal.accentDark[1], pal.accentDark[2], 245, true);
				DrawNavArrowBandBuf(s_band, s_wBand, kQgpsW, arrowCx, 80, 9, c.relDeg, gy,
					pal.accentDark[0], pal.accentDark[1], pal.accentDark[2], 245);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, c.distStr,
					distX, 67, gy, innerR, pal.accentDark[0], pal.accentDark[1], pal.accentDark[2], 255);

				// Row 2 (y = 100): Bold destination name (FONT_SMALL, 36px)
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_SMALL, c.name,
					innerL, 100, gy, innerR, pal.textDark[0], pal.textDark[1], pal.textDark[2], 255);

				// Row 3 (y = 150): District + ETA (left) & #1/N spot pips (right)
				int subMaxX = innerR;
				if (c.spotCount > 1) {
					int nPips = c.spotCount > 5 ? 5 : c.spotCount;
					int totalPipW = (nPips - 1) * 13 + 22;
					int px = innerR - totalPipW;
					subMaxX = px - 10;
					for (int p = 0; p < nPips; p++) {
						bool on = (p == c.spotIdx);
						int pw = on ? 18 : 7;
						DrawRoundedRectBandBuf(s_band, s_wBand, kQgpsW, px, 160, px + pw, 167, 3, gy,
							on ? pal.accentDark[0] : 22, on ? pal.accentDark[1] : 21, on ? pal.accentDark[2] : 30,
							on ? 245 : 64);
						px += pw + 6;
					}
				} else if (v.contextTag[0]) {
					int tagW = (int)MeasureUpperText(FONT_MICRO, v.contextTag) + 12;
					int tx = innerR - tagW;
					subMaxX = tx - 8;
					DrawRoundedRectBandBuf(s_band, s_wBand, kQgpsW, tx, 151, innerR, 177, 6, gy,
						22, 21, 30, 26);
					DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, v.contextTag,
						tx + 6, 150, gy, innerR - 4, pal.accentDark[0], pal.accentDark[1], pal.accentDark[2], 235, true);
				}

				if (c.place[0]) {
					int pw = (int)MeasureText(FONT_MICRO, c.place);
					int etaW = (int)MeasureText(FONT_MICRO, c.etaStr);
					if (innerL + pw + 18 + etaW <= subMaxX) {
						DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, c.place,
							innerL, 150, gy, subMaxX, 82, 78, 102, 235);
						DrawDotBandBuf(s_band, s_wBand, kQgpsW, innerL + pw + 9, 163, 2, gy, 118, 114, 138, 210);
						DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, c.etaStr,
							innerL + pw + 18, 150, gy, subMaxX, 82, 78, 102, 235);
					} else {
						DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, c.place,
							innerL, 150, gy, subMaxX, 82, 78, 102, 235);
					}
				} else {
					char etaBuf[24];
					snprintf(etaBuf, sizeof(etaBuf), "ETA %s", c.etaStr);
					DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, etaBuf,
						innerL, 150, gy, subMaxX, 82, 78, 102, 235);
				}
			} else {
				// Clean empty-state optical lens
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, "QUICK GPS",
					innerL, 67, gy, innerR, pal.accentDark[0], pal.accentDark[1], pal.accentDark[2], 245, true);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_SMALL, "No Active Blips",
					innerL, 100, gy, innerR, pal.textDark[0], pal.textDark[1], pal.textDark[2], 255);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, "Save a spot or spawn a ride",
					innerL, 150, gy, innerR, 82, 78, 102, 235);
			}
		}

		// 4. Band 3: Bottom Dot Rail + Group & Index Counter (y = 200..244)
		if (gy + 8 > 200u && gy < kQgpsCardH) {
			if (v.catCount > 0) {
				int dx = 22;
				int maxDots = v.catCount > 15 ? 15 : v.catCount;
				for (int i = 0; i < maxDots; i++) {
					bool on = (i == v.selCat);
					int dw = on ? 22 : 7;
					DrawRoundedRectBandBuf(s_band, s_wBand, kQgpsW, dx, 217, dx + dw, 224, 3, gy,
						on ? pal.accent[0] : 255, on ? pal.accent[1] : 255, on ? pal.accent[2] : 255,
						on ? 245 : 60);
					dx += dw + 7;
				}

				const char* grpName = Engine::NavGroupName(v.selGroup);
				char cntStr[16];
				snprintf(cntStr, sizeof(cntStr), "%d / %d", v.selCat + 1, v.catCount);
				int cw = (int)MeasureText(FONT_MICRO, cntStr);
				int gw = (int)MeasureText(FONT_MICRO, grpName);
				int cx = (int)kQgpsW - 22 - cw;
				int gx = cx - 18 - gw;
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, grpName,
					gx, 207, gy, cx - 14, pal.accent[0], pal.accent[1], pal.accent[2], 225);
				DrawDotBandBuf(s_band, s_wBand, kQgpsW, cx - 9, 220, 2, gy, 178, 174, 198, 165);
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, cntStr,
					cx, 207, gy, (int)kQgpsW - 20, 212, 208, 228, 225);
			} else {
				DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, "R3 + LEFT TO TOGGLE",
					22, 207, gy, (int)kQgpsW - 22, 164, 160, 184, 180, true);
			}
		}
	}

	void RenderCapBand(uint32_t gy)
	{
		const QuickGps::View& v = g_qgps;
		const Palette& pal = kPalette;

		// Frosted plum-slate capsule background
		DrawCardBase(gy, kCapH, v.opacity, false);

		// Left rotating nose-arrow dial (cx=36, cy=30, rad=18)
		DrawDotBandBuf(s_band, s_wBand, kQgpsW, 36, 30, 18, gy, pal.accent[0], pal.accent[1], pal.accent[2], 42);
		DrawNavArrowBandBuf(s_band, s_wBand, kQgpsW, 36, 30, 11, v.route.relDeg, gy,
			pal.accent[0], pal.accent[1], pal.accent[2], 255);

		// Right distance + ETA readout (with crisp procedural dot separator)
		int etaW = (int)MeasureText(FONT_MICRO, v.routeEtaStr);
		int distW = (int)MeasureText(FONT_MICRO, v.routeDistStr);
		int etaX = (int)kQgpsW - 26 - etaW;
		int distX = etaX - 18 - distW;
		DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, v.routeDistStr,
			distX, 17, gy, etaX - 12, 240, 232, 255, 250);
		DrawDotBandBuf(s_band, s_wBand, kQgpsW, etaX - 9, 30, 2, gy, 198, 178, 235, 190);
		DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, v.routeEtaStr,
			etaX, 17, gy, (int)kQgpsW - 22, 214, 186, 252, 230);

		// Destination title + optional muted district with procedural dot separator
		int titleMaxX = distX - 18;
		int nameW = (int)MeasureText(FONT_SMALL, v.route.name);
		DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_SMALL, v.route.name,
			66, 12, gy, titleMaxX, pal.textLight[0], pal.textLight[1], pal.textLight[2], 252);
		if (v.route.place[0] && 66 + nameW + 32 < titleMaxX) {
			DrawDotBandBuf(s_band, s_wBand, kQgpsW, 66 + nameW + 10, 30, 2, gy, 168, 164, 186, 175);
			DrawTextBuf(s_band, s_wBand, kQgpsW, FONT_MICRO, v.route.place,
				66 + nameW + 20, 17, gy, titleMaxX, pal.textDim[0], pal.textDim[1], pal.textDim[2], 215);
		}

		// Bottom violet-pink arrival progress hairline (y = 57..60, clears 28px rounded corners)
		const int barX0 = 32, barX1 = (int)kQgpsW - 32;
		int fillX1 = barX0 + (((barX1 - barX0) * (int)v.routeProg255) >> 8);
		if (fillX1 < barX0 + 16) fillX1 = barX0 + 16;
		for (uint32_t dy = 0; dy < 8; dy++) {
			int y = (int)(gy + dy);
			if (y < 57 || y > 60) continue;
			uint32_t bandRow = dy * kQgpsW;
			for (int x = barX0; x < barX1; x++) {
				if (x < fillX1) {
					uint32_t u = (uint32_t)((x - barX0) * 255) / (uint32_t)(barX1 - barX0);
					uint8_t rr = (uint8_t)(185u + (u * 45u) / 255u);
					uint8_t rg = (uint8_t)(124u + (u * 6u) / 255u);
					uint8_t rb = (uint8_t)(255u - (u * 91u) / 255u);
					BlendBandPxBuf(s_band, s_wBand, bandRow + (uint32_t)x, rr, rg, rb, 235);
				} else {
					BlendBandPxBuf(s_band, s_wBand, bandRow + (uint32_t)x, 255, 255, 255, 26);
				}
			}
		}
	}

	void RebuildQuickGpsCache(bool isCap)
	{
		if (!g_fgCache) return;
		const QuickGps::View& v = g_qgps;
		const uint32_t totalRows = isCap ? kCapRows : kQgpsRows;
		const uint32_t cardRows = isCap ? kCapRows : kQgpsCardRows;
		const bool useBlur = g_panelBlur.captured && v.opacity < 100;

		s_cacheSentinel = MakeSentinelFb((v.rev + (isCap ? 17u : 3u)) % 63u);
		s_fadeSentinel = MakeSentinelFb(63u);
		s_promptActiveCount = 0;

		for (uint32_t by = 0; by < totalRows; by++) {
			uint32_t gy = by * 8u;
			if (isCap) RenderCapBand(gy);
			else RenderCarouselBand(gy);

			uint32_t tmpFg[32];
			for (uint32_t bx = 0; bx < kQgpsCols; bx++) {
				uint32_t gx = bx * 4u;
				uint32_t blkIdx = by * kQgpsCols + bx;
				uint32_t* dst = &g_fgCache[blkIdx * 32u];
				for (uint32_t j = 0; j < 8; j++) {
					uint32_t row = j * kQgpsW + gx;
					for (uint32_t dx = 0; dx < 4; dx++) {
						tmpFg[j * 4 + dx] = (s_band[row + dx] & 0x00FFFFFFu) | ((uint32_t)s_wBand[row + dx] << 24);
					}
				}
				if (by < cardRows) {
					CompositeBlockGrid(dst, tmpFg, bx, by, g_panelBlur.out, kQgpsBlurW, useBlur);
				} else {
					memcpy(dst, tmpFg, sizeof(tmpFg));
					bool anyOpaque = false;
					for (int p = 0; p < 32; p++) {
						if ((tmpFg[p] >> 24) < 255u) { anyOpaque = true; break; }
					}
					if (anyOpaque) s_promptActiveBlocks[s_promptActiveCount++] = blkIdx;
				}
			}
		}

		s_cacheRev = s_renderRev;
		s_cacheIsCap = isCap;
		s_cacheHasBlur = useBlur;
		s_cacheHdr = g_hdrMode;
		s_cacheOpacity = v.opacity;
		s_lastPromptKey = isCap ? 0u : ComputeQgpsPromptKey(v);
		s_cacheBuilt = true;
		g_qgpsCacheValid = true;
	}
}

namespace Detail {

void InvalidateQuickGpsCache()
{
	g_qgpsCacheValid = false;
	s_cacheBuilt = false;
	s_cacheRev = 0;
	s_bufPromptKey[0] = s_bufPromptKey[1] = 0;
}

uint32_t QuickGpsCacheRev() { return s_cacheRev; }

void PrepareQuickGpsCache(bool isCap)
{
	if (!g_fgCache) return;
	bool wantBlur = g_panelBlur.captured && g_qgps.opacity < 100;
	bool need = (!g_qgpsCacheValid) || (!s_cacheBuilt) || (s_cacheIsCap != isCap) ||
		(s_cacheRev != s_renderRev) || (s_cacheHasBlur != wantBlur) ||
		(s_cacheHdr != g_hdrMode) || (s_cacheOpacity != g_qgps.opacity);
	if (need) RebuildQuickGpsCache(isCap);
}

bool DrawQuickGps(uint64_t buffer, int bufIdx, bool isCap, bool allowBlur,
	uint64_t nowMs, uint64_t fseq, bool isFrontBuf)
{
	const uint32_t rx = isCap ? kCapX : kQgpsX;
	const uint32_t ry = isCap ? kCapY : kQgpsY;
	const uint32_t cardH = isCap ? kCapH : kQgpsCardH;
	const uint32_t cardRows = isCap ? kCapRows : kQgpsCardRows;
	const uint32_t* tileOffs = isCap ? g_capTileOffs : g_qgpsTileOffs;

	uint32_t fade255 = 255u;
	if (!isCap) {
		if (g_qgpsClosing) {
			uint64_t el = (nowMs >= g_qgpsCloseStartMs) ? (nowMs - g_qgpsCloseStartMs) : 0u;
			if (el >= kPanelFadeOutMs) return false;
			fade255 = (uint32_t)(((kPanelFadeOutMs - el) * 255u) / kPanelFadeOutMs);
			if (fade255 == 0) return false;
		} else if (g_qgpsOpenStartMs > 0) {
			uint64_t el = (nowMs >= g_qgpsOpenStartMs) ? (nowMs - g_qgpsOpenStartMs) : 0u;
			if (el < kPanelFadeInMs) fade255 = (uint32_t)((el * 255u) / kPanelFadeInMs);
			if (fade255 < 24u) fade255 = 24u;
		}
	}

	bool canRead = (bufIdx >= 0 && bufIdx < 2) ? g_readable[bufIdx] : false;
	uint32_t prevSent = (bufIdx >= 0 && bufIdx < 2) ? g_qgpsSentPx[bufIdx] : 0u;
	int sentHits = 0;
	if (canRead && prevSent) {
		sentHits = isCap ? CountCapSentinels(buffer, prevSent) : CountQuickGpsSentinels(buffer, prevSent);
	}
	bool allClean = (sentHits == 0);
	bool hasAny = (sentHits > 0);
	bool allIntact = (sentHits == 4);
	if (fade255 < 255u && hasAny && bufIdx >= 0 && bufIdx < 2 && g_qgpsFadeSeq[bufIdx] == fseq) {
		return false;
	}

	bool capturedNow = false;
	bool hadBlurBefore = g_panelBlur.captured;
	if (allowBlur && canRead && g_qgps.opacity < 100 && allClean) {
		capturedNow = isCap ? CaptureCapBg(buffer, nowMs) : CaptureQuickGpsBg(buffer, nowMs);
		if (capturedNow) g_qgpsCacheValid = false;
	}

	// Never rebuild synchronously during VBlank once built (except first frame / mode switch / first blur)
	bool mustBuildNow = (!s_cacheBuilt) || (s_cacheIsCap != isCap) || (s_cacheHdr != g_hdrMode) ||
		(!hadBlurBefore && g_panelBlur.captured && g_qgps.opacity < 100);
	if (mustBuildNow) {
		RebuildQuickGpsCache(isCap);
	}
	if (!g_fgCache) return capturedNow;

	const uint32_t kCornerCols = (kCornerR + 3u) / 4u;
	const uint32_t kCornerRows = (kCornerR + 7u) / 8u;
	const bool prevWasFull = allIntact && bufIdx >= 0 && bufIdx < 2 && g_qgpsSentPx[bufIdx] != s_fadeSentinel;
	const bool skipDirtyCorners = prevWasFull && fade255 == 255u;
	const bool skipDirtyPrompts = isCap || (prevWasFull && fade255 == 255u && s_bufPromptKey[bufIdx] == s_lastPromptKey);
	const uint32_t stampSent = (fade255 == 255u) ? s_cacheSentinel : s_fadeSentinel;
	(void)isFrontBuf;

	uint8_t* dst = (uint8_t*)buffer;

	// 1. Interior streaming blit (<0.18 ms for Quick GPS, <0.05 ms for Ambient Cap!)
	if (fade255 == 255u) {
		for (uint32_t by = 0; by < cardRows; by++) {
			bool yCorner = (by < kCornerRows || by + kCornerRows >= cardRows);
			uint32_t bxStart = yCorner ? kCornerCols : 0u;
			uint32_t bxEnd   = yCorner ? (kQgpsCols - kCornerCols) : kQgpsCols;
			uint32_t rowBase = by * kQgpsCols;
			for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
				uint32_t blkIdx = rowBase + bx;
				__m128i* d = (__m128i*)(dst + tileOffs[blkIdx]);
				const __m128i* s = (const __m128i*)&g_fgCache[blkIdx * 32u];
				_mm_stream_si128(d + 0, _mm_load_si128(s + 0));
				_mm_stream_si128(d + 1, _mm_load_si128(s + 1));
				_mm_stream_si128(d + 2, _mm_load_si128(s + 2));
				_mm_stream_si128(d + 3, _mm_load_si128(s + 3));
				_mm_stream_si128(d + 4, _mm_load_si128(s + 4));
				_mm_stream_si128(d + 5, _mm_load_si128(s + 5));
				_mm_stream_si128(d + 6, _mm_load_si128(s + 6));
				_mm_stream_si128(d + 7, _mm_load_si128(s + 7));
			}
		}
	} else {
		for (uint32_t by = 0; by < cardRows; by++) {
			bool yCorner = (by < kCornerRows || by + kCornerRows >= cardRows);
			uint32_t bxStart = yCorner ? kCornerCols : 0u;
			uint32_t bxEnd   = yCorner ? (kQgpsCols - kCornerCols) : kQgpsCols;
			uint32_t rowBase = by * kQgpsCols;
			if (canRead) {
				for (uint32_t bxBase = bxStart; bxBase < bxEnd; bxBase += 64u) {
					uint32_t cnt = bxEnd - bxBase;
					if (cnt > 64u) cnt = 64u;
					for (uint32_t i = 0; i < cnt; i++) {
						const __m128i* cs = (const __m128i*)(dst + tileOffs[rowBase + bxBase + i]);
						__m128i* cd = (__m128i*)s_fadeChunkCur[i];
						for (int k = 0; k < 8; k++) cd[k] = _mm_stream_load_si128((__m128i*)(cs + k));
					}
					for (uint32_t i = 0; i < cnt; i++) {
						const uint32_t* fb = &g_fgCache[(rowBase + bxBase + i) * 32u];
						uint32_t* cur = s_fadeChunkCur[i];
						for (uint32_t p = 0; p < 32u; p++) {
							cur[p] = BlendFbPx(cur[p], fb[p], (uint8_t)fade255);
						}
					}
					for (uint32_t i = 0; i < cnt; i++) {
						__m128i* d = (__m128i*)(dst + tileOffs[rowBase + bxBase + i]);
						const __m128i* s = (const __m128i*)s_fadeChunkCur[i];
						for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_load_si128(s + k));
					}
				}
			} else {
				for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
					uint32_t blkIdx = rowBase + bx;
					__m128i* d = (__m128i*)(dst + tileOffs[blkIdx]);
					const __m128i* s = (const __m128i*)&g_fgCache[blkIdx * 32u];
					for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_load_si128(s + k));
				}
			}
		}
	}

	// 2. Rounded corners
	if (!skipDirtyCorners) {
		DrawBatchedCorners(buffer, g_fgCache, tileOffs, kQgpsCols, cardRows,
			kQgpsW, cardH, canRead, fade255, !hasAny);
	}

	// 3. Stamp 4-point sentinels
	if (stampSent) {
		const uint32_t* sy = isCap ? kCapSentY : kQgpsSentY;
		for (int si = 0; si < 4; si++) {
			*(volatile uint32_t*)(dst + TiledOffset(rx + kQgpsSentX[si], ry + sy[si])) = stampSent;
		}
	}

	// 4. Floating bottom prompts (open carousel only)
	if (!skipDirtyPrompts && s_promptActiveCount > 0) {
		DrawBatchedPrompts(buffer, g_fgCache, tileOffs, s_promptActiveBlocks, s_promptActiveCount, canRead, fade255);
	}

	// 5. Outer drop shadow
	if (canRead && !hasAny) {
		DrawOuterDropShadow(buffer, rx, ry, kQgpsW, cardH, fade255);
	}

	if (bufIdx >= 0 && bufIdx < 2) {
		g_qgpsSentPx[bufIdx] = stampSent;
		g_qgpsFadeSeq[bufIdx] = fseq;
		if (!isCap) s_bufPromptKey[bufIdx] = s_lastPromptKey;
	}
	return capturedNow;
}

} // namespace Detail

void PublishQuickGps(const QuickGps::View& view)
{
	uint64_t now = NowMs();
	bool wasOpen = g_qgps.open;

	if (!view.open) {
		if (wasOpen) {
			g_qgps.open = false;
			if (!view.showCap) {
				g_qgpsClosing = true;
				g_qgpsCloseStartMs = now;
				g_qgpsFadeSeq[0] = g_qgpsFadeSeq[1] = 0;
			} else {
				g_qgpsClosing = false;
			}
			s_animValid = false;
		}
		g_qgps.showCap = view.showCap;
		g_qgps.routeActive = view.routeActive;
		g_qgps.opacity = view.opacity;
		g_qgps.route = view.route;
		snprintf(g_qgps.routeDistStr, sizeof(g_qgps.routeDistStr), "%s", view.routeDistStr);
		snprintf(g_qgps.routeEtaStr, sizeof(g_qgps.routeEtaStr), "%s", view.routeEtaStr);
		g_qgps.routeProg255 = view.routeProg255;
		if (view.showCap) {
			s_renderRev++;
		}
		return;
	}

	if (!wasOpen) {
		g_qgpsClosing = false;
		g_qgpsOpenStartMs = now;
		g_qgpsFadeSeq[0] = g_qgpsFadeSeq[1] = 0;
		s_animValid = false;
	}

	uint64_t dtMs = (s_animLastMs > 0 && now > s_animLastMs) ? (now - s_animLastMs) : 16u;
	if (dtMs < 4u) dtMs = 4u;
	if (dtMs > 50u) dtMs = 50u;
	s_animLastMs = now;

	int targetLockX = RelDegToCompassX(view.lockRelDeg);
	if (!s_animValid) {
		s_lockX256 = targetLockX << 8;
		s_slideOff256 = 0;
		s_lastSlideSeq = view.slideSeq;
		s_animValid = true;
	} else {
		if (view.slideSeq != s_lastSlideSeq) {
			s_lastSlideSeq = view.slideSeq;
			// Smooth optical ribbon impulse opposite slide direction, glides cleanly back to 0
			s_slideOff256 = (view.lastSlideDir >= 0 ? 52 : -52) << 8;
		}
		s_slideOff256 = EaseFixed256(s_slideOff256, 0, dtMs, 26u);
		s_lockX256 = EaseFixed256(s_lockX256, targetLockX, dtMs, 24u);
	}

	s_animLockX = (s_lockX256 + 128) >> 8;
	s_animSlidePx = (s_slideOff256 + 128) >> 8;

	g_qgps = view;
	s_renderRev++;
}

} // namespace Overlay
