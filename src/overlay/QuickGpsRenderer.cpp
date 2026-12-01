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

	const uint8_t kGroupIcons[Engine::NAV_GRP_COUNT] = {
		Menu::ICON_COMPASS,  // ALL
		Menu::ICON_STAR,     // STORY
		Menu::ICON_WRENCH,   // SERVICES
		Menu::ICON_BAG,      // SHOPS
		Menu::ICON_BOOKMARK, // SAVED
	};

	uint32_t s_renderRev = 0;
	uint32_t s_cacheRev = 0;
	uint32_t s_cacheCardH = 0;
	uint32_t s_cachePromptKey = 0;
	bool     s_cacheHasBlur = false;
	bool     s_cacheHdr = false;
	bool     s_cacheBuilt = false;
	uint32_t s_cacheSentinel = 0;
	uint32_t s_fadeSentinel = 0;
	uint32_t s_lastCardH[kMaxDispBufs] = {};
	uint32_t s_lastPromptKey[kMaxDispBufs] = {};

	uint32_t s_promptActiveBlocks[kQgpsCols * (kQgpsPromptH / 8u)];
	uint32_t s_promptActiveCount = 0;
	alignas(16) uint32_t s_fadeChunk[64][32];

	// Weighted UI motion state (matches PanelRenderer.cpp glide feel)
	bool     s_animValid = false;
	uint64_t s_animLastMs = 0;
	int      s_animBarY256 = 0;
	int      s_animTabX0_256 = 0;
	int      s_animTabX1_256 = 0;
	uint8_t  s_animLastGroup = 0xFF;
	int      s_animSelBarY = 0;
	int      s_animTabX0 = 0;
	int      s_animTabX1 = 0;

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
	inline void PackFgBlock(uint32_t* dst32, uint32_t gx)
	{
		for (uint32_t j = 0; j < 8u; j++) {
			uint32_t row = j * kQgpsW + gx;
			for (uint32_t dx = 0; dx < 4u; dx++) {
				dst32[j * 4u + dx] = (s_band[row + dx] & 0x00FFFFFFu) | ((uint32_t)s_wBand[row + dx] << 24);
			}
		}
	}

	uint32_t ComputeQgpsCardH(const QuickGps::View& v)
	{
		int vis = (v.rowCount <= 0) ? 1 : ((v.rowCount > QuickGps::kMaxVis) ? QuickGps::kMaxVis : v.rowCount);
		uint32_t h = kQgpsHeaderH + kQgpsTabBarH + kQgpsPadY + (uint32_t)vis * kQgpsRowH + kQgpsPadY + kQgpsDescH;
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

	void ComputeTabTargetBounds(uint8_t activeGroup, int* outX0, int* outX1)
	{
		const int capW = 64;
		int areaX0 = kPadL + capW + 20;
		int areaW = (int)kQgpsW - areaX0 * 2;
		int slotW = areaW / Engine::NAV_GRP_COUNT;
		int idx = (activeGroup < Engine::NAV_GRP_COUNT) ? (int)activeGroup : 0;
		int sx0 = areaX0 + idx * slotW;
		*outX0 = sx0 + 20;
		*outX1 = sx0 + slotW - 20;
	}

	bool ViewMatches(const QuickGps::View& a, const QuickGps::View& b)
	{
		if (a.open != b.open || a.nativeWaypointActive != b.nativeWaypointActive ||
			a.opacity != b.opacity || a.activeGroup != b.activeGroup ||
			a.rowCount != b.rowCount || a.selRow != b.selRow || a.scroll != b.scroll) return false;
		if (strcmp(a.subTitle, b.subTitle) != 0 || strcmp(a.desc, b.desc) != 0) return false;
		for (int i = 0; i < a.rowCount; i++) {
			const QuickGps::RowView& x = a.rows[i];
			const QuickGps::RowView& y = b.rows[i];
			if (x.present != y.present || x.selected != y.selected || x.cat != y.cat ||
				x.icon != y.icon || x.spotIdx != y.spotIdx || x.spotCount != y.spotCount) return false;
			if (strcmp(x.title, y.title) != 0 || strcmp(x.subtitle, y.subtitle) != 0) return false;
		}
		return true;
	}

	void RenderQgpsBand(uint32_t gy, uint32_t cardH)
	{
		const QuickGps::View& v = g_qgps;
		const Palette& pal = kPalette;

		// 0. Floating PlayStation prompt strip below card (identical to PanelRenderer.cpp)
		if (gy >= cardH) {
			memset(s_band, 0, sizeof(s_band));
			memset(s_wBand, 255, sizeof(s_wBand));

			int pyText = (int)cardH + 26;
			int pyBtn  = (int)cardH + 23;
			int rx = (int)kQgpsW - 6;

			auto drawPromptCircle = [&](const char* lbl, int btnIdx) {
				int btnX = rx - (int)UiAssets::kBtnSize;
				int tw = (int)MeasureUpperText(FONT_COND, lbl);
				int txtX = btnX - 16 - tw;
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
				DrawTextBand(FONT_COND, lbl, txtX, pyText, gy, (int)kQgpsW, 244, 244, 246, 255, true);
				rx = txtX - 36;
			};

			auto drawPromptDpad = [&](const char* lbl) {
				int btnX = rx - (int)UiAssets::kDpadW;
				int tw = (int)MeasureUpperText(FONT_COND, lbl);
				int txtX = btnX - 16 - tw;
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
				rx = txtX - 36;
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

		// 1. Matte frosted plum-slate card background (identical to PanelRenderer.cpp)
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
				BlendBandPx(bandRow + 0u, 255, 255, 255, 20);
				BlendBandPx(bandRow + (kQgpsW - 1u), 255, 255, 255, 20);
			}
			if (y == 0u) {
				for (uint32_t x = kCornerR; x + kCornerR < kQgpsW; x++)
					BlendBandPx(bandRow + x, 255, 255, 255, 30);
			} else if (y == cardH - 1u) {
				for (uint32_t x = kCornerR; x + kCornerR < kQgpsW; x++)
					BlendBandPx(bandRow + x, 255, 255, 255, 20);
			}
		}

		// 2. Symmetric VI Logo Header (identical to PanelRenderer.cpp lines 195-230)
		if (gy < kQgpsHeaderH) {
			BlitMask4(UiAssets::kLogoVIData, UiAssets::kLogoVIW, UiAssets::kLogoVIH,
				kPadL, 52, gy, (int)kQgpsW - kPadR, pal.accent[0], pal.accent[1], pal.accent[2]);

			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				if (y >= 54 && y < 118) {
					BlendBandPx(dy * kQgpsW + 180u, 255, 255, 255, 34);
					BlendBandPx(dy * kQgpsW + 181u, 255, 255, 255, 20);
				}
			}

			int rightEdge = (int)kQgpsW - kPadR;
			int titleMaxX = rightEdge;
			if (v.rowCount > 0) {
				char cntStr[20];
				snprintf(cntStr, sizeof(cntStr), "%d / %d", v.selRow + 1, v.rowCount);
				int cw = (int)MeasureText(FONT_SMALL, cntStr);
				int cx = rightEdge - cw;
				DrawTextBand(FONT_SMALL, cntStr, cx, 50, gy, rightEdge,
					pal.textDim[0], pal.textDim[1], pal.textDim[2], 205);
				titleMaxX = cx - 24;
			}

			DrawTextBand(FONT_TITLE, "Quick GPS", 212, 44, gy, titleMaxX, 248, 247, 252);
			if (v.subTitle[0]) {
				DrawTextBand(FONT_SMALL, v.subTitle, 212, 95, gy, titleMaxX,
					pal.textDim[0], pal.textDim[1], pal.textDim[2], 215);
			}
		}

		// 3. Recessed Horizontal L1 / R1 Monochrome Icon Tab Bar (identical to PanelRenderer.cpp lines 233-294)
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

			const int capW = 64;
			const int capY0 = (int)tabTop + 31;
			const int capY1 = (int)tabTop + 73;
			DrawRoundedRect(kPadL, capY0, kPadL + capW, capY1, 10, gy, 255, 255, 255, 28);
			int l1w = (int)MeasureText(FONT_COND, "L1");
			DrawTextBand(FONT_COND, "L1", kPadL + (capW - l1w) / 2, capY0, gy, kPadL + capW, 244, 243, 249, 215);

			int r1x0 = (int)kQgpsW - kPadR - capW;
			DrawRoundedRect(r1x0, capY0, (int)kQgpsW - kPadR, capY1, 10, gy, 255, 255, 255, 28);
			int r1w = (int)MeasureText(FONT_COND, "R1");
			DrawTextBand(FONT_COND, "R1", r1x0 + (capW - r1w) / 2, capY0, gy, (int)kQgpsW - kPadR, 244, 243, 249, 215);

			int areaX0 = kPadL + capW + 20;
			int areaW = (int)kQgpsW - areaX0 * 2;
			int slotW = areaW / Engine::NAV_GRP_COUNT;
			for (int i = 0; i < Engine::NAV_GRP_COUNT; i++) {
				int sx0 = areaX0 + i * slotW;
				int sx1 = sx0 + slotW;
				int scx = (sx0 + sx1) / 2;
				bool active = ((uint8_t)i == v.activeGroup);

				if (active) {
					DrawRoundedRect(sx0 + 8, (int)tabTop + 16, sx1 - 8, (int)tabTop + 84, 14, gy, 255, 255, 255, 22);
				}

				uint8_t icon = kGroupIcons[i];
				if (icon > 0 && icon < UiAssets::kIconCount) {
					uint32_t iconIdx = (uint32_t)icon * 2u + (active ? 1u : 0u);
					const uint8_t* mask = UiAssets::kIconData + iconIdx * UiAssets::kIconStrideBytes;
					int ix = scx - (int)UiAssets::kIconSize / 2;
					int iy = (int)tabTop + 31;
					if (active)
						BlitMask4(mask, UiAssets::kIconSize, UiAssets::kIconSize, ix, iy, gy, sx1, 250, 249, 254, 255);
					else
						BlitMask4(mask, UiAssets::kIconSize, UiAssets::kIconSize, ix, iy, gy, sx1, 236, 235, 242, 114);
				}
			}
			if (s_animTabX1 > s_animTabX0) {
				DrawRoundedRect(s_animTabX0, (int)tabBot - 5, s_animTabX1, (int)tabBot, 2, gy,
					pal.accent[0], pal.accent[1], pal.accent[2], 255);
			}
		}

		// 4. Monochrome Destination Rows + Gliding Light-Frost Selection Bar (matches PanelRenderer.cpp lines 331-613)
		const uint32_t bodyTop = tabBot;
		const uint32_t descTop = cardH - kQgpsDescH;
		const uint32_t listTop = bodyTop + kQgpsPadY;
		if (gy + 8 > bodyTop && gy < descTop) {
			const int barX0 = 24;
			const int barX1 = (int)kQgpsW - 44;
			const int barW  = barX1 - barX0;

			if (v.rowCount <= 0) {
				const char* msg = (v.activeGroup == Engine::NAV_GRP_SAVED)
					? "No saved locations yet" : "Scanning Leonida...";
				int mw = (int)MeasureText(FONT_MAIN, msg);
				DrawTextBand(FONT_MAIN, msg, ((int)kQgpsW - mw) / 2,
					(int)listTop + ((int)kQgpsRowH - (int)UiAssets::kFontMainHeight) / 2,
					gy, (int)kQgpsW - kPadR, pal.textDim[0], pal.textDim[1], pal.textDim[2], 210);
			} else {
				// Gliding light-frost focus pill behind rows (exact PanelRenderer.cpp gradient & radius)
				int fBarY0 = s_animSelBarY;
				int fBarY1 = fBarY0 + (int)kQgpsRowH;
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
						uint32_t bandRow = dy * kQgpsW;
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

				int vis = (v.rowCount > QuickGps::kMaxVis) ? QuickGps::kMaxVis : v.rowCount;
				for (int i = 0; i < vis; i++) {
					int rIdx = v.scroll + i;
					if (rIdx < 0 || rIdx >= v.rowCount) continue;
					const QuickGps::RowView& r = v.rows[rIdx];
					int ry0 = (int)listTop + i * (int)kQgpsRowH;
					int ry1 = ry0 + (int)kQgpsRowH;
					if (ry1 <= (int)gy || ry0 >= (int)(gy + 8)) continue;

					// Overlap-safe foreground polarity so text never turns illegible mid-glide
					int ovT = ry0 > fBarY0 ? ry0 : fBarY0;
					int ovB = ry1 < fBarY1 ? ry1 : fBarY1;
					bool dark = (ovB - ovT) > ((int)kQgpsRowH / 2);

					const uint8_t* fg = dark ? pal.textDark : pal.textLight;

					// Crisp monochrome 40x40 icon at kPadL (exact Main Menu alignment, zero colored squares)
					if (r.icon > 0 && r.icon < UiAssets::kIconCount) {
						uint32_t iconIdx = (uint32_t)r.icon * 2u + (dark ? 1u : 0u);
						const uint8_t* iconMask = UiAssets::kIconData + iconIdx * UiAssets::kIconStrideBytes;
						int iy = ry0 + ((int)kQgpsRowH - (int)UiAssets::kIconSize) / 2;
						BlitMask4(iconMask, UiAssets::kIconSize, UiAssets::kIconSize,
							kPadL, iy, gy, kPadL + (int)UiAssets::kIconSize + 4,
							fg[0], fg[1], fg[2], dark ? 255 : 210);
					}

					const int textX = kPadL + 68; // 120 (exact Main Menu textX)
					const int rightCursor = barX1 - 28;
					const int midY = ry0 + (int)kQgpsRowH / 2;

					// Right column (1:1 Main Menu style): vertically centered < 1 / N > selector, "N spots", or chevron
					int textLimit = rightCursor;
					if (r.spotCount > 1) {
						if (dark) {
							char spStr[16];
							snprintf(spStr, sizeof(spStr), "%d / %d", r.spotIdx + 1, r.spotCount);
							int spW = (int)MeasureText(FONT_SMALL, spStr);
							int arrY = midY - (int)UiAssets::kChevH / 2;
							int arrRX = rightCursor - (int)UiAssets::kChevW;
							int spX = arrRX - 12 - spW;
							int spY = midY - (int)UiAssets::kFontSmallHeight / 2;
							int arrLX = spX - 12 - (int)UiAssets::kChevW;
							BlitMask4(UiAssets::kChevLeftData, UiAssets::kChevW, UiAssets::kChevH,
								arrLX, arrY, gy, rightCursor + 2, pal.textDark[0], pal.textDark[1], pal.textDark[2], 140);
							DrawTextBand(FONT_SMALL, spStr, spX, spY, gy, rightCursor + 2,
								pal.textDark[0], pal.textDark[1], pal.textDark[2], 220);
							BlitMask4(UiAssets::kChevRightData, UiAssets::kChevW, UiAssets::kChevH,
								arrRX, arrY, gy, rightCursor + 2, pal.textDark[0], pal.textDark[1], pal.textDark[2], 140);
							textLimit = arrLX - 22;
						} else {
							char spStr[16];
							snprintf(spStr, sizeof(spStr), "%d spots", r.spotCount);
							int spW = (int)MeasureText(FONT_SMALL, spStr);
							int spX = rightCursor - spW;
							int spY = midY - (int)UiAssets::kFontSmallHeight / 2;
							DrawTextBand(FONT_SMALL, spStr, spX, spY, gy, rightCursor + 2,
								pal.textDim[0], pal.textDim[1], pal.textDim[2], 180);
							textLimit = spX - 22;
						}
					} else {
						int chevX = rightCursor - (int)UiAssets::kChevW;
						BlitMask4(UiAssets::kChevRightData, UiAssets::kChevW, UiAssets::kChevH,
							chevX, midY - (int)UiAssets::kChevH / 2, gy, rightCursor + 2,
							fg[0], fg[1], fg[2], dark ? 175 : 88);
						textLimit = chevX - 20;
					}

					// Left column: Primary 44px Category + Secondary 36px Real Mission / Place Name (full room!)
					DrawTextBand(FONT_MAIN, r.title, textX, ry0 + 13, gy, textLimit, fg[0], fg[1], fg[2], 255);
					const uint8_t* subCol = dark ? pal.textDark : pal.textDim;
					DrawTextBand(FONT_SMALL, r.subtitle, textX, ry0 + 57, gy, textLimit,
						subCol[0], subCol[1], subCol[2], dark ? 175 : 210);
				}

				// Right-edge scrollbar (identical to PanelRenderer.cpp lines 602-612)
				if (v.rowCount > QuickGps::kMaxVis) {
					int trX0 = (int)kQgpsW - 22, trX1 = (int)kQgpsW - 16;
					int trY0 = (int)bodyTop + 20, trY1 = (int)descTop - 20;
					int trH = trY1 - trY0;
					DrawRoundedRect(trX0, trY0, trX1, trY1, 3, gy, 255, 255, 255, 24);
					int thumbH = (trH * QuickGps::kMaxVis) / v.rowCount;
					if (thumbH < 64) thumbH = 64;
					if (thumbH > trH) thumbH = trH;
					int maxScroll = v.rowCount - QuickGps::kMaxVis;
					int thumbY0 = trY0 + ((trH - thumbH) * v.scroll) / (maxScroll > 0 ? maxScroll : 1);
					DrawRoundedRect(trX0, thumbY0, trX1, thumbY0 + thumbH, 3, gy, 242, 241, 246, 175);
				}
			}
		}

		// 5. Recessed Bottom Interior Helper Footer (identical to PanelRenderer.cpp lines 616-630)
		if (gy + 8 > descTop && gy < cardH) {
			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				if (y < descTop || y + 1u >= cardH) continue;
				uint32_t bandRow = dy * kQgpsW;
				for (uint32_t x = 1; x + 1 < kQgpsW; x++) BlendBandPx(bandRow + x, 14, 13, 22, 56);
				if (y == descTop) {
					for (uint32_t x = 1; x + 1 < kQgpsW; x++) BlendBandPx(bandRow + x, 255, 255, 255, 20);
				}
			}
			if (v.desc[0]) {
				DrawTextBand(FONT_SMALL, v.desc, kPadL, (int)descTop + 34, gy, (int)kQgpsW - kPadR, 236, 235, 242, 168);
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

		s_cacheSentinel = MakeSentinelFb(s_renderRev % 63u);
		s_fadeSentinel = MakeSentinelFb(63u);
		s_promptActiveCount = 0;

		uint32_t tmpFg[32];
		for (uint32_t by = 0; by < totalRows; by++) {
			RenderQgpsBand(by * 8u, cardH);
			if (by < cardRows) {
				for (uint32_t bx = 0; bx < kQgpsCols; bx++) {
					uint32_t blkIdx = by * kQgpsCols + bx;
					PackFgBlock(tmpFg, bx * 4u);
					CompositeBlockGrid(&g_fgCache[blkIdx * 32u], tmpFg, bx, by, g_panelBlur.out, kQgpsBlurW, useBlur);
				}
			} else {
				for (uint32_t bx = 0; bx < kQgpsCols; bx++) {
					uint32_t blkIdx = by * kQgpsCols + bx;
					uint32_t* blk = &g_fgCache[blkIdx * 32u];
					PackFgBlock(blk, bx * 4u);
					bool any = false;
					for (uint32_t p = 0; p < 32u; p++) {
						if ((blk[p] >> 24) < 255u) { any = true; break; }
					}
					if (any && s_promptActiveCount < (sizeof(s_promptActiveBlocks) / sizeof(s_promptActiveBlocks[0]))) {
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
	s_cacheCardH = 0;
	s_lastCardH[0] = s_lastCardH[1] = 0;
	s_lastPromptKey[0] = s_lastPromptKey[1] = 0;
}

uint32_t QuickGpsPendingRev() { return s_renderRev; }
uint32_t QuickGpsCacheRev()   { return s_cacheBuilt ? s_cacheRev : 0u; }
uint32_t QuickGpsCacheCardH() { return s_cacheBuilt ? s_cacheCardH : 0u; }

void PrepareQuickGpsCache()
{
	if (!g_qgps.open && !g_qgpsClosing) {
		s_cacheBuilt = false;
		return;
	}
	if (!g_fgCache) return;
	uint32_t wantCardH = ComputeQgpsCardH(g_qgps);
	bool wantBlur = g_panelBlur.captured && (g_qgps.opacity < 100);
	if (!g_qgpsCacheValid || !s_cacheBuilt || s_cacheRev != s_renderRev ||
		s_cacheCardH != wantCardH || s_cacheHasBlur != wantBlur || s_cacheHdr != g_hdrMode) {
		RebuildQuickGpsCache();
	}
}

bool DrawQuickGps(uint64_t buffer, int bufIdx, bool allowBlur, uint64_t nowMs, uint64_t fseq, bool isFrontBuf)
{
	if (!g_qgps.open && !g_qgpsClosing) return false;
	if (!g_fgCache) return false;

	// Identical quadratic ease-in / ease-out fade to PanelRenderer.cpp
	uint32_t fade255 = 255u;
	if (g_qgpsClosing) {
		uint64_t el = (nowMs >= g_qgpsCloseStartMs) ? (nowMs - g_qgpsCloseStartMs) : 0u;
		if (el >= kPanelFadeOutMs) return false;
		uint32_t rem = (uint32_t)(((kPanelFadeOutMs - el) * 255u) / kPanelFadeOutMs);
		fade255 = (rem * rem) / 255u;
		if (fade255 == 0u) return false;
	} else if (g_qgpsOpenStartMs > 0 && nowMs >= g_qgpsOpenStartMs) {
		uint64_t el = nowMs - g_qgpsOpenStartMs;
		if (el < kPanelFadeInMs) {
			uint32_t inv = (uint32_t)(((kPanelFadeInMs - el) * 255u) / kPanelFadeInMs);
			fade255 = 255u - ((inv * inv) / 255u);
			if (fade255 < 24u) fade255 = 24u;
		}
	}

	bool canRead = (bufIdx >= 0 && bufIdx < kMaxDispBufs && g_readable[bufIdx]);
	int matches = (canRead && g_qgpsSentPx[bufIdx] != 0u)
		? CountQuickGpsSentinels(buffer, g_qgpsSentPx[bufIdx], g_qgpsSentBotY[bufIdx]) : 0;
	if (!isFrontBuf && matches >= 2 && matches < 6) return false;
	bool allIntact = (matches == 6);
	bool hasAny = (matches >= 4);

	if (fade255 < 255u) {
		if (hasAny) return false;
		if (fseq != 0 && bufIdx >= 0 && bufIdx < kMaxDispBufs && fseq == g_qgpsFadeSeq[bufIdx]) return false;
	} else if (s_cacheBuilt && s_cacheHdr == g_hdrMode && allIntact && g_qgpsSentPx[bufIdx] == s_cacheSentinel) {
		return false;
	}

	bool capturedNow = false;
	bool hadBlurBefore = g_panelBlur.captured;
	if (allowBlur && canRead && g_qgps.opacity < 100 && !hasAny && !g_qgpsClosing) {
		capturedNow = CaptureQuickGpsBg(buffer, nowMs);
		if (capturedNow) g_qgpsCacheValid = false;
	}

	// Golden rule (exact match to PanelRenderer.cpp): NEVER rebuild g_fgCache during a VBlank blit once built!
	// Steady-state blur updates, scrolls, and tab switches rebuild in Phase 3 right AFTER blitting!
	bool mustBuildNow = (!s_cacheBuilt) || (s_cacheHdr != g_hdrMode) || (s_cacheCardH == 0u) ||
		(!hadBlurBefore && g_panelBlur.captured && g_qgps.opacity < 100);
	if (mustBuildNow) {
		RebuildQuickGpsCache();
	}
	if (!g_fgCache || s_cacheCardH == 0u) return capturedNow;

	// Always blit the exact metadata currently baked into g_fgCache
	const uint32_t cardH = s_cacheCardH;
	const uint32_t cardRows = cardH / 8u;
	const uint32_t kCornerCols = (kCornerR + 3u) / 4u;
	const uint32_t kCornerRows = (kCornerR + 7u) / 8u;
	const uint32_t promptKey = s_cachePromptKey;
	const bool prevWasFull = allIntact && bufIdx >= 0 && bufIdx < kMaxDispBufs &&
		g_qgpsSentPx[bufIdx] != s_fadeSentinel;
	const bool sameLayoutOnDirty = prevWasFull && s_lastCardH[bufIdx] == cardH;
	const bool skipDirtyCorners = sameLayoutOnDirty && fade255 == 255u;
	const bool skipDirtyPrompts = sameLayoutOnDirty && fade255 == 255u &&
		s_lastPromptKey[bufIdx] == promptKey;
	const uint32_t stampSent = (fade255 == 255u) ? s_cacheSentinel : s_fadeSentinel;

	uint8_t* dst = (uint8_t*)buffer;

	// 1. Card interior: pure sequential streaming stores from pre-packed g_fgCache
	if (fade255 == 255u) {
		for (uint32_t by = 0; by < cardRows; by++) {
			bool yCorner = (by < kCornerRows) || (by + kCornerRows >= cardRows);
			uint32_t bxStart = yCorner ? kCornerCols : 0u;
			uint32_t bxEnd   = yCorner ? (kQgpsCols - kCornerCols) : kQgpsCols;
			uint32_t rowBase = by * kQgpsCols;
			for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
				uint32_t blkIdx = rowBase + bx;
				__m128i* d = (__m128i*)(dst + g_qgpsTileOffs[blkIdx]);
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
			bool yCorner = (by < kCornerRows) || (by + kCornerRows >= cardRows);
			uint32_t bxStart = yCorner ? kCornerCols : 0u;
			uint32_t bxEnd   = yCorner ? (kQgpsCols - kCornerCols) : kQgpsCols;
			uint32_t rowBase = by * kQgpsCols;
			if (canRead) {
				for (uint32_t bxBase = bxStart; bxBase < bxEnd; bxBase += 64u) {
					uint32_t cnt = bxEnd - bxBase;
					if (cnt > 64u) cnt = 64u;
					for (uint32_t i = 0; i < cnt; i++) {
						const __m128i* cs = (const __m128i*)(dst + g_qgpsTileOffs[rowBase + bxBase + i]);
						__m128i* cd = (__m128i*)s_fadeChunk[i];
						for (int k = 0; k < 8; k++) cd[k] = _mm_stream_load_si128((__m128i*)(cs + k));
					}
					for (uint32_t i = 0; i < cnt; i++) {
						const uint32_t* fb = &g_fgCache[(rowBase + bxBase + i) * 32u];
						uint32_t* cur = s_fadeChunk[i];
						for (uint32_t p = 0; p < 32u; p++) {
							cur[p] = BlendFbPx(cur[p], fb[p], (uint8_t)fade255);
						}
					}
					for (uint32_t i = 0; i < cnt; i++) {
						__m128i* d = (__m128i*)(dst + g_qgpsTileOffs[rowBase + bxBase + i]);
						const __m128i* s = (const __m128i*)s_fadeChunk[i];
						for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_load_si128(s + k));
					}
				}
			} else {
				for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
					uint32_t blkIdx = rowBase + bx;
					__m128i* d = (__m128i*)(dst + g_qgpsTileOffs[blkIdx]);
					const __m128i* s = (const __m128i*)&g_fgCache[blkIdx * 32u];
					for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_load_si128(s + k));
				}
			}
		}
	}

	// 2. Rounded corners
	if (!skipDirtyCorners) {
		DrawBatchedCorners(buffer, g_fgCache, g_qgpsTileOffs, kQgpsCols, cardRows,
			kQgpsW, cardH, canRead, fade255, !hasAny);
	}

	// 3. Stamp 6-point sentinels across top, middle & bottom gutters
	uint32_t botY = (cardH >= 16u) ? (cardH - 8u) : 8u;
	if (stampSent != 0u) {
		uint32_t sy[6] = { kQgpsSentTopY, kQgpsSentTopY, kQgpsSentMidY, kQgpsSentMidY, botY, botY };
		for (int si = 0; si < 6; si++) {
			*(volatile uint32_t*)(dst + TiledOffset(kQgpsX + kQgpsSentX[si], kQgpsY + sy[si])) = stampSent;
		}
	}

	// 4. Bottom control prompts
	if (!skipDirtyPrompts && s_promptActiveCount > 0u) {
		DrawBatchedPrompts(buffer, g_fgCache, g_qgpsTileOffs,
			s_promptActiveBlocks, s_promptActiveCount, canRead, fade255);
	}

	// 5. Outer drop shadow LAST
	if (canRead && !hasAny) {
		DrawOuterDropShadow(buffer, kQgpsX, kQgpsY, kQgpsW, cardH, fade255);
	}

	if (bufIdx >= 0 && bufIdx < kMaxDispBufs) {
		g_qgpsSentPx[bufIdx] = stampSent;
		g_qgpsSentBotY[bufIdx] = botY;
		g_qgpsFadeSeq[bufIdx] = fseq;
		s_lastCardH[bufIdx] = cardH;
		s_lastPromptKey[bufIdx] = promptKey;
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
			g_qgpsClosing = true;
			g_qgpsCloseStartMs = now;
			memset(g_qgpsFadeSeq, 0, sizeof(g_qgpsFadeSeq));
		}
		s_animValid = false;
		return;
	}
	if (!wasOpen) {
		g_qgpsClosing = false;
		g_qgpsOpenStartMs = now;
		memset(g_qgpsFadeSeq, 0, sizeof(g_qgpsFadeSeq));
		s_animValid = false;
	}

	uint64_t dtMs = (s_animLastMs > 0 && now > s_animLastMs) ? (now - s_animLastMs) : 16u;
	if (dtMs < 4u) dtMs = 4u;
	if (dtMs > 50u) dtMs = 50u;
	s_animLastMs = now;

	int tgtTabX0 = 0, tgtTabX1 = 0;
	ComputeTabTargetBounds(view.activeGroup, &tgtTabX0, &tgtTabX1);

	const int listTop = (int)(kQgpsHeaderH + kQgpsTabBarH + kQgpsPadY);
	int visIdx = (view.rowCount > 0) ? (view.selRow - view.scroll) : 0;
	if (visIdx < 0) visIdx = 0;
	if (visIdx >= QuickGps::kMaxVis) visIdx = QuickGps::kMaxVis - 1;
	int tgtBarY = listTop + visIdx * (int)kQgpsRowH;

	bool tabChanged = (!s_animValid) || (view.activeGroup != s_animLastGroup);
	if (!s_animValid) {
		s_animBarY256 = tgtBarY << 8;
		s_animTabX0_256 = tgtTabX0 << 8;
		s_animTabX1_256 = tgtTabX1 << 8;
	} else if (tabChanged) {
		s_animBarY256 = tgtBarY << 8;
		s_animTabX0_256 = EaseFixed256(s_animTabX0_256, tgtTabX0, dtMs, 26u);
		s_animTabX1_256 = EaseFixed256(s_animTabX1_256, tgtTabX1, dtMs, 26u);
	} else {
		int curBarY = (s_animBarY256 + 128) >> 8;
		if (tgtBarY - curBarY > 340 || curBarY - tgtBarY > 340) {
			s_animBarY256 = (tgtBarY - ((tgtBarY > curBarY) ? 140 : -140)) << 8;
		}
		s_animBarY256 = EaseFixed256(s_animBarY256, tgtBarY, dtMs, 20u);
		s_animTabX0_256 = EaseFixed256(s_animTabX0_256, tgtTabX0, dtMs, 26u);
		s_animTabX1_256 = EaseFixed256(s_animTabX1_256, tgtTabX1, dtMs, 26u);
	}

	s_animValid = true;
	s_animLastGroup = view.activeGroup;

	int nextBarY = (s_animBarY256 + 128) >> 8;
	int nextTabX0 = (s_animTabX0_256 + 128) >> 8;
	int nextTabX1 = (s_animTabX1_256 + 128) >> 8;

	if (wasOpen && ViewMatches(g_qgps, view) &&
		nextBarY == s_animSelBarY && nextTabX0 == s_animTabX0 && nextTabX1 == s_animTabX1) {
		return;
	}

	s_animSelBarY = nextBarY;
	s_animTabX0 = nextTabX0;
	s_animTabX1 = nextTabX1;
	g_qgps = view;
	s_renderRev++;
}

} // namespace Overlay
