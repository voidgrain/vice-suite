#include "overlay/OverlayInternal.h"
#include "overlay/UiAssets.h"
#include <smmintrin.h>
#include <stdio.h>
#include <string.h>

namespace Overlay {

using namespace Detail;

namespace {
	uint32_t s_toastBand[kToastW * 8];
	uint8_t  s_toastWBand[kToastW * 8];
	uint32_t s_speedoBand[kSpeedoW * 8];
	uint8_t  s_speedoWBand[kSpeedoW * 8];
	alignas(16) uint32_t s_hudFadeChunkCur[64][32];

	int      s_toastCachedOpacity = -1;
	bool     s_toastCachedBlur = false;
	bool     s_toastCachedHdr = false;
	bool     s_toastBuilt = false;
	uint32_t s_toastSentinel = 0;
	uint32_t s_toastFadeSentinel = 0;
	uint32_t s_toastRevSeq = 0;

	int      s_speedoCachedBar = -1;
	int      s_speedoCachedMode = -1;
	int      s_speedoCachedOpacity = -1;
	bool     s_speedoCachedBlur = false;
	bool     s_speedoCachedHdr = false;
	bool     s_speedoBuilt = false;
	uint32_t s_speedoSentinel = 0;
	uint32_t s_speedoFadeSentinel = 0;

	void RebuildToastCache(int opacity)
	{
		if (!g_toastCache) return;
		const Palette& pal = kPalette;

		uint8_t tintA = OpacityToTintAlpha(opacity);
		uint8_t w0 = (uint8_t)(255u - tintA);

		s_toastSentinel = MakeSentinelFb(g_toast.rev % 63u);
		s_toastFadeSentinel = MakeSentinelFb(63u);

		const int padL = 44, padR = 44;
		const int icoX = (int)kToastW - padR - (int)UiAssets::kIconSize;
		const int icoY = ((int)kToastH - (int)UiAssets::kIconSize) / 2;
		const int textX = 196;
		const int textMaxX = icoX - 24;
		const bool hasSub = (g_toast.subtitle[0] != 0);
		const int titleY = hasSub ? 36 : (((int)kToastH - (int)UiAssets::kFontTitleHeight) / 2);
		const int subY = 86;

		uint8_t ico = (g_toast.icon > 0 && g_toast.icon < UiAssets::kIconCount)
			? g_toast.icon : (uint8_t)Menu::ICON_CHECK;
		const uint8_t* icoMask = UiAssets::kIconData + ((uint32_t)ico * 2u) * UiAssets::kIconStrideBytes;

		for (uint32_t by = 0; by < kToastRows; by++) {
			uint32_t gy = by * 8u;
			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				uint32_t t = (kToastH > 1) ? ((y * 255u) / (kToastH - 1u)) : 0u;
				uint32_t inv = 255u - t;
				uint8_t bgR = (uint8_t)((pal.bgTop[0] * inv + pal.bgBot[0] * t) / 255u);
				uint8_t bgG = (uint8_t)((pal.bgTop[1] * inv + pal.bgBot[1] * t) / 255u);
				uint8_t bgB = (uint8_t)((pal.bgTop[2] * inv + pal.bgBot[2] * t) / 255u);
				uint32_t initBg =
					((bgR * tintA + 127u) / 255u) |
					(((bgG * tintA + 127u) / 255u) << 8) |
					(((bgB * tintA + 127u) / 255u) << 16);
				uint32_t bandRow = dy * kToastW;
				for (uint32_t x = 0; x < kToastW; x++) {
					s_toastBand[bandRow + x] = initBg;
					s_toastWBand[bandRow + x] = w0;
				}
				if (y >= kToastR && y + kToastR < kToastH) {
					BlendBandPxBuf(s_toastBand, s_toastWBand, bandRow + 0u, 255, 255, 255, 18);
					BlendBandPxBuf(s_toastBand, s_toastWBand, bandRow + (kToastW - 1u), 255, 255, 255, 18);
				}
				if (y == 0u || y == kToastH - 1u) {
					for (uint32_t x = kToastR; x + kToastR < kToastW; x++)
						BlendBandPxBuf(s_toastBand, s_toastWBand, bandRow + x, 255, 255, 255, 18);
				}
			}

			BlitMask4Buf(s_toastBand, s_toastWBand, kToastW,
				UiAssets::kLogoVIData, UiAssets::kLogoVIW, UiAssets::kLogoVIH,
				padL, ((int)kToastH - (int)UiAssets::kLogoVIH) / 2, gy, textX - 28,
				pal.accent[0], pal.accent[1], pal.accent[2]);

			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				if (y >= 48 && y < 112) {
					BlendBandPxBuf(s_toastBand, s_toastWBand, dy * kToastW + 168u, 255, 255, 255, 34);
					BlendBandPxBuf(s_toastBand, s_toastWBand, dy * kToastW + 169u, 255, 255, 255, 22);
				}
			}

			if (g_toast.isWelcome) {
				int welMaxX = (int)kToastW - padR;
				DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_TITLE, g_toast.title,
					textX, 34, gy, welMaxX, 246, 245, 250);
				if (g_toast.credit[0]) {
					int tw = (int)MeasureText(FONT_TITLE, g_toast.title);
					DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_SMALL, g_toast.credit,
						textX + tw + 14, 43, gy, welMaxX,
						pal.accent[0], pal.accent[1], pal.accent[2], 235);
				}

				int px = textX;
				DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_SMALL, "Press",
					px, 90, gy, welMaxX, 236, 235, 241, 185);
				px += (int)MeasureText(FONT_SMALL, "Press") + 10;

				const uint8_t* r3Mask = UiAssets::kBtnInlineData + 4u * UiAssets::kBtnInlineStrideBytes;
				BlitMask4Buf(s_toastBand, s_toastWBand, kToastW, r3Mask,
					UiAssets::kBtnInlineSize, UiAssets::kBtnInlineSize,
					px, 91, gy, welMaxX, 244, 243, 248, 245);
				px += (int)UiAssets::kBtnInlineSize + 9;

				DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_SMALL, "+",
					px, 90, gy, welMaxX, 236, 235, 241, 165);
				px += (int)MeasureText(FONT_SMALL, "+") + 9;

				BlitMask4Buf(s_toastBand, s_toastWBand, kToastW, UiAssets::kDpadRightData,
					UiAssets::kDpadRightSize, UiAssets::kDpadRightSize,
					px, 89, gy, welMaxX, 244, 243, 248, 248);
				px += (int)UiAssets::kDpadRightSize + 11;

				DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_SMALL, "to open",
					px, 90, gy, welMaxX, 236, 235, 241, 185);
			} else if (g_toast.isTrackerPrompt) {
				DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_TITLE, g_toast.title,
					textX, 34, gy, textMaxX, 246, 245, 250);

				int px = textX;
				DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_SMALL, "Press",
					px, 90, gy, textMaxX, 236, 235, 241, 185);
				px += (int)MeasureText(FONT_SMALL, "Press") + 10;

				BlitMask4Buf(s_toastBand, s_toastWBand, kToastW, UiAssets::kDpadRightData,
					UiAssets::kDpadRightSize, UiAssets::kDpadRightSize,
					px, 89, gy, textMaxX, 246, 245, 250, 248);
				px += (int)UiAssets::kDpadRightSize + 11;

				DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_SMALL, "to disable",
					px, 90, gy, textMaxX, 236, 235, 241, 185);

				BlitMask4Buf(s_toastBand, s_toastWBand, kToastW, icoMask,
					UiAssets::kIconSize, UiAssets::kIconSize,
					icoX, icoY, gy, (int)kToastW - padR + 4, 238, 237, 243, 175);
				if (g_toast.amberDot) {
					DrawDotBandBuf(s_toastBand, s_toastWBand, kToastW, icoX + 2, icoY + 2, 10, gy,
						pal.bgTop[0], pal.bgTop[1], pal.bgTop[2], 245);
					DrawDotBandBuf(s_toastBand, s_toastWBand, kToastW, icoX + 2, icoY + 2, 7, gy,
						pal.amber[0], pal.amber[1], pal.amber[2], 255);
				}
			} else {
				DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_TITLE, g_toast.title,
					textX, titleY, gy, textMaxX, 244, 243, 248);
				if (hasSub) {
					DrawTextBuf(s_toastBand, s_toastWBand, kToastW, FONT_SMALL, g_toast.subtitle,
						textX, subY, gy, textMaxX, 236, 235, 241, 155);
				}

				BlitMask4Buf(s_toastBand, s_toastWBand, kToastW, icoMask,
					UiAssets::kIconSize, UiAssets::kIconSize,
					icoX, icoY, gy, (int)kToastW - padR + 4, 238, 237, 243, 150);
				if (g_toast.amberDot) {
					DrawDotBandBuf(s_toastBand, s_toastWBand, kToastW, icoX + 2, icoY + 2, 10, gy,
						pal.bgTop[0], pal.bgTop[1], pal.bgTop[2], 245);
					DrawDotBandBuf(s_toastBand, s_toastWBand, kToastW, icoX + 2, icoY + 2, 7, gy,
						pal.amber[0], pal.amber[1], pal.amber[2], 255);
				}
			}

			bool useBlur = g_toastBlur.captured && opacity < 100;
			uint32_t tmpFg[32];
			for (uint32_t bx = 0; bx < kToastCols; bx++) {
				uint32_t gx = bx * 4u;
				for (uint32_t j = 0; j < 8; j++) {
					uint32_t row = j * kToastW + gx;
					for (uint32_t dx = 0; dx < 4; dx++) {
						tmpFg[j * 4 + dx] = (s_toastBand[row + dx] & 0x00FFFFFFu) | ((uint32_t)s_toastWBand[row + dx] << 24);
					}
				}
				CompositeBlockGrid(&g_toastCache[(by * kToastCols + bx) * 32u], tmpFg, bx, by,
					g_toastBlur.out, kToastBlurW, useBlur);
			}
		}

		g_toastCachedRev = g_toast.rev;
		s_toastCachedOpacity = opacity;
		s_toastCachedBlur = g_toastBlur.captured && opacity < 100;
		s_toastCachedHdr = g_hdrMode;
		s_toastBuilt = true;
		g_toastCacheValid = true;
	}

	void RebuildSpeedoCache(int dispSpd, int barPx, int mode, int opacity)
	{
		if (!g_speedoCache) return;
		const Palette& pal = kPalette;

		uint8_t tintA = OpacityToTintAlpha(opacity);
		uint8_t w0 = (uint8_t)(255u - tintA);

		uint32_t tag = (uint32_t)(dispSpd ^ (barPx << 2) ^ (mode << 5)) % 63u;
		s_speedoSentinel = MakeSentinelFb(tag);
		s_speedoFadeSentinel = MakeSentinelFb(63u);

		char numStr[12];
		snprintf(numStr, sizeof(numStr), "%d", dispSpd);
		const char* unitStr = (mode == 2) ? "MPH" : "KM/H";
		int numW = (int)MeasureText(FONT_TITLE, numStr);
		int unitW = (int)MeasureUpperText(FONT_SMALL, unitStr);
		int totalW = numW + 12 + unitW;
		int startX = ((int)kSpeedoW - totalW) / 2;
		if (startX < 20) startX = 20;

		const int barX0 = 28, barX1 = (int)kSpeedoW - 28;
		const int barY0 = 88, barY1 = 94;

		for (uint32_t by = 0; by < kSpeedoRows; by++) {
			uint32_t gy = by * 8u;
			for (uint32_t dy = 0; dy < 8; dy++) {
				uint32_t y = gy + dy;
				uint32_t t = (kSpeedoH > 1) ? ((y * 255u) / (kSpeedoH - 1u)) : 0u;
				uint32_t inv = 255u - t;
				uint8_t bgR = (uint8_t)((pal.bgTop[0] * inv + pal.bgBot[0] * t) / 255u);
				uint8_t bgG = (uint8_t)((pal.bgTop[1] * inv + pal.bgBot[1] * t) / 255u);
				uint8_t bgB = (uint8_t)((pal.bgTop[2] * inv + pal.bgBot[2] * t) / 255u);
				uint32_t initBg =
					((bgR * tintA + 127u) / 255u) |
					(((bgG * tintA + 127u) / 255u) << 8) |
					(((bgB * tintA + 127u) / 255u) << 16);
				uint32_t bandRow = dy * kSpeedoW;
				for (uint32_t x = 0; x < kSpeedoW; x++) {
					s_speedoBand[bandRow + x] = initBg;
					s_speedoWBand[bandRow + x] = w0;
				}
				if (y >= kSpeedoR && y + kSpeedoR < kSpeedoH) {
					BlendBandPxBuf(s_speedoBand, s_speedoWBand, bandRow + 0u, 255, 255, 255, 18);
					BlendBandPxBuf(s_speedoBand, s_speedoWBand, bandRow + (kSpeedoW - 1u), 255, 255, 255, 18);
				}
				if (y == 0u || y == kSpeedoH - 1u) {
					for (uint32_t x = kSpeedoR; x + kSpeedoR < kSpeedoW; x++)
						BlendBandPxBuf(s_speedoBand, s_speedoWBand, bandRow + x, 255, 255, 255, 18);
				}
			}

			DrawTextBuf(s_speedoBand, s_speedoWBand, kSpeedoW, FONT_TITLE, numStr,
				startX, 24, gy, (int)kSpeedoW - 20, 244, 243, 248);
			DrawTextBuf(s_speedoBand, s_speedoWBand, kSpeedoW, FONT_SMALL, unitStr,
				startX + numW + 12, 35, gy, (int)kSpeedoW - 16, 236, 235, 241, 145, true);

			DrawRoundedRectBandBuf(s_speedoBand, s_speedoWBand, kSpeedoW,
				barX0, barY0, barX1, barY1, 3, gy, 255, 255, 255, 34);
			if (barPx > 0) {
				DrawRoundedRectBandBuf(s_speedoBand, s_speedoWBand, kSpeedoW,
					barX0, barY0, barX0 + barPx, barY1, 3, gy,
					pal.accent[0], pal.accent[1], pal.accent[2], 235);
			}

			bool useBlur = g_speedoBlur.captured && opacity < 100;
			uint32_t tmpFg[32];
			for (uint32_t bx = 0; bx < kSpeedoCols; bx++) {
				uint32_t gx = bx * 4u;
				for (uint32_t j = 0; j < 8; j++) {
					uint32_t row = j * kSpeedoW + gx;
					for (uint32_t dx = 0; dx < 4; dx++) {
						tmpFg[j * 4 + dx] = (s_speedoBand[row + dx] & 0x00FFFFFFu) | ((uint32_t)s_speedoWBand[row + dx] << 24);
					}
				}
				CompositeBlockGrid(&g_speedoCache[(by * kSpeedoCols + bx) * 32u], tmpFg, bx, by,
					g_speedoBlur.out, kSpeedoBlurW, useBlur);
			}
		}

		g_speedoCachedVal = dispSpd;
		s_speedoCachedBar = barPx;
		s_speedoCachedMode = mode;
		s_speedoCachedOpacity = opacity;
		s_speedoCachedBlur = g_speedoBlur.captured && opacity < 100;
		s_speedoCachedHdr = g_hdrMode;
		s_speedoBuilt = true;
		g_speedoCacheValid = true;
	}

	void BlitHudInterior(uint8_t* dst, const uint32_t* fbCache, const uint32_t* tileOffs,
		uint32_t cols, uint32_t rows, uint32_t cornerR, bool canRead, uint32_t fade255)
	{
		const uint32_t kCornerCols = (cornerR + 3u) / 4u;
		const uint32_t kCornerRows = (cornerR + 7u) / 8u;
		if (fade255 == 255u) {
			for (uint32_t by = 0; by < rows; by++) {
				bool yCorner = (by < kCornerRows || by + kCornerRows >= rows);
				uint32_t bxStart = yCorner ? kCornerCols : 0u;
				uint32_t bxEnd   = yCorner ? (cols - kCornerCols) : cols;
				uint32_t rowBase = by * cols;
				for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
					uint32_t blkIdx = rowBase + bx;
					__m128i* d = (__m128i*)(dst + tileOffs[blkIdx]);
					const __m128i* s = (const __m128i*)&fbCache[blkIdx * 32u];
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
			return;
		}
		for (uint32_t by = 0; by < rows; by++) {
			bool yCorner = (by < kCornerRows || by + kCornerRows >= rows);
			uint32_t bxStart = yCorner ? kCornerCols : 0u;
			uint32_t bxEnd   = yCorner ? (cols - kCornerCols) : cols;
			uint32_t rowBase = by * cols;
			if (canRead) {
				for (uint32_t bxBase = bxStart; bxBase < bxEnd; bxBase += 64u) {
					uint32_t cnt = bxEnd - bxBase;
					if (cnt > 64u) cnt = 64u;
					for (uint32_t i = 0; i < cnt; i++) {
						const __m128i* cs = (const __m128i*)(dst + tileOffs[rowBase + bxBase + i]);
						__m128i* cd = (__m128i*)s_hudFadeChunkCur[i];
						for (int k = 0; k < 8; k++) cd[k] = _mm_stream_load_si128((__m128i*)(cs + k));
					}
					for (uint32_t i = 0; i < cnt; i++) {
						const uint32_t* fb = &fbCache[(rowBase + bxBase + i) * 32u];
						uint32_t* cur = s_hudFadeChunkCur[i];
						for (uint32_t p = 0; p < 32u; p++) {
							cur[p] = BlendFbPx(cur[p], fb[p], (uint8_t)fade255);
						}
					}
					for (uint32_t i = 0; i < cnt; i++) {
						__m128i* d = (__m128i*)(dst + tileOffs[rowBase + bxBase + i]);
						const __m128i* s = (const __m128i*)s_hudFadeChunkCur[i];
						for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_load_si128(s + k));
					}
				}
			} else {
				for (uint32_t bx = bxStart; bx < bxEnd; bx++) {
					uint32_t blkIdx = rowBase + bx;
					__m128i* d = (__m128i*)(dst + tileOffs[blkIdx]);
					const __m128i* s = (const __m128i*)&fbCache[blkIdx * 32u];
					for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_load_si128(s + k));
				}
			}
		}
	}
}

namespace Detail {
	void PrepareToastCache()
	{
		if (!g_toastCache || g_toast.untilMs == 0) return;
		int opacity = PinStore::GetOpacity();
		bool wantBlur = g_toastBlur.captured && opacity < 100;
		if (!g_toastCacheValid || g_toastCachedRev != g_toast.rev || s_toastCachedOpacity != opacity ||
			s_toastCachedBlur != wantBlur || s_toastCachedHdr != g_hdrMode) {
			RebuildToastCache(opacity);
		}
	}

	void PrepareSpeedoCache(int dispSpd, int rawKmh, int mode)
	{
		if (!g_speedoCache) return;
		int opacity = PinStore::GetOpacity();
		int barPx = (rawKmh * 192) / 240;
		if (barPx < 0) barPx = 0;
		if (barPx > 192) barPx = 192;
		bool wantBlur = g_speedoBlur.captured && opacity < 100;
		if (!g_speedoCacheValid || dispSpd != g_speedoCachedVal || barPx != s_speedoCachedBar ||
			mode != s_speedoCachedMode || opacity != s_speedoCachedOpacity ||
			s_speedoCachedBlur != wantBlur || s_speedoCachedHdr != g_hdrMode) {
			RebuildSpeedoCache(dispSpd, barPx, mode, opacity);
		}
	}

	bool DrawToast(uint64_t buffer, int bufIdx, uint64_t nowMs, bool allowBlur, bool stacked, bool isFrontBuf)
	{
		if (!g_toastCache || nowMs >= g_toast.untilMs) return false;
		int opacity = PinStore::GetOpacity();

		const uint32_t toastY = stacked ? kToastStackedY : kToastY;
		const uint32_t* tileOffs = stacked ? g_toastStackedTileOffs : g_toastTileOffs;

		uint32_t fade255 = 255u;
		if (!g_toast.skipFadeIn && nowMs >= g_toast.startMs) {
			uint64_t el = nowMs - g_toast.startMs;
			if (el < kToastFadeInMs) {
				uint32_t inv = (uint32_t)(((kToastFadeInMs - el) * 255u) / kToastFadeInMs);
				fade255 = 255u - ((inv * inv) / 255u);
				if (fade255 < 24u) fade255 = 24u;
			}
		}
		uint64_t rem = g_toast.untilMs - nowMs;
		if (rem < kToastFadeMs) {
			uint32_t outA = (uint32_t)((rem * 255u) / kToastFadeMs);
			if (outA < fade255) fade255 = outA;
		}
		if (fade255 == 0) return false;

		bool canRead = (bufIdx >= 0 && bufIdx < kMaxDispBufs && g_readable[bufIdx]);
		int matches = (canRead && g_toastSentPx[bufIdx] != 0 && g_toastSentY[bufIdx] == toastY)
			? CountToastSentinels(buffer, g_toastSentPx[bufIdx], toastY) : 0;
		if (!isFrontBuf && matches >= 2 && matches < 4) return false;
		bool allIntact = (matches == 4);
		bool hasPrevToast = (matches >= 3);
		if (s_toastBuilt && s_toastCachedHdr == g_hdrMode && allIntact &&
			(fade255 < 255u || g_toastSentPx[bufIdx] == s_toastSentinel)) {
			return false;
		}

		bool capturedNow = false;
		bool hadBlurBefore = g_toastBlur.captured;
		if (allowBlur && canRead && opacity < 100 && !hasPrevToast) {
			capturedNow = CaptureToastBg(buffer, nowMs, toastY);
			if (capturedNow) g_toastCacheValid = false;
		}

		bool mustBuildNow = (!s_toastBuilt) || (s_toastCachedHdr != g_hdrMode) ||
			(!hadBlurBefore && g_toastBlur.captured && opacity < 100);
		if (mustBuildNow) RebuildToastCache(opacity);

		const uint32_t stampSent = (fade255 == 255u) ? s_toastSentinel : s_toastFadeSentinel;
		const bool skipDirtyToastCorners = allIntact && fade255 == 255u &&
			bufIdx >= 0 && bufIdx < kMaxDispBufs && g_toastSentPx[bufIdx] != s_toastFadeSentinel;

		uint8_t* dst = (uint8_t*)buffer;
		BlitHudInterior(dst, g_toastCache, tileOffs, kToastCols, kToastRows, kToastR, canRead, fade255);
		if (!skipDirtyToastCorners) {
			DrawBatchedCorners(buffer, g_toastCache, tileOffs, kToastCols, kToastRows,
				kToastW, kToastH, canRead, fade255, !hasPrevToast);
		}
		if (stampSent) {
			for (int si = 0; si < 4; si++) {
				*(volatile uint32_t*)(dst + TiledOffset(kToastX + kToastSentX[si], toastY + kToastSentY[si])) = stampSent;
			}
		}
		if (canRead && !hasPrevToast) {
			DrawOuterDropShadow(buffer, kToastX, toastY, kToastW, kToastH, fade255);
		}

		if (bufIdx >= 0 && bufIdx < kMaxDispBufs) {
			g_toastSentPx[bufIdx] = stampSent;
			g_toastSentY[bufIdx] = toastY;
		}
		return capturedNow;
	}

	bool DrawSpeedo(uint64_t buffer, int bufIdx, uint64_t nowMs, uint32_t fade255,
		int dispSpd, int rawKmh, int mode, bool allowBlur, bool isFrontBuf)
	{
		if (!g_speedoCache || fade255 == 0) return false;
		int opacity = PinStore::GetOpacity();
		int barPx = (rawKmh * 192) / 240;
		if (barPx < 0) barPx = 0;
		if (barPx > 192) barPx = 192;

		bool canRead = (bufIdx >= 0 && bufIdx < kMaxDispBufs && g_readable[bufIdx]);
		int matches = (canRead && g_speedoSentPx[bufIdx] != 0)
			? CountSpeedoSentinels(buffer, g_speedoSentPx[bufIdx]) : 0;
		if (!isFrontBuf && matches >= 2 && matches < 4) return false;
		bool allIntact = (matches == 4);
		bool hasPrev = (matches >= 3);
		if (s_speedoBuilt && s_speedoCachedHdr == g_hdrMode && allIntact &&
			(fade255 < 255u || g_speedoSentPx[bufIdx] == s_speedoSentinel)) {
			return false;
		}

		bool capturedNow = false;
		bool hadBlurBefore = g_speedoBlur.captured;
		if (allowBlur && canRead && opacity < 100 && !hasPrev) {
			capturedNow = CaptureSpeedoBg(buffer, nowMs);
			if (capturedNow) g_speedoCacheValid = false;
		}

		bool mustBuildNow = (!s_speedoBuilt) || (s_speedoCachedHdr != g_hdrMode) ||
			(!hadBlurBefore && g_speedoBlur.captured && opacity < 100);
		if (mustBuildNow) RebuildSpeedoCache(dispSpd, barPx, mode, opacity);

		const uint32_t stampSent = (fade255 == 255u) ? s_speedoSentinel : s_speedoFadeSentinel;
		const bool skipDirtySpeedoCorners = allIntact && fade255 == 255u &&
			bufIdx >= 0 && bufIdx < kMaxDispBufs && g_speedoSentPx[bufIdx] != s_speedoFadeSentinel;

		uint8_t* dst = (uint8_t*)buffer;
		BlitHudInterior(dst, g_speedoCache, g_speedoTileOffs, kSpeedoCols, kSpeedoRows, kSpeedoR, canRead, fade255);
		if (!skipDirtySpeedoCorners) {
			DrawBatchedCorners(buffer, g_speedoCache, g_speedoTileOffs, kSpeedoCols, kSpeedoRows,
				kSpeedoW, kSpeedoH, canRead, fade255, !hasPrev);
		}
		if (stampSent) {
			for (int si = 0; si < 4; si++) {
				*(volatile uint32_t*)(dst + TiledOffset(kSpeedoX + kSpeedoSentX[si], kSpeedoY + kSpeedoSentY[si])) = stampSent;
			}
		}
		if (canRead && !hasPrev) {
			DrawOuterDropShadow(buffer, kSpeedoX, kSpeedoY, kSpeedoW, kSpeedoH, fade255);
		}

		if (bufIdx >= 0 && bufIdx < kMaxDispBufs) g_speedoSentPx[bufIdx] = stampSent;
		return capturedNow;
	}
}

void ShowToast(const char* title, const char* subtitle, uint8_t menuIcon, bool amberDot)
{
	uint64_t now = NowMs();
	bool wasLive = (g_toast.untilMs > 0 && now < g_toast.untilMs);
	snprintf(g_toast.title, sizeof(g_toast.title), "%s", title ? title : "");
	snprintf(g_toast.subtitle, sizeof(g_toast.subtitle), "%s", subtitle ? subtitle : "");
	g_toast.credit[0] = 0;
	g_toast.icon = menuIcon;
	g_toast.amberDot = amberDot;
	g_toast.isWelcome = false;
	g_toast.isTrackerPrompt = false;
	g_toast.skipFadeIn = wasLive;
	g_toast.rev = ++s_toastRevSeq;
	g_toast.startMs = now;
	g_toast.untilMs = now + kToastDurationMs;
	if (!wasLive) { g_toastBlur.Reset(); s_toastBuilt = false; }
}

void ShowWelcomeToast(const char* name, const char* credit, uint32_t durationMs)
{
	uint64_t now = NowMs();
	bool wasLive = (g_toast.untilMs > 0 && now < g_toast.untilMs);
	snprintf(g_toast.title, sizeof(g_toast.title), "%s", name ? name : "Vice Suite");
	g_toast.subtitle[0] = 0;
	snprintf(g_toast.credit, sizeof(g_toast.credit), "%s", credit ? credit : "");
	g_toast.icon = Menu::ICON_CHECK;
	g_toast.amberDot = false;
	g_toast.isWelcome = true;
	g_toast.isTrackerPrompt = false;
	g_toast.skipFadeIn = wasLive;
	g_toast.rev = ++s_toastRevSeq;
	g_toast.startMs = now;
	g_toast.untilMs = now + (durationMs ? (uint64_t)durationMs : 6000ull);
	if (!wasLive) { g_toastBlur.Reset(); s_toastBuilt = false; }
}

void ShowTrackerPromptToast(const char* title, uint32_t durationMs)
{
	uint64_t now = NowMs();
	bool wasLive = (g_toast.untilMs > 0 && now < g_toast.untilMs);
	snprintf(g_toast.title, sizeof(g_toast.title), "%s", title ? title : "Vehicle tracker");
	g_toast.subtitle[0] = 0;
	g_toast.credit[0] = 0;
	g_toast.icon = Menu::ICON_SHIELD;
	g_toast.amberDot = false;
	g_toast.isWelcome = false;
	g_toast.isTrackerPrompt = true;
	g_toast.skipFadeIn = wasLive;
	g_toast.rev = ++s_toastRevSeq;
	g_toast.startMs = now;
	g_toast.untilMs = now + (durationMs ? (uint64_t)durationMs : 5000ull);
	if (!wasLive) { g_toastBlur.Reset(); s_toastBuilt = false; }
}

void DismissTrackerPromptToast()
{
	uint64_t now = NowMs();
	if (g_toast.isTrackerPrompt && g_toast.untilMs > now + kToastFadeMs) {
		g_toast.untilMs = now + kToastFadeMs;
	}
}

bool ToastActive()
{
	uint64_t now = NowMs();
	return g_toast.untilMs > 0 && now < g_toast.untilMs;
}

} // namespace Overlay
