#include "overlay/OverlayInternal.h"
#include "overlay/UiAssets.h"
#include <smmintrin.h>
#include <stdio.h>
#include <string.h>

namespace Overlay {

using namespace Detail;

namespace {
	uint32_t s_band[kW * 8];
	uint8_t  s_wBand[kW * 8];

	uint32_t s_cacheRev = 0;
	uint32_t s_cacheCardH = 0;
	uint32_t s_cachePromptKey = 0;
	bool     s_cacheHasDesc = false;
	bool     s_cacheHasBlur = false;
	bool     s_cacheHdr = false;
	bool     s_cacheBuilt = false;
	uint32_t s_cacheSentinel = 0;
	uint32_t s_panelFadeSentinel = 0;
	uint32_t s_promptActiveBlocks[kBlockCols * (kPromptZoneH / 8u)];
	uint32_t s_promptActiveCount = 0;
	alignas(16) uint32_t s_fadeChunkCur[64][32];
	uint32_t s_panelLastCardH[kMaxDispBufs] = {};
	uint32_t s_panelLastPromptKey[kMaxDispBufs] = {};
	bool     s_panelLastHasDesc[kMaxDispBufs] = {};
	uint32_t s_revSeq = 0;

	// Weighted UI motion state (60 Hz fixed-point interpolation on MainThread)
	bool     s_animValid = false;
	uint64_t s_animLastMs = 0;
	int      s_animScroll256 = 0;
	int      s_animBarY256 = 0;
	int      s_animTabX0_256 = 0;
	int      s_animTabX1_256 = 0;
	int      s_animLastTab = -1;
	int      s_animLastDepth = -1;
	bool     s_animLastLetterNav = false;
	char     s_animLastTitle[48] = {};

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

	inline void BlendBandPx(uint32_t idx, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
	{
		BlendBandPxBuf(s_band, s_wBand, idx, r, g, b, a);
	}
	inline void BlitMask4(const uint8_t* mask, uint32_t w, uint32_t h, int ox, int oy,
		uint32_t bandY, int maxRight, uint8_t r, uint8_t g, uint8_t b, uint8_t alphaScale = 255)
	{
		BlitMask4Buf(s_band, s_wBand, kW, mask, w, h, ox, oy, bandY, maxRight, r, g, b, alphaScale);
	}
	inline void DrawTextBand(FontKind fk, const char* s, int ox, int oy, uint32_t bandY, int maxRight,
		uint8_t r, uint8_t g, uint8_t b, uint8_t alphaScale = 255, bool forceUpper = false)
	{
		DrawTextBuf(s_band, s_wBand, kW, fk, s, ox, oy, bandY, maxRight, r, g, b, alphaScale, forceUpper);
	}
	inline void DrawDotBand(int cx, int cy, int rad, uint32_t bandY, uint8_t r, uint8_t g, uint8_t b, uint8_t maxA = 255)
	{
		DrawDotBandBuf(s_band, s_wBand, kW, cx, cy, rad, bandY, r, g, b, maxA);
	}
	inline void DrawRoundedRectBand(int x0, int y0, int x1, int y1, int rad, uint32_t bandY,
		uint8_t fillR, uint8_t fillG, uint8_t fillB, uint8_t fillA)
	{
		DrawRoundedRectBandBuf(s_band, s_wBand, kW, x0, y0, x1, y1, rad, bandY, fillR, fillG, fillB, fillA);
	}
	inline void PackFgBlock(uint32_t* dst32, uint32_t gx)
	{
		for (uint32_t j = 0; j < 8; j++) {
			uint32_t bandRow = j * kW + gx;
			for (uint32_t dx = 0; dx < 4; dx++) {
				dst32[j * 4 + dx] = (s_band[bandRow + dx] & 0x00FFFFFFu) | ((uint32_t)s_wBand[bandRow + dx] << 24);
			}
		}
	}

	void RenderBand(uint32_t gy)
	{
		const Snapshot& s = g_snap;
		const Palette& pal = kPalette;
		const uint32_t cardH = s.cardH;

		// 0. Prompt strip below the rounded card (premultiplied transparent layer)
		if (gy >= cardH) {
			memset(s_band, 0, sizeof(s_band));
			memset(s_wBand, 255, sizeof(s_wBand));

			const char* closeLbl = (s.depth > 0) ? "BACK" : "CLOSE";
			const char* actLbl = s.selCrossLbl[0]
				? s.selCrossLbl
				: (s.selIsToggle ? "TOGGLE" : (s.selIsSpawn ? "SPAWN" : (s.selIsInt ? "APPLY" : "SELECT")));
			const char* pinLbl = s.selPinned ? "UNPIN" : "PIN";

			int pyText = (int)cardH + 26;
			int pyBtn  = (int)cardH + 23;
			int rx = (int)kW - 6;

			auto drawPromptCircle = [&](const char* lbl, int btnIdx, uint8_t lr, uint8_t lg, uint8_t lb) {
				int btnX = rx - (int)UiAssets::kBtnSize;
				int tw = (int)MeasureUpperText(FONT_COND, lbl);
				int txtX = btnX - 16 - tw;
				const uint8_t* bMask = UiAssets::kBtnData + btnIdx * UiAssets::kBtnStrideBytes;
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX + 2, pyBtn + 4, gy, (int)kW, 8, 7, 12, 235);
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX - 1, pyBtn + 2, gy, (int)kW, 8, 7, 12, 175);
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX - 1, pyBtn - 1, gy, (int)kW, 8, 7, 12, 130);
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX + 2, pyBtn - 1, gy, (int)kW, 8, 7, 12, 130);
				BlitMask4(bMask, UiAssets::kBtnSize, UiAssets::kBtnSize, btnX, pyBtn, gy, (int)kW, 240, 240, 246, 255);

				DrawTextBand(FONT_COND, lbl, txtX + 2, pyText + 4, gy, (int)kW, 8, 7, 12, 240, true);
				DrawTextBand(FONT_COND, lbl, txtX - 1, pyText + 2, gy, (int)kW, 8, 7, 12, 185, true);
				DrawTextBand(FONT_COND, lbl, txtX - 1, pyText - 1, gy, (int)kW, 8, 7, 12, 140, true);
				DrawTextBand(FONT_COND, lbl, txtX + 2, pyText - 1, gy, (int)kW, 8, 7, 12, 140, true);
				DrawTextBand(FONT_COND, lbl, txtX, pyText, gy, (int)kW, lr, lg, lb, 255, true);
				rx = txtX - 36;
			};

			auto drawPromptDpad = [&](const char* lbl) {
				int btnX = rx - (int)UiAssets::kDpadW;
				int tw = (int)MeasureUpperText(FONT_COND, lbl);
				int txtX = btnX - 16 - tw;
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX + 2, pyBtn + 4, gy, (int)kW, 8, 7, 12, 235);
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX - 1, pyBtn + 2, gy, (int)kW, 8, 7, 12, 175);
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX - 1, pyBtn - 1, gy, (int)kW, 8, 7, 12, 130);
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX + 2, pyBtn - 1, gy, (int)kW, 8, 7, 12, 130);
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH, btnX, pyBtn, gy, (int)kW, 240, 240, 246, 255);

				DrawTextBand(FONT_COND, lbl, txtX + 2, pyText + 4, gy, (int)kW, 8, 7, 12, 240, true);
				DrawTextBand(FONT_COND, lbl, txtX - 1, pyText + 2, gy, (int)kW, 8, 7, 12, 185, true);
				DrawTextBand(FONT_COND, lbl, txtX - 1, pyText - 1, gy, (int)kW, 8, 7, 12, 140, true);
				DrawTextBand(FONT_COND, lbl, txtX + 2, pyText - 1, gy, (int)kW, 8, 7, 12, 140, true);
				DrawTextBand(FONT_COND, lbl, txtX, pyText, gy, (int)kW, 246, 246, 250, 255, true);
				rx = txtX - 36;
			};

			drawPromptCircle(closeLbl, 1, 244, 244, 246);
			if (!s.selDisabled) drawPromptCircle(actLbl, 0, 244, 244, 246);
			if (s.selHasTriSave) drawPromptCircle("SAVE", 3, 244, 244, 246);
			if (s.selHasSqClear) drawPromptCircle("CLEAR", 2, 244, 244, 246);
			else if (s.selPinnable) drawPromptCircle(pinLbl, 2, 244, 244, 246);
			else if (s.selIsInt) drawPromptDpad("ADJUST");
			return;
		}

		// 1. Matte frosted plum-slate card background
		uint8_t tintA = OpacityToTintAlpha(s.opacity);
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
			uint32_t bandRow = dy * kW;

			for (uint32_t x = 0; x < kW; x++) {
				s_band[bandRow + x] = initBg;
				s_wBand[bandRow + x] = w0;
			}

			if (y >= kCornerR && y + kCornerR < cardH) {
				BlendBandPx(bandRow + 0u, 255, 255, 255, 20);
				BlendBandPx(bandRow + (kW - 1u), 255, 255, 255, 20);
			}
			if (y == 0u) {
				for (uint32_t x = kCornerR; x + kCornerR < kW; x++)
					BlendBandPx(bandRow + x, 255, 255, 255, 30);
			} else if (y == cardH - 1u) {
				for (uint32_t x = kCornerR; x + kCornerR < kW; x++)
					BlendBandPx(bandRow + x, 255, 255, 255, 20);
			}
		}

		// 2. Symmetric Header
		if (gy < kHeaderH) {
			BlitMask4(UiAssets::kLogoVIData, UiAssets::kLogoVIW, UiAssets::kLogoVIH,
				kPadL, 52, gy, (int)kW - kPadR, pal.accent[0], pal.accent[1], pal.accent[2]);

			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				if (y >= 54 && y < 118) {
					BlendBandPx(dy * kW + 180u, 255, 255, 255, 34);
					BlendBandPx(dy * kW + 181u, 255, 255, 255, 20);
				}
			}

			int rightEdge = (int)kW - kPadR;
			int titleMaxX = rightEdge;
			if (s.counter[0]) {
				int cx = rightEdge - (int)s.counterW;
				DrawTextBand(FONT_SMALL, s.counter, cx, 50, gy, rightEdge,
					pal.textDim[0], pal.textDim[1], pal.textDim[2], 205);
				titleMaxX = cx - 24;
			}

			int titleX = 212;
			int titleY = s.subTitle[0] ? 44 : 62;
			if (s.depth > 0) {
				BlitMask4(UiAssets::kChevLeftData, UiAssets::kChevW, UiAssets::kChevH,
					titleX, titleY + 11, gy, titleMaxX, 248, 247, 252, 130);
				titleX += 28;
			}
			if (s.subTitle[0]) {
				DrawTextBand(FONT_TITLE, s.title, titleX, titleY, gy, titleMaxX, 248, 247, 252);
				DrawTextBand(FONT_SMALL, s.subTitle, 212, 95, gy, titleMaxX,
					pal.textDim[0], pal.textDim[1], pal.textDim[2], 215);
			} else {
				DrawTextBand(FONT_TITLE, s.title, titleX, titleY, gy, titleMaxX, 248, 247, 252);
			}
		}

		// 3. Recessed Horizontal L1 / R1 Category Tab Bar
		uint32_t tabTop = kHeaderH;
		uint32_t tabBot = kHeaderH + kTabBarH;
		if (gy + 8 > tabTop && gy < tabBot) {
			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				if (y < tabTop || y >= tabBot) continue;
				uint32_t bandRow = dy * kW;
				for (uint32_t x = 1; x + 1 < kW; x++) BlendBandPx(bandRow + x, 14, 13, 22, 56);
				if (y == tabTop) {
					for (uint32_t x = 1; x + 1 < kW; x++) BlendBandPx(bandRow + x, 255, 255, 255, 16);
				} else if (y == tabBot - 1) {
					for (uint32_t x = 1; x + 1 < kW; x++) BlendBandPx(bandRow + x, 255, 255, 255, 22);
				}
			}

			const int capW = 64;
			const int capY0 = (int)tabTop + 31;
			const int capY1 = (int)tabTop + 73;
			DrawRoundedRectBand(kPadL, capY0, kPadL + capW, capY1, 10, gy, 255, 255, 255, 28);
			int l1w = (int)MeasureText(FONT_COND, "L1");
			DrawTextBand(FONT_COND, "L1", kPadL + (capW - l1w) / 2, capY0, gy, kPadL + capW, 244, 243, 249, 215);

			int r1x0 = (int)kW - kPadR - capW;
			DrawRoundedRectBand(r1x0, capY0, (int)kW - kPadR, capY1, 10, gy, 255, 255, 255, 28);
			int r1w = (int)MeasureText(FONT_COND, "R1");
			DrawTextBand(FONT_COND, "R1", r1x0 + (capW - r1w) / 2, capY0, gy, (int)kW - kPadR, 244, 243, 249, 215);

			if (s.tabCount > 0) {
				int areaX0 = kPadL + capW + 20;
				int areaW = (int)kW - areaX0 * 2;
				int slotW = areaW / s.tabCount;
				for (int i = 0; i < s.tabCount; i++) {
					const Menu::TabInfo& t = s.tabs[i];
					int sx0 = areaX0 + i * slotW;
					int sx1 = sx0 + slotW;
					int scx = (sx0 + sx1) / 2;

					if (t.active) {
						DrawRoundedRectBand(sx0 + 8, (int)tabTop + 16, sx1 - 8, (int)tabTop + 84, 14, gy, 255, 255, 255, 22);
					}

					if (t.icon > 0 && t.icon < UiAssets::kIconCount) {
						uint32_t iconIdx = (uint32_t)t.icon * 2u + (t.active ? 1u : 0u);
						const uint8_t* mask = UiAssets::kIconData + iconIdx * UiAssets::kIconStrideBytes;
						int ix = scx - (int)UiAssets::kIconSize / 2;
						int iy = (int)tabTop + 31;
						if (t.active)
							BlitMask4(mask, UiAssets::kIconSize, UiAssets::kIconSize, ix, iy, gy, sx1, 250, 249, 254, 255);
						else
							BlitMask4(mask, UiAssets::kIconSize, UiAssets::kIconSize, ix, iy, gy, sx1, 236, 235, 242, 114);
					}

					if (t.hasActiveCheats) {
						DrawDotBand(scx + 22, (int)tabTop + 29, 6, gy, pal.amber[0], pal.amber[1], pal.amber[2], 255);
					}
				}
				if (s.tabBarX1 > s.tabBarX0) {
					DrawRoundedRectBand((int)s.tabBarX0, (int)tabBot - 5, (int)s.tabBarX1, (int)tabBot, 2, gy,
						pal.accent[0], pal.accent[1], pal.accent[2], 255);
				}
			}
		}

		// 4. Optional A-Z Quick-Jump Strip
		if (s.letterNav) {
			uint32_t azTop = tabBot;
			uint32_t azBot = tabBot + kAzBarH;
			if (gy + 8 > azTop && gy < azBot) {
				int lx = kPadL;
				char chStr[2] = { 0, 0 };
				for (int i = 0; i < s.azCount; i++) {
					chStr[0] = s.azChars[i];
					int cw = (int)MeasureText(FONT_SMALL, chStr);
					if (i == s.azActive) {
						DrawTextBand(FONT_SMALL, chStr, lx, (int)azTop + 17, gy, (int)kW - 220, 244, 243, 248, 255);
						DrawRoundedRectBand(lx - 2, (int)azTop + 57, lx + cw + 2, (int)azTop + 62, 2, gy,
							pal.accent[0], pal.accent[1], pal.accent[2], 255);
					} else {
						DrawTextBand(FONT_SMALL, chStr, lx, (int)azTop + 17, gy, (int)kW - 220, 236, 235, 241, 92);
					}
					lx += cw + 22;
				}

				int dpadX = (int)kW - kPadR - (int)UiAssets::kDpadW;
				BlitMask4(UiAssets::kDpadData, UiAssets::kDpadW, UiAssets::kDpadH,
					dpadX, (int)azTop + 13, gy, (int)kW - kPadR, 236, 236, 241, 210);
				int jw = (int)MeasureText(FONT_SMALL, "Jump");
				DrawTextBand(FONT_SMALL, "Jump", dpadX - 14 - jw, (int)azTop + 17, gy, dpadX - 6, 236, 235, 241, 130);

				uint32_t lineY = azBot - 1;
				if (lineY >= gy && lineY < gy + 8) {
					uint32_t bandRow = (lineY - gy) * kW;
					for (uint32_t x = 0; x < kW; x++) BlendBandPx(bandRow + x, 255, 255, 255, 18);
				}
			}
		}

		// 5. Variable-Height Rows + Weighted Gliding Light-Frost Selection Bar
		if (gy + 8 > s.bodyTop && gy < s.bodyBot) {
			bool hasScroll = (s.maxScroll > 0);
			const int barX0 = 24;
			const int barX1 = (int)kW - 44; // constant gutter across scrolling & non-scrolling tabs
			const int barW = barX1 - barX0;

			// Render gliding light-frost focus pill behind rows
			int fBarY0 = (int)s.selBarY;
			int fBarY1 = fBarY0 + (int)kRowH;
			if (s.count > 0 && s.visSel > 0) {
				int by0 = fBarY0 + 3;
				int by1 = fBarY1 - 3;
				if ((int)gy < by1 && (int)(gy + 8) > by0) {
					const int rad = 17;
					const int r2 = rad * rad;
					int inL = barX0 + rad, inR = barX1 - 1 - rad;
					int inT = by0 + rad, inB = by1 - 1 - rad;
					for (uint32_t dy = 0; dy < 8; dy++) {
						int py = (int)(gy + dy);
						if (py < by0 || py >= by1) continue;
						int cdy = (py < inT) ? (inT - py) : (py > inB ? (py - inB) : 0);
						uint32_t bandRow = dy * kW;
						for (int px = barX0; px < barX1; px++) {
							int cdx = (px < inL) ? (inL - px) : (px > inR ? (px - inR) : 0);
							uint8_t a = 252;
							if (cdx && cdy) {
								int d2 = cdx * cdx + cdy * cdy;
								if (d2 > r2) continue;
								if (d2 + rad > r2) a = 150;
							}
							uint32_t t = (uint32_t)(px - barX0) * 255u / (uint32_t)(barW > 1 ? barW - 1 : 1);
							uint32_t inv = 255u - t;
							uint8_t sr = (uint8_t)((pal.selL[0] * inv + pal.selR[0] * t) / 255u);
							uint8_t sg = (uint8_t)((pal.selL[1] * inv + pal.selR[1] * t) / 255u);
							uint8_t sb = (uint8_t)((pal.selL[2] * inv + pal.selR[2] * t) / 255u);
							BlendBandPx(bandRow + (uint32_t)px, sr, sg, sb, a);
						}
					}
				}
			}

			for (int r = 0; r < s.count; r++) {
				int ry0 = (int)s.rowY[r];
				int rH = (int)s.rowH[r];
				int ry1 = ry0 + rH;
				if (ry1 <= (int)gy || ry0 >= (int)(gy + 8)) continue;

				const Menu::Item& it = s.items[r];
				bool sel = (s.first + r == s.selected);

				if (it.isSection) {
					DrawTextBand(FONT_SMALL, it.text, kPadL, ry0 + 18, gy, barX1,
						pal.accent[0], pal.accent[1], pal.accent[2], 225, true);
					continue;
				}

				// Overlap-safe foreground polarity so text never turns illegible mid-glide
				int ovT = ry0 > fBarY0 ? ry0 : fBarY0;
				int ovB = ry1 < fBarY1 ? ry1 : fBarY1;
				bool dark = (ovB - ovT) > (rH / 2);
				int shake = (sel && s.selShakeX != 0) ? (int)s.selShakeX : 0;

				const uint8_t* fg = dark ? pal.textDark : (it.disabled ? pal.textDim : pal.textLight);
				int textX = kPadL + shake;

				if (it.icon > 0 && it.icon < UiAssets::kIconCount) {
					uint32_t iconIdx = (uint32_t)it.icon * 2u + (dark ? 1u : 0u);
					const uint8_t* iconMask = UiAssets::kIconData + iconIdx * UiAssets::kIconStrideBytes;
					int iy = (int)ry0 + ((int)rH - (int)UiAssets::kIconSize) / 2;
					BlitMask4(iconMask, UiAssets::kIconSize, UiAssets::kIconSize,
						textX, iy, gy, textX + (int)UiAssets::kIconSize + 4,
						fg[0], fg[1], fg[2], dark ? (it.disabled ? 150 : 255) : (it.disabled ? 140 : 210));
					if (it.pinned) {
						if (dark) {
							DrawDotBand(textX + 2, iy + 2, 10, gy, pal.selL[0], pal.selL[1], pal.selL[2], 255);
							DrawDotBand(textX + 2, iy + 2, 7, gy, pal.amberDark[0], pal.amberDark[1], pal.amberDark[2], 255);
						} else {
							DrawDotBand(textX + 2, iy + 2, 10, gy, pal.bgTop[0], pal.bgTop[1], pal.bgTop[2], 240);
							DrawDotBand(textX + 2, iy + 2, 7, gy, pal.amber[0], pal.amber[1], pal.amber[2], 255);
						}
					}
					textX += 68;
				}

				int rightCursor = barX1 - 28 + shake;
				if (rightCursor > barX1 - 12) rightCursor = barX1 - 12;
				int textLimit = rightCursor;
				int midY = (int)ry0 + (int)rH / 2;

				if (it.isToggle) {
					int vw = (int)s.valueW[r];
					int vx = rightCursor - vw;
					int vy = (int)ry0 + ((int)rH - (int)UiAssets::kFontSmallHeight) / 2;
					const uint8_t* vc = dark ? pal.textDark : pal.textLight;
					if (it.activeVal) {
						const uint8_t* dc = dark ? pal.accentDark : pal.accent;
						DrawTextBand(FONT_SMALL, it.value, vx, vy, gy, rightCursor, vc[0], vc[1], vc[2]);
						DrawDotBand(vx - 18, midY, 7, gy, dc[0], dc[1], dc[2]);
						textLimit = vx - 40;
					} else {
						DrawTextBand(FONT_SMALL, it.value, vx, vy, gy, rightCursor, vc[0], vc[1], vc[2], dark ? 136 : 118);
						textLimit = vx - 24;
					}
				} else if (it.isInt) {
					const uint8_t* vc = dark ? pal.textDark : pal.textLight;
					uint8_t arrA = dark ? 135 : 115;
					int arrY = midY - (int)UiAssets::kChevH / 2;
					int arrRX = rightCursor - (int)UiAssets::kChevW;
					BlitMask4(UiAssets::kChevRightData, UiAssets::kChevW, UiAssets::kChevH,
						arrRX, arrY, gy, rightCursor, vc[0], vc[1], vc[2], arrA);
					int curX = arrRX - 14;

					if (it.intStyle == Menu::INT_STARS) {
						int maxStars = (it.intMax > 0 && it.intMax <= 6) ? (int)it.intMax : 6;
						const int starStep = (maxStars >= 6) ? 35 : 38;
						int totalStarW = maxStars * starStep - (starStep - (int)UiAssets::kStarSize);
						int sx0 = curX - totalStarW;
						int sy0 = midY - (int)UiAssets::kStarSize / 2;
						for (int st = 0; st < maxStars; st++) {
							bool filled = (st < it.intVal);
							uint8_t sa = filled ? 255 : (dark ? 52 : 58);
							BlitMask4(UiAssets::kStarData, UiAssets::kStarSize, UiAssets::kStarSize,
								sx0 + st * starStep, sy0, gy, curX, vc[0], vc[1], vc[2], sa);
						}
						curX = sx0 - 14;
					} else if (it.intStyle == Menu::INT_SLIDER) {
						int vw = (int)s.valueW[r];
						int vx = curX - vw;
						int vy = (int)ry0 + ((int)rH - (int)UiAssets::kFontSmallHeight) / 2;
						DrawTextBand(FONT_SMALL, it.value, vx, vy, gy, curX, vc[0], vc[1], vc[2]);
						curX = vx - 18;

						int trW = 136;
						int trX0 = curX - trW;
						int trY0 = midY - 4;
						int trY1 = midY + 5;
						DrawRoundedRectBand(trX0, trY0, curX, trY1, 4, gy, vc[0], vc[1], vc[2], dark ? 42 : 48);
						int span = (int)it.intMax - (int)it.intMin;
						int fillW = (span > 0) ? (((int)it.intVal - (int)it.intMin) * trW) / span : trW;
						if (fillW < 0) fillW = 0;
						if (fillW > trW) fillW = trW;
						if (fillW > 0) DrawRoundedRectBand(trX0, trY0, trX0 + fillW, trY1, 4, gy, vc[0], vc[1], vc[2], 255);
						curX = trX0 - 14;
					} else {
						int vw = (int)s.valueW[r];
						int vx = curX - vw;
						int vy = (int)ry0 + ((int)rH - (int)UiAssets::kFontSmallHeight) / 2;
						DrawTextBand(FONT_SMALL, it.value, vx, vy, gy, curX, vc[0], vc[1], vc[2]);
						curX = vx - 14;
					}

					int arrLX = curX - (int)UiAssets::kChevW;
					BlitMask4(UiAssets::kChevLeftData, UiAssets::kChevW, UiAssets::kChevH,
						arrLX, arrY, gy, curX, vc[0], vc[1], vc[2], arrA);
					textLimit = arrLX - 20;
				} else if (it.isSpawn) {
					if (dark) {
						int sw = (int)MeasureUpperText(FONT_SMALL, "SPAWN");
						int sx = rightCursor - sw;
						int sy = (int)ry0 + ((int)rH - (int)UiAssets::kFontSmallHeight) / 2;
						DrawTextBand(FONT_SMALL, "SPAWN", sx, sy, gy, rightCursor,
							pal.textDark[0], pal.textDark[1], pal.textDark[2], 185, true);
						textLimit = sx - 20;
					} else {
						int chevX = rightCursor - (int)UiAssets::kChevW;
						BlitMask4(UiAssets::kChevRightData, UiAssets::kChevW, UiAssets::kChevH,
							chevX, midY - (int)UiAssets::kChevH / 2, gy, rightCursor,
							pal.textLight[0], pal.textLight[1], pal.textLight[2], 88);
						int rc = chevX - 16;
						if (it.value[0]) {
							int vw = (int)s.valueW[r];
							int vx = rc - vw;
							int vy = (int)ry0 + ((int)rH - (int)UiAssets::kFontSmallHeight) / 2;
							DrawTextBand(FONT_SMALL, it.value, vx, vy, gy, rc,
								pal.textDim[0], pal.textDim[1], pal.textDim[2], 185);
							rc = vx - 20;
						}
						textLimit = rc;
					}
				} else {
					if (it.hasChevron) {
						int chevX = rightCursor - (int)UiAssets::kChevW;
						const uint8_t* cc = dark ? pal.textDark : pal.textLight;
						BlitMask4(UiAssets::kChevRightData, UiAssets::kChevW, UiAssets::kChevH,
							chevX, midY - (int)UiAssets::kChevH / 2, gy, rightCursor,
							cc[0], cc[1], cc[2], dark ? 175 : 88);
						rightCursor = chevX - 16;
					}
					if (it.value[0]) {
						int vw = (int)s.valueW[r];
						int vx = rightCursor - vw;
						int vy = (int)ry0 + ((int)rH - (int)UiAssets::kFontSmallHeight) / 2;
						const uint8_t* vc = dark ? pal.textDark : pal.textDim;
						uint8_t va = it.disabled ? (dark ? 135 : 155) : (dark ? 200 : 210);
						DrawTextBand(FONT_SMALL, it.value, vx, vy, gy, rightCursor, vc[0], vc[1], vc[2], va);
						rightCursor = vx - 20;
					}
					textLimit = rightCursor;
				}

				int ty = (int)ry0 + ((int)rH - (int)UiAssets::kFontMainHeight) / 2;
				int lblLimit = textLimit;
				if (it.keyBtn >= Menu::BTN_CROSS && it.keyBtn <= Menu::BTN_L3) {
					lblLimit -= (int)UiAssets::kBtnInlineSize + 18;
				}
				uint8_t txtA = (dark && it.disabled) ? 145 : 255;
				DrawTextBand(FONT_MAIN, it.text, textX, ty, gy, lblLimit, fg[0], fg[1], fg[2], txtA);
				if (it.keyBtn >= Menu::BTN_CROSS && it.keyBtn <= Menu::BTN_L3) {
					int tw = (int)MeasureText(FONT_MAIN, it.text);
					int btnX = textX + tw + 14;
					if (btnX + (int)UiAssets::kBtnInlineSize <= textLimit) {
						int btnY = (int)ry0 + ((int)rH - (int)UiAssets::kBtnInlineSize) / 2;
						int bIdx = (int)it.keyBtn - 1;
						BlitMask4(UiAssets::kBtnInlineData + bIdx * UiAssets::kBtnInlineStrideBytes,
							UiAssets::kBtnInlineSize, UiAssets::kBtnInlineSize,
							btnX, btnY, gy, textLimit,
							fg[0], fg[1], fg[2], dark ? 225 : (it.disabled ? 130 : 210));
					}
				}
			}

			// Flush edge-to-edge viewport clip + C1 smoothstep top/bottom dissolve
			if (s.fadeTopStrength > 0 || s.fadeBotStrength > 0 || gy < s.bodyTop || gy + 8 > s.bodyBot) {
				const uint32_t fadeH = kScrollFadeH;
				for (uint32_t dy = 0; dy < 8; dy++) {
					uint32_t y = gy + dy;
					uint32_t fa = 0u;
					if (y < s.bodyTop || y >= s.bodyBot) {
						fa = 255u;
					} else {
						if (s.fadeTopStrength > 0 && y < s.bodyTop + fadeH) {
							uint32_t d = y - s.bodyTop;
							uint32_t u = ((fadeH - d) * 255u) / fadeH;
							uint32_t u2 = (u * u + 127u) / 255u;
							uint32_t sm = (u2 * (765u - 2u * u) + 127u) / 255u;
							if (sm > 255u) sm = 255u;
							fa = (sm * (uint32_t)s.fadeTopStrength + 127u) / 255u;
						}
						if (s.fadeBotStrength > 0 && y + fadeH >= s.bodyBot) {
							uint32_t d = (s.bodyBot - 1u) - y;
							uint32_t u = ((fadeH - d) * 255u) / fadeH;
							uint32_t u2 = (u * u + 127u) / 255u;
							uint32_t sm = (u2 * (765u - 2u * u) + 127u) / 255u;
							if (sm > 255u) sm = 255u;
							uint32_t fb = (sm * (uint32_t)s.fadeBotStrength + 127u) / 255u;
							if (fb > fa) fa = fb;
						}
					}
					if (fa == 0u) continue;
					uint32_t t = (cardH > 1) ? ((y * 255u) / (cardH - 1u)) : 0u;
					uint32_t invT = 255u - t;
					uint8_t bgR = (uint8_t)((pal.bgTop[0] * invT + pal.bgBot[0] * t) / 255u);
					uint8_t bgG = (uint8_t)((pal.bgTop[1] * invT + pal.bgBot[1] * t) / 255u);
					uint8_t bgB = (uint8_t)((pal.bgTop[2] * invT + pal.bgBot[2] * t) / 255u);
					uint32_t initR = (bgR * tintA + 127u) / 255u;
					uint32_t initG = (bgG * tintA + 127u) / 255u;
					uint32_t initB = (bgB * tintA + 127u) / 255u;
					uint32_t invF = 255u - fa;
					uint32_t bandRow = dy * kW;
					for (int px = 1; px < barX1; px++) {
						uint32_t idx = bandRow + (uint32_t)px;
						uint32_t cur = s_band[idx];
						uint32_t r = ((cur & 0xFFu) * invF + initR * fa + 127u) / 255u;
						uint32_t g = (((cur >> 8) & 0xFFu) * invF + initG * fa + 127u) / 255u;
						uint32_t b = (((cur >> 16) & 0xFFu) * invF + initB * fa + 127u) / 255u;
						s_band[idx] = r | (g << 8) | (b << 16);
						s_wBand[idx] = (uint8_t)((s_wBand[idx] * invF + w0 * fa + 127u) / 255u);
					}
				}
			}

			if (hasScroll) {
				int trX0 = (int)kW - 22, trX1 = (int)kW - 16;
				int trY0 = (int)s.bodyTop + 20, trY1 = (int)s.bodyBot - 20;
				int trH = trY1 - trY0;
				DrawRoundedRectBand(trX0, trY0, trX1, trY1, 3, gy, 255, 255, 255, 24);
				int thumbH = (s.contentH > 0) ? (int)(((uint64_t)trH * s.viewH) / s.contentH) : trH;
				if (thumbH < 64) thumbH = 64;
				if (thumbH > trH) thumbH = trH;
				int thumbY0 = trY0 + (int)(((uint64_t)(trH - thumbH) * s.scrollPx) / s.maxScroll);
				DrawRoundedRectBand(trX0, thumbY0, trX1, thumbY0 + thumbH, 3, gy, 242, 241, 246, 175);
			}
		}

		// 6. Bottom Interior Contextual Helper Description
		if (s.desc[0]) {
			uint32_t descTop = cardH - kDescH;
			if (gy + 8 > descTop && gy < cardH) {
				for (uint32_t dy = 0; dy < 8; dy++) {
					uint32_t y = gy + dy;
					if (y < descTop || y + 1u >= cardH) continue;
					uint32_t bandRow = dy * kW;
					for (uint32_t x = 1; x + 1 < kW; x++) BlendBandPx(bandRow + x, 14, 13, 22, 56);
					if (y == descTop) {
						for (uint32_t x = 1; x + 1 < kW; x++) BlendBandPx(bandRow + x, 255, 255, 255, 20);
					}
				}
				DrawTextBand(FONT_SMALL, s.desc, kPadL, (int)descTop + 34, gy, (int)kW - kPadR, 236, 235, 242, 168);
			}
		}
	}

	uint32_t ComputePromptKey(const Snapshot& s);

	void RebuildFgCache()
	{
		const Snapshot& s = g_snap;
		s_cacheSentinel = MakeSentinelFb(s.rev % 63u);
		s_panelFadeSentinel = MakeSentinelFb(63u);
		uint32_t cardRows = s.cardH / 8u;
		uint32_t rows = s.activeH / 8u;
		if (rows > kMaxBlockRows) rows = kMaxBlockRows;
		bool useBlur = g_panelBlur.captured && s.opacity < 100;
		s_promptActiveCount = 0;
		if (g_fgCache) {
			uint32_t tmpFg[32];
			for (uint32_t by = 0; by < rows; by++) {
				RenderBand(by * 8u);
				if (by < cardRows) {
					for (uint32_t bx = 0; bx < kBlockCols; bx++) {
						uint32_t blkIdx = by * kBlockCols + bx;
						PackFgBlock(tmpFg, bx * 4u);
						CompositeBlockGrid(&g_fgCache[blkIdx * 32u], tmpFg, bx, by, g_panelBlur.out, kBlurW, useBlur);
					}
				} else {
					for (uint32_t bx = 0; bx < kBlockCols; bx++) {
						uint32_t blkIdx = by * kBlockCols + bx;
						uint32_t* blk = &g_fgCache[blkIdx * 32u];
						PackFgBlock(blk, bx * 4u);
						bool any = false;
						for (uint32_t i = 0; i < 32u; i++) {
							if ((blk[i] >> 24) < 255u) { any = true; break; }
						}
						if (any && s_promptActiveCount < (sizeof(s_promptActiveBlocks) / sizeof(s_promptActiveBlocks[0]))) {
							s_promptActiveBlocks[s_promptActiveCount++] = blkIdx;
						}
					}
				}
			}
		}
		s_cacheRev = s.rev;
		s_cacheCardH = s.cardH;
		s_cachePromptKey = ComputePromptKey(s);
		s_cacheHasDesc = (s.desc[0] != 0);
		s_cacheHasBlur = useBlur;
		s_cacheHdr = g_hdrMode;
		s_cacheBuilt = true;
		g_cacheValid = true;
	}

	uint32_t ComputePromptKey(const Snapshot& s)
	{
		return ((uint32_t)s.selDisabled << 0) |
		       ((uint32_t)s.selIsToggle << 1) |
		       ((uint32_t)s.selIsInt << 2) |
		       ((uint32_t)s.selIsSpawn << 3) |
		       ((uint32_t)s.selPinnable << 4) |
		       ((uint32_t)s.selPinned << 5) |
		       ((uint32_t)s.letterNav << 6) |
		       (((uint32_t)(s.depth > 0 ? 1 : 0)) << 7) |
		       ((uint32_t)s.selHasTriSave << 8) |
		       ((uint32_t)s.selHasSqClear << 9) |
		       ((uint32_t)s.selConfirming << 10) |
		       (((uint32_t)(uint8_t)s.selCrossLbl[0]) << 12);
	}

	bool SnapshotMatches(const Snapshot& a, const Snapshot& b)
	{
		if (!a.open || !b.open || a.opacity != b.opacity ||
			a.depth != b.depth || a.tabCount != b.tabCount ||
			a.count != b.count || a.selected != b.selected || a.first != b.first ||
			a.selPinnable != b.selPinnable || a.selPinned != b.selPinned ||
			a.selDisabled != b.selDisabled || a.selIsToggle != b.selIsToggle ||
			a.selIsInt != b.selIsInt || a.selIsSpawn != b.selIsSpawn ||
			a.selHasTriSave != b.selHasTriSave || a.selHasSqClear != b.selHasSqClear ||
			a.selConfirming != b.selConfirming ||
			a.letterNav != b.letterNav || a.azCount != b.azCount || a.azActive != b.azActive ||
			a.selPos != b.selPos || a.selTotal != b.selTotal || a.visSel != b.visSel ||
			a.scrollPx != b.scrollPx || a.maxScroll != b.maxScroll ||
			a.fadeTopStrength != b.fadeTopStrength || a.fadeBotStrength != b.fadeBotStrength ||
			a.selBarY != b.selBarY || a.tabBarX0 != b.tabBarX0 || a.tabBarX1 != b.tabBarX1 ||
			a.selShakeX != b.selShakeX ||
			a.cardH != b.cardH || a.activeH != b.activeH) return false;
		if (strcmp(a.title, b.title) != 0 || strcmp(a.subTitle, b.subTitle) != 0 ||
			strcmp(a.counter, b.counter) != 0 || strcmp(a.desc, b.desc) != 0 ||
			strcmp(a.selCrossLbl, b.selCrossLbl) != 0) return false;
		for (int i = 0; i < a.tabCount; i++) {
			if (a.tabs[i].icon != b.tabs[i].icon || a.tabs[i].active != b.tabs[i].active ||
				a.tabs[i].hasActiveCheats != b.tabs[i].hasActiveCheats) return false;
		}
		for (int i = 0; i < a.azCount; i++) {
			if (a.azChars[i] != b.azChars[i]) return false;
		}
		for (int i = 0; i < a.count; i++) {
			if (a.rowY[i] != b.rowY[i] || a.rowH[i] != b.rowH[i]) return false;
			const Menu::Item& x = a.items[i];
			const Menu::Item& y = b.items[i];
			if (x.icon != y.icon || x.keyBtn != y.keyBtn || x.intStyle != y.intStyle || x.intVal != y.intVal ||
				x.disabled != y.disabled || x.pinned != y.pinned || x.isSection != y.isSection ||
				x.activeVal != y.activeVal || x.hasChevron != y.hasChevron ||
				x.isToggle != y.isToggle || x.isInt != y.isInt || x.isSpawn != y.isSpawn ||
				x.confirming != y.confirming)
				return false;
			if (strcmp(x.text, y.text) != 0 || strcmp(x.value, y.value) != 0) return false;
		}
		return true;
	}
}

namespace Detail {
	uint32_t PanelCacheRev()   { return s_cacheBuilt ? s_cacheRev : 0u; }
	uint32_t PanelCacheCardH() { return s_cacheBuilt ? s_cacheCardH : 0u; }

	uint64_t PreparePanelCache()
	{
		if (!g_snap.open && !g_closing) {
			s_cacheBuilt = false;
			return 0;
		}
		if (g_snap.cardH == 0 || g_snap.activeH == 0) return 0;
		bool wantBlur = g_panelBlur.captured && g_snap.opacity < 100;
		if (!g_cacheValid || !s_cacheBuilt || s_cacheRev != g_snap.rev || s_cacheCardH != g_snap.cardH ||
			s_cacheHasBlur != wantBlur || s_cacheHdr != g_hdrMode) {
			uint64_t t0 = sceKernelGetProcessTime();
			RebuildFgCache();
			return sceKernelGetProcessTime() - t0;
		}
		return 0;
	}

	bool DrawPanel(uint64_t buffer, int bufIdx, bool allowBlur, uint64_t nowMs, uint64_t fseq, bool isFrontBuf, DrawStats* stats)
	{
		if (!g_snap.open && !g_closing) return false;
		if (g_snap.cardH == 0 || g_snap.activeH == 0) return false;

		uint32_t openFade255 = 255u;
		if (g_closing) {
			uint64_t el = (nowMs >= g_closeStartMs) ? (nowMs - g_closeStartMs) : 0u;
			if (el >= kPanelFadeOutMs) return false;
			uint32_t rem = (uint32_t)(((kPanelFadeOutMs - el) * 255u) / kPanelFadeOutMs);
			openFade255 = (rem * rem) / 255u;
			if (openFade255 == 0u) return false;
		} else if (g_openStartMs > 0 && nowMs >= g_openStartMs) {
			uint64_t el = nowMs - g_openStartMs;
			if (el < kPanelFadeInMs) {
				uint32_t inv = (uint32_t)(((kPanelFadeInMs - el) * 255u) / kPanelFadeInMs);
				openFade255 = 255u - ((inv * inv) / 255u);
				if (openFade255 < 24u) openFade255 = 24u;
			}
		}

		bool canRead = (bufIdx >= 0 && bufIdx < kMaxDispBufs && g_readable[bufIdx]);
		int matches = (canRead && g_sentinelPx[bufIdx] != 0)
			? CountPanelSentinels(buffer, g_sentinelPx[bufIdx], g_sentBotY[bufIdx]) : 0;
		if (!isFrontBuf && matches >= 2 && matches < 6) return false;
		bool allIntact = (matches == 6);
		bool hasAnyPanel = (matches >= 4);

		if (openFade255 < 255u) {
			if (hasAnyPanel) return false;
			if (fseq != 0 && bufIdx >= 0 && bufIdx < kMaxDispBufs && fseq == g_panelFadeSeq[bufIdx]) return false;
		} else if (s_cacheBuilt && s_cacheHdr == g_hdrMode && allIntact && g_sentinelPx[bufIdx] == s_cacheSentinel) {
			return false;
		}

		bool capturedNow = false;
		bool hadBlurBefore = g_panelBlur.captured;
		if (allowBlur && canRead && g_snap.opacity < 100 && !hasAnyPanel && !g_closing) {
			uint64_t tb0 = stats ? sceKernelGetProcessTime() : 0u;
			capturedNow = CaptureSmoothBg(buffer, nowMs, g_snap.cardH);
			if (stats) stats->blurUs += sceKernelGetProcessTime() - tb0;
			if (capturedNow) g_cacheValid = false;
		}

		// Golden rule: NEVER rebuild g_fgCache during a VBlank blit once built!
		// Only build synchronously on the very first frame (after open / HDR format change / first blur capture).
		// All tab switches, scrolls, and steady-state blur updates rebuild in Phase 3 right AFTER blitting!
		bool mustBuildNow = (!s_cacheBuilt) || (s_cacheHdr != g_hdrMode) || (s_cacheCardH == 0) ||
			(!hadBlurBefore && g_panelBlur.captured && g_snap.opacity < 100);
		if (mustBuildNow) {
			uint64_t tr0 = stats ? sceKernelGetProcessTime() : 0u;
			RebuildFgCache();
			if (stats) stats->rebuildUs += sceKernelGetProcessTime() - tr0;
		}
		if (!g_fgCache || s_cacheCardH == 0) return capturedNow;

		// Always use the metadata matching what is ACTUALLY stored in g_fgCache right now
		const uint32_t cardH = s_cacheCardH;
		const uint32_t cardRows = cardH / 8u;
		const uint32_t kCornerCols = (kCornerR + 3u) / 4u;
		const uint32_t kCornerRows = (kCornerR + 7u) / 8u;
		const bool hasDesc = s_cacheHasDesc;
		const uint32_t promptKey = s_cachePromptKey;
		const bool prevWasFull = allIntact && bufIdx >= 0 && bufIdx < kMaxDispBufs &&
			g_sentinelPx[bufIdx] != s_panelFadeSentinel;
		const bool sameLayoutOnDirty = prevWasFull && s_panelLastCardH[bufIdx] == cardH;
		const bool skipDirtyCorners = sameLayoutOnDirty && openFade255 == 255u &&
			s_panelLastHasDesc[bufIdx] == hasDesc;
		const bool skipDirtyPrompts = sameLayoutOnDirty && openFade255 == 255u &&
			s_panelLastPromptKey[bufIdx] == promptKey;
		const uint32_t stampSent = (openFade255 == 255u) ? s_cacheSentinel : s_panelFadeSentinel;

		uint8_t* dst = (uint8_t*)buffer;

		// 1. Card interior: pure sequential streaming stores from pre-packed g_fgCache (~0.4 ms!)
		uint64_t t1 = stats ? sceKernelGetProcessTime() : 0u;
		if (openFade255 == 255u) {
			for (uint32_t by = 0; by < cardRows; by++) {
				bool yCorner = (by < kCornerRows || by + kCornerRows >= cardRows);
				uint32_t bxStart = yCorner ? kCornerCols : 0u;
				uint32_t bxEnd   = yCorner ? (kBlockCols - kCornerCols) : kBlockCols;
				uint32_t rowBase = by * kBlockCols;
				for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
					uint32_t blkIdx = rowBase + bx;
					__m128i* d = (__m128i*)(dst + g_tileOffs[blkIdx]);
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
			// Open/close fade: chunk-batched MOVNTDQA read -> L1 blend -> streaming write
			for (uint32_t by = 0; by < cardRows; by++) {
				bool yCorner = (by < kCornerRows || by + kCornerRows >= cardRows);
				uint32_t bxStart = yCorner ? kCornerCols : 0u;
				uint32_t bxEnd   = yCorner ? (kBlockCols - kCornerCols) : kBlockCols;
				uint32_t rowBase = by * kBlockCols;
				if (canRead) {
					for (uint32_t bxBase = bxStart; bxBase < bxEnd; bxBase += 64u) {
						uint32_t cnt = bxEnd - bxBase;
						if (cnt > 64u) cnt = 64u;
						for (uint32_t i = 0; i < cnt; i++) {
							const __m128i* cs = (const __m128i*)(dst + g_tileOffs[rowBase + bxBase + i]);
							__m128i* cd = (__m128i*)s_fadeChunkCur[i];
							for (int k = 0; k < 8; k++) cd[k] = _mm_stream_load_si128((__m128i*)(cs + k));
						}
						for (uint32_t i = 0; i < cnt; i++) {
							const uint32_t* fb = &g_fgCache[(rowBase + bxBase + i) * 32u];
							uint32_t* cur = s_fadeChunkCur[i];
							for (uint32_t p = 0; p < 32u; p++) {
								cur[p] = BlendFbPx(cur[p], fb[p], (uint8_t)openFade255);
							}
						}
						for (uint32_t i = 0; i < cnt; i++) {
							__m128i* d = (__m128i*)(dst + g_tileOffs[rowBase + bxBase + i]);
							const __m128i* s = (const __m128i*)s_fadeChunkCur[i];
							for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_load_si128(s + k));
						}
					}
				} else {
					for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
						uint32_t blkIdx = rowBase + bx;
						__m128i* d = (__m128i*)(dst + g_tileOffs[blkIdx]);
						const __m128i* s = (const __m128i*)&g_fgCache[blkIdx * 32u];
						for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_load_si128(s + k));
					}
				}
			}
		}
		if (stats) stats->cardUs += sceKernelGetProcessTime() - t1;

		// 2. Rounded corners (batched MOVNTDQA read -> blend -> stream write)
		uint64_t t2 = stats ? sceKernelGetProcessTime() : 0u;
		if (!skipDirtyCorners) {
			DrawBatchedCorners(buffer, g_fgCache, g_tileOffs, kBlockCols, cardRows,
				kW, cardH, canRead, openFade255, !hasAnyPanel);
		}
		if (stats) stats->cornersUs += sceKernelGetProcessTime() - t2;

		// 3. Stamp 6-point sentinels across top, middle & bottom gutters
		uint32_t botY = (cardH >= 16u) ? (cardH - 8u) : 8u;
		if (stampSent) {
			uint32_t sy[6] = { kSentTopY, kSentTopY, kSentMidY, kSentMidY, botY, botY };
			for (int si = 0; si < 6; si++) {
				*(volatile uint32_t*)(dst + TiledOffset(kX + kSentX[si], kY + sy[si])) = stampSent;
			}
		}

		// 4. Bottom control prompts (only active non-empty blocks, batched MOVNTDQA)
		uint64_t t3 = stats ? sceKernelGetProcessTime() : 0u;
		if (!skipDirtyPrompts && s_promptActiveCount > 0) {
			DrawBatchedPrompts(buffer, g_fgCache, g_tileOffs,
				s_promptActiveBlocks, s_promptActiveCount, canRead, openFade255);
		}
		if (stats) stats->promptsUs += sceKernelGetProcessTime() - t3;

		// 5. Outer drop shadow LAST (batched MOVNTDQA + LUT, zero sqrt/div)
		uint64_t t4 = stats ? sceKernelGetProcessTime() : 0u;
		if (canRead && !hasAnyPanel) {
			DrawOuterDropShadow(buffer, kX, kY, kW, cardH, openFade255);
		}
		if (stats) stats->shadowUs += sceKernelGetProcessTime() - t4;

		if (bufIdx >= 0 && bufIdx < kMaxDispBufs) {
			g_sentinelPx[bufIdx] = stampSent;
			g_sentBotY[bufIdx] = botY;
			g_panelFadeSeq[bufIdx] = fseq;
			s_panelLastCardH[bufIdx] = cardH;
			s_panelLastPromptKey[bufIdx] = promptKey;
			s_panelLastHasDesc[bufIdx] = hasDesc;
		}
		return capturedNow;
	}
}

void Publish(bool open)
{
	Snapshot& s = g_snap;
	uint64_t now = NowMs();
	if (!open) {
		if (s.open) {
			s.open = false;
			g_closing = true;
			g_closeStartMs = now;
			memset(g_panelFadeSeq, 0, sizeof(g_panelFadeSeq));
		}
		s_animValid = false;
		return;
	}
	if (!s.open) {
		g_closing = false;
		g_openStartMs = now;
		memset(g_panelFadeSeq, 0, sizeof(g_panelFadeSeq));
		s_animValid = false;
	}

	Snapshot& nxt = g_nextSnap;
	memset(&nxt, 0, sizeof(nxt));
	nxt.open = true;
	nxt.opacity = PinStore::GetOpacity();
	nxt.letterNav = Menu::LetterNav();
	nxt.depth = Menu::Depth();

	nxt.tabCount = Menu::VisibleTabCount();
	if (nxt.tabCount > kMaxTabs) nxt.tabCount = kMaxTabs;
	int activeTabIdx = 0;
	for (int i = 0; i < nxt.tabCount; i++) {
		Menu::GetVisibleTab(i, &nxt.tabs[i]);
		if (nxt.tabs[i].active) activeTabIdx = i;
	}

	// Compute target active-tab underline bounds
	int tgtTabX0 = 0, tgtTabX1 = 0;
	if (nxt.tabCount > 0) {
		const int capW = 64;
		int areaX0 = kPadL + capW + 20;
		int areaW = (int)kW - areaX0 * 2;
		int slotW = areaW / nxt.tabCount;
		int sx0 = areaX0 + activeTabIdx * slotW;
		tgtTabX0 = sx0 + 20;
		tgtTabX1 = sx0 + slotW - 20;
	}

	snprintf(nxt.title, sizeof(nxt.title), "%s", Menu::CurrentTitle());
	snprintf(nxt.subTitle, sizeof(nxt.subTitle), "%s", Menu::SubTitle());

	int total = Menu::ItemCount();
	nxt.selected = Menu::Selected();
	// Flush edge-to-edge viewport right under tabBot (or azBot)
	nxt.bodyTop = kHeaderH + kTabBarH + (nxt.letterNav ? kAzBarH : 0);

	uint64_t dtMs = (s_animLastMs > 0 && now > s_animLastMs) ? (now - s_animLastMs) : 16u;
	if (dtMs < 4u) dtMs = 4u;
	if (dtMs > 50u) dtMs = 50u;
	s_animLastMs = now;

	bool pageChanged = (!s_animValid) || (activeTabIdx != s_animLastTab) ||
		(nxt.depth != s_animLastDepth) || (nxt.letterNav != s_animLastLetterNav) ||
		(strcmp(nxt.title, s_animLastTitle) != 0);

	if (total > 0) {
		if (nxt.selected < 0) nxt.selected = 0;
		if (nxt.selected >= total) nxt.selected = total - 1;

		// Populate selected item metadata immediately (even during fast scroll glides)
		const Menu::Item& selIt = Menu::GetItem(nxt.selected);
		nxt.selDisabled = selIt.disabled;
		nxt.selIsToggle = selIt.isToggle;
		nxt.selIsInt = selIt.isInt;
		nxt.selIsSpawn = selIt.isSpawn;
		nxt.selHasTriSave = selIt.hasTriSave;
		nxt.selHasSqClear = selIt.hasSqClear;
		nxt.selConfirming = selIt.confirming;
		snprintf(nxt.selCrossLbl, sizeof(nxt.selCrossLbl), "%s", selIt.crossLabel);
		snprintf(nxt.desc, sizeof(nxt.desc), "%s", selIt.desc);
		if (selIt.pinKey[0] != 0) {
			nxt.selPinnable = true;
			nxt.selPinned = selIt.pinned;
		}

		int selTotal = 0, selPos = 0;
		char allLetters[32];
		int allLetterCount = 0;
		char curLetter = ToUpperCh(selIt.text[0]);

		for (int i = 0; i < total; i++) {
			const Menu::Item& it = Menu::GetItem(i);
			if (!it.isSection) {
				selTotal++;
				if (i <= nxt.selected) selPos = selTotal;
				if (nxt.letterNav) {
					char ch = ToUpperCh(it.text[0]);
					if (allLetterCount == 0 || allLetters[allLetterCount - 1] != ch) {
						if (allLetterCount < 32) allLetters[allLetterCount++] = ch;
					}
				}
			}
		}
		nxt.selTotal = selTotal;
		nxt.selPos = selPos;

		if (nxt.letterNav && allLetterCount > 0) {
			int curIdx = 0;
			for (int i = 0; i < allLetterCount; i++) {
				if (allLetters[i] == curLetter) { curIdx = i; break; }
			}
			int win = allLetterCount < 9 ? allLetterCount : 9;
			int start = curIdx - win / 2;
			if (start < 0) start = 0;
			if (start + win > allLetterCount) start = allLetterCount - win;
			nxt.azCount = win;
			nxt.azActive = curIdx - start;
			for (int i = 0; i < win; i++) nxt.azChars[i] = allLetters[start + i];
		}

		uint32_t maxBody = nxt.letterNav ? kMaxBodyAzH : kMaxBodyH;
		auto itemH = [](int idx) -> uint32_t {
			return Menu::GetItem(idx).isSection ? kSecH : kRowH;
		};

		// Place kContentPadY inside scrollable space so first & last rows keep clean rest breathing room
		uint32_t totalContentH = kContentPadY;
		uint32_t selTopPx = kContentPadY, selBotPx = kContentPadY, selHdrTopPx = kContentPadY;
		for (int i = 0; i < total; i++) {
			uint32_t h = itemH(i);
			if (i == nxt.selected) {
				selTopPx = totalContentH;
				selBotPx = totalContentH + h;
				selHdrTopPx = (i > 0 && Menu::GetItem(i - 1).isSection)
					? (totalContentH - itemH(i - 1)) : totalContentH;
			}
			totalContentH += h;
		}
		totalContentH += kContentPadY;

		bool pageScrolls = (totalContentH > maxBody);
		uint32_t maxScroll = pageScrolls ? (totalContentH - maxBody) : 0u;
		int targetScroll = pageScrolls ? Menu::ScrollFirst() : 0;
		if (targetScroll < 0) targetScroll = 0;
		if ((uint32_t)targetScroll > maxScroll) targetScroll = (int)maxScroll;

		if (pageScrolls) {
			if (selHdrTopPx <= kContentPadY) {
				targetScroll = 0;
			} else if (selBotPx + kContentPadY >= totalContentH) {
				targetScroll = (int)maxScroll;
			} else {
				const int kSafeMargin = (int)kScrollFadeH;
				int wantTop = (int)selHdrTopPx - kSafeMargin;
				if (wantTop < 0) wantTop = 0;
				int wantBot = (int)selBotPx + kSafeMargin;
				if ((uint32_t)wantBot > totalContentH) wantBot = (int)totalContentH;
				if (wantTop < targetScroll) targetScroll = wantTop;
				if (wantBot > targetScroll + (int)maxBody) targetScroll = wantBot - (int)maxBody;
				if (targetScroll < 0) targetScroll = 0;
				if ((uint32_t)targetScroll > maxScroll) targetScroll = (int)maxScroll;
			}
		}
		Menu::SetScrollFirst(targetScroll);

		// Weighted scroll & focus glide (snaps on page change, glides cleanly on same page)
		if (pageChanged) {
			s_animScroll256 = targetScroll << 8;
			int initBarY = (int)nxt.bodyTop + (int)selTopPx - targetScroll;
			s_animBarY256 = initBarY << 8;
			if (!s_animValid) {
				s_animTabX0_256 = tgtTabX0 << 8;
				s_animTabX1_256 = tgtTabX1 << 8;
			} else {
				s_animTabX0_256 = EaseFixed256(s_animTabX0_256, tgtTabX0, dtMs, 26u);
				s_animTabX1_256 = EaseFixed256(s_animTabX1_256, tgtTabX1, dtMs, 26u);
			}
		} else {
			int curScrollPx = (s_animScroll256 + 128) >> 8;
			int scrollDelta = targetScroll - curScrollPx;
			if (scrollDelta > 450 || scrollDelta < -450) {
				// Large wrap/A-Z jump: pre-approach smoothly instead of flying across 200 items
				int pre = targetScroll - ((scrollDelta > 0) ? 200 : -200);
				if (pre < 0) pre = 0;
				if ((uint32_t)pre > maxScroll) pre = (int)maxScroll;
				s_animScroll256 = pre << 8;
			}
			s_animScroll256 = EaseFixed256(s_animScroll256, targetScroll, dtMs, 26u);
			int visScrollNow = (s_animScroll256 + 128) >> 8;
			int targetBarY = (int)nxt.bodyTop + (int)selTopPx - visScrollNow;
			int curBarY = (s_animBarY256 + 128) >> 8;
			if (targetBarY - curBarY > 340 || curBarY - targetBarY > 340) {
				s_animBarY256 = (targetBarY - ((targetBarY > curBarY) ? 140 : -140)) << 8;
			}
			s_animBarY256 = EaseFixed256(s_animBarY256, targetBarY, dtMs, 20u);
			s_animTabX0_256 = EaseFixed256(s_animTabX0_256, tgtTabX0, dtMs, 26u);
			s_animTabX1_256 = EaseFixed256(s_animTabX1_256, tgtTabX1, dtMs, 26u);
		}

		int visScroll = (s_animScroll256 + 128) >> 8;
		if (visScroll < 0) visScroll = 0;
		if ((uint32_t)visScroll > maxScroll) visScroll = (int)maxScroll;

		int visCount = 0, firstVis = -1;
		uint32_t viewH = pageScrolls ? maxBody : totalContentH;
		uint32_t viewEnd = (uint32_t)visScroll + viewH;
		uint32_t accY = kContentPadY;
		for (int i = 0; i < total; i++) {
			uint32_t h = itemH(i);
			uint32_t y0 = accY;
			uint32_t y1 = accY + h;
			accY = y1;
			if (y1 <= (uint32_t)visScroll || y0 >= viewEnd) continue;
			if (visCount >= kMaxVis) break;
			if (firstVis < 0) firstVis = i;
			const Menu::Item& it = Menu::GetItem(i);
			nxt.items[visCount] = it;
			nxt.rowY[visCount] = (int16_t)((int)nxt.bodyTop + (int)y0 - visScroll);
			nxt.rowH[visCount] = (uint16_t)h;
			nxt.valueW[visCount] = MeasureText(FONT_SMALL, it.value);
			if (!it.isSection) nxt.visSel++;
			visCount++;
		}
		nxt.first = (firstVis >= 0) ? firstVis : 0;
		nxt.count = visCount;
		nxt.scrollPx = (uint32_t)visScroll;
		nxt.maxScroll = maxScroll;
		nxt.contentH = totalContentH;
		nxt.viewH = viewH;

		// Progressive smoothstep fade strength near both ends of scroll range
		if (pageScrolls && visScroll > 0) {
			uint32_t topS = ((uint32_t)visScroll >= kScrollFadeH) ? 255u : (((uint32_t)visScroll * 255u) / kScrollFadeH);
			nxt.fadeTopStrength = (uint8_t)topS;
		}
		if (pageScrolls && (uint32_t)visScroll < maxScroll) {
			uint32_t rem = maxScroll - (uint32_t)visScroll;
			uint32_t botS = (rem >= kScrollFadeH) ? 255u : ((rem * 255u) / kScrollFadeH);
			nxt.fadeBotStrength = (uint8_t)botS;
		}

		nxt.selBarY = (int16_t)((s_animBarY256 + 128) >> 8);
		nxt.tabBarX0 = (int16_t)((s_animTabX0_256 + 128) >> 8);
		nxt.tabBarX1 = (int16_t)((s_animTabX1_256 + 128) >> 8);
		nxt.selShakeX = Menu::DeniedShakeOffset();
		nxt.bodyBot = nxt.bodyTop + viewH;

		if (selTotal > 0) {
			snprintf(nxt.counter, sizeof(nxt.counter), "%d / %d", selPos, selTotal);
			nxt.counterW = MeasureText(FONT_SMALL, nxt.counter);
		}
	} else {
		nxt.tabBarX0 = (int16_t)tgtTabX0;
		nxt.tabBarX1 = (int16_t)tgtTabX1;
		nxt.bodyBot = nxt.bodyTop + kRowH + kContentPadY * 2u;
	}

	s_animValid = true;
	s_animLastTab = activeTabIdx;
	s_animLastDepth = nxt.depth;
	s_animLastLetterNav = nxt.letterNav;
	snprintf(s_animLastTitle, sizeof(s_animLastTitle), "%s", nxt.title);

	uint32_t rawCardH = nxt.bodyBot + (nxt.desc[0] ? kDescH : 16u);
	rawCardH = (rawCardH + 7u) & ~7u;
	if (rawCardH > kMaxCardH) rawCardH = kMaxCardH;
	// Keep bodyBot flush with descTop even after 8px tile alignment rounding
	uint32_t flushBot = nxt.desc[0] ? (rawCardH - kDescH) : (rawCardH - 16u);
	if (flushBot > nxt.bodyTop) nxt.bodyBot = flushBot;
	nxt.cardH = rawCardH;
	nxt.activeH = rawCardH + kPromptZoneH;

	if (SnapshotMatches(s, nxt)) return;
	nxt.rev = ++s_revSeq;
	s = nxt;
}

} // namespace Overlay
