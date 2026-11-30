#include "overlay/OverlayInternal.h"
#include "overlay/UiAssets.h"
#include <emmintrin.h>

namespace Overlay {
namespace Detail {

namespace {
	void GetFontSpec(FontKind fk, uint32_t* outH, const uint8_t** outW, const uint8_t** outAdv,
		const uint32_t** outOff, const uint8_t** outData)
	{
		if (fk == FONT_MAIN) {
			*outH = UiAssets::kFontMainHeight;
			*outW = UiAssets::kFontMainWidths;
			*outAdv = UiAssets::kFontMainAdvances;
			*outOff = UiAssets::kFontMainOffsets;
			*outData = UiAssets::kFontMainData;
		} else if (fk == FONT_TITLE) {
			*outH = UiAssets::kFontTitleHeight;
			*outW = UiAssets::kFontTitleWidths;
			*outAdv = UiAssets::kFontTitleAdvances;
			*outOff = UiAssets::kFontTitleOffsets;
			*outData = UiAssets::kFontTitleData;
		} else if (fk == FONT_SMALL) {
			*outH = UiAssets::kFontSmallHeight;
			*outW = UiAssets::kFontSmallWidths;
			*outAdv = UiAssets::kFontSmallAdvances;
			*outOff = UiAssets::kFontSmallOffsets;
			*outData = UiAssets::kFontSmallData;
		} else {
			*outH = UiAssets::kFontCondHeight;
			*outW = UiAssets::kFontCondWidths;
			*outAdv = UiAssets::kFontCondAdvances;
			*outOff = UiAssets::kFontCondOffsets;
			*outData = UiAssets::kFontCondData;
		}
	}
}

uint32_t MeasureText(FontKind fk, const char* s)
{
	if (!s) return 0;
	uint32_t fH; const uint8_t* widths; const uint8_t* advs; const uint32_t* offs; const uint8_t* data;
	GetFontSpec(fk, &fH, &widths, &advs, &offs, &data);
	uint32_t total = 0;
	for (; *s; s++) {
		unsigned char uc = (unsigned char)*s;
		if (uc < 32 || uc > 126) uc = '?';
		total += advs[uc - 32];
	}
	return total;
}

uint32_t MeasureUpperText(FontKind fk, const char* s)
{
	if (!s) return 0;
	uint32_t fH; const uint8_t* widths; const uint8_t* advs; const uint32_t* offs; const uint8_t* data;
	GetFontSpec(fk, &fH, &widths, &advs, &offs, &data);
	uint32_t total = 0;
	for (; *s; s++) {
		unsigned char uc = (unsigned char)ToUpperCh(*s);
		if (uc < 32 || uc > 126) uc = '?';
		total += advs[uc - 32];
	}
	return total;
}

void BlendBandPxBuf(uint32_t* band, uint8_t* wBand, uint32_t idx,
	uint8_t fgR, uint8_t fgG, uint8_t fgB, uint8_t alpha)
{
	if (alpha == 0) return;
	if (alpha == 255) {
		band[idx] = (uint32_t)fgR | ((uint32_t)fgG << 8) | ((uint32_t)fgB << 16);
		wBand[idx] = 0;
		return;
	}
	uint32_t bg = band[idx];
	uint32_t inv = 255u - alpha;
	uint8_t r = (uint8_t)(((bg & 0xFFu) * inv + fgR * alpha + 127u) / 255u);
	uint8_t g = (uint8_t)((((bg >> 8) & 0xFFu) * inv + fgG * alpha + 127u) / 255u);
	uint8_t b = (uint8_t)((((bg >> 16) & 0xFFu) * inv + fgB * alpha + 127u) / 255u);
	band[idx] = (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16);
	wBand[idx] = (uint8_t)((wBand[idx] * inv + 127u) / 255u);
}

void BlitMask4Buf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	const uint8_t* mask, uint32_t maskW, uint32_t maskH, int ox, int oy,
	uint32_t bandY, int maxRight, uint8_t r, uint8_t g, uint8_t b, uint8_t alphaScale)
{
	int y0 = (int)bandY > oy ? (int)bandY : oy;
	int y1 = (int)(bandY + 8) < (oy + (int)maskH) ? (int)(bandY + 8) : (oy + (int)maskH);
	if (y0 >= y1) return;

	int x0 = ox < 0 ? 0 : ox;
	int x1 = ox + (int)maskW;
	if (x1 > maxRight) x1 = maxRight;
	if (x1 > (int)bufW) x1 = (int)bufW;
	if (x0 >= x1) return;

	for (int y = y0; y < y1; y++) {
		uint32_t my = (uint32_t)(y - oy);
		uint32_t bandRow = (uint32_t)(y - (int)bandY) * bufW;
		uint32_t rowBase = my * maskW;
		for (int x = x0; x < x1; x++) {
			uint32_t pi = rowBase + (uint32_t)(x - ox);
			uint8_t packed = mask[pi >> 1];
			uint8_t nib = (pi & 1u) ? (packed & 0xFu) : (packed >> 4);
			if (nib) {
				uint8_t a = (uint8_t)(nib * 17u);
				if (alphaScale < 255) a = (uint8_t)((a * alphaScale + 127u) / 255u);
				BlendBandPxBuf(band, wBand, bandRow + (uint32_t)x, r, g, b, a);
			}
		}
	}
}

void DrawTextBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	FontKind fk, const char* s, int ox, int oy, uint32_t bandY, int maxRight,
	uint8_t r, uint8_t g, uint8_t b, uint8_t alphaScale, bool forceUpper)
{
	if (!s || !*s) return;
	uint32_t fH; const uint8_t* widths; const uint8_t* advs; const uint32_t* offs; const uint8_t* data;
	GetFontSpec(fk, &fH, &widths, &advs, &offs, &data);
	if ((int)(bandY + 8) <= oy || (int)bandY >= oy + (int)fH) return;

	int cx = ox;
	for (; *s; s++) {
		unsigned char uc = (unsigned char)(forceUpper ? ToUpperCh(*s) : *s);
		if (uc < 32 || uc > 126) uc = '?';
		uint32_t idx = uc - 32;
		uint32_t gw = widths[idx];
		if (cx >= maxRight) break;
		BlitMask4Buf(band, wBand, bufW, data + offs[idx], gw, fH, cx, oy, bandY, maxRight, r, g, b, alphaScale);
		cx += advs[idx];
	}
}

void DrawDotBandBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	int cx, int cy, int rad, uint32_t bandY, uint8_t r, uint8_t g, uint8_t b, uint8_t maxA)
{
	int radSq = rad * rad;
	for (int dy = 0; dy < 8; dy++) {
		int py = (int)bandY + dy;
		int yy = py - cy;
		if (yy * yy > radSq + rad * 2) continue;
		uint32_t bandRow = (uint32_t)dy * bufW;
		for (int xx = -rad - 1; xx <= rad + 1; xx++) {
			int px = cx + xx;
			if (px < 0 || px >= (int)bufW) continue;
			int d2 = xx * xx + yy * yy;
			if (d2 <= radSq) {
				uint8_t a = (d2 + rad <= radSq) ? maxA : (uint8_t)((maxA * 155u) / 255u);
				BlendBandPxBuf(band, wBand, bandRow + (uint32_t)px, r, g, b, a);
			}
		}
	}
}

void DrawRoundedRectBandBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	int x0, int y0, int x1, int y1, int rad, uint32_t bandY,
	uint8_t fillR, uint8_t fillG, uint8_t fillB, uint8_t fillA)
{
	int w = x1 - x0;
	int h = y1 - y0;
	if (w <= 0 || h <= 0 || fillA == 0) return;
	int yS = (int)bandY > y0 ? (int)bandY : y0;
	int yE = (int)(bandY + 8) < y1 ? (int)(bandY + 8) : y1;
	if (yS >= yE) return;

	int cx0 = x0 < 0 ? 0 : x0;
	int cx1 = x1 > (int)bufW ? (int)bufW : x1;
	if (cx0 >= cx1) return;

	if (rad * 2 > w) rad = w / 2;
	if (rad * 2 > h) rad = h / 2;
	int r2 = rad * rad;
	int inL = x0 + rad;
	int inR = x1 - 1 - rad;
	int inT = y0 + rad;
	int inB = y1 - 1 - rad;

	for (int py = yS; py < yE; py++) {
		int dy = (py < inT) ? (inT - py) : (py > inB ? (py - inB) : 0);
		uint32_t bandRow = (uint32_t)(py - (int)bandY) * bufW;
		for (int px = cx0; px < cx1; px++) {
			int dx = (px < inL) ? (inL - px) : (px > inR ? (px - inR) : 0);
			if (dx && dy) {
				int d2 = dx * dx + dy * dy;
				if (d2 > r2) continue;
				uint8_t a = (d2 + rad <= r2) ? fillA : (uint8_t)((fillA * 145u) / 255u);
				BlendBandPxBuf(band, wBand, bandRow + (uint32_t)px, fillR, fillG, fillB, a);
			} else {
				BlendBandPxBuf(band, wBand, bandRow + (uint32_t)px, fillR, fillG, fillB, fillA);
			}
		}
	}
}

void CompositeBlockGrid(uint32_t* dst32, const uint32_t* fg32, uint32_t bx, uint32_t by,
	const uint32_t* blurGrid, int blurW, bool useBlur)
{
	if (!useBlur) {
		if (g_hdrMode) {
			for (int i = 0; i < 32; i++) {
				uint32_t fg = fg32[i];
				dst32[i] = PackHdrRgb((uint8_t)(fg & 0xFFu), (uint8_t)((fg >> 8) & 0xFFu), (uint8_t)((fg >> 16) & 0xFFu));
			}
		} else {
			for (int i = 0; i < 32; i++) dst32[i] = fg32[i] | 0xFF000000u;
		}
		return;
	}
	uint32_t gx = bx >> 4;
	uint32_t gy = by >> 3;
	uint32_t fx0 = (bx & 15u) << 2;
	uint32_t fy0 = (by & 7u) << 3;

	const uint32_t* r0 = &blurGrid[gy * (uint32_t)blurW + gx];
	const uint32_t* r1 = r0 + blurW;
	uint32_t c00 = r0[0], c10 = r0[1];
	uint32_t c01 = r1[0], c11 = r1[1];

	int r00 = (int)(c00 & 0xFFu), g00 = (int)((c00 >> 8) & 0xFFu), b00 = (int)((c00 >> 16) & 0xFFu);
	int r01 = (int)(c01 & 0xFFu), g01 = (int)((c01 >> 8) & 0xFFu), b01 = (int)((c01 >> 16) & 0xFFu);
	int drTop = (int)(c10 & 0xFFu) - r00, dgTop = (int)((c10 >> 8) & 0xFFu) - g00, dbTop = (int)((c10 >> 16) & 0xFFu) - b00;
	int drBot = (int)(c11 & 0xFFu) - r01, dgBot = (int)((c11 >> 8) & 0xFFu) - g01, dbBot = (int)((c11 >> 16) & 0xFFu) - b01;

	int baseTopR = (r00 << 6) + drTop * (int)fx0;
	int baseTopG = (g00 << 6) + dgTop * (int)fx0;
	int baseTopB = (b00 << 6) + dbTop * (int)fx0;
	int baseBotR = (r01 << 6) + drBot * (int)fx0;
	int baseBotG = (g01 << 6) + dgBot * (int)fx0;
	int baseBotB = (b01 << 6) + dbBot * (int)fx0;

	const bool hdr = g_hdrMode;
	for (uint32_t j = 0; j < 8; j++) {
		int fy = (int)(fy0 + j);
		int iy = 64 - fy;
		int curR = baseTopR * iy + baseBotR * fy;
		int curG = baseTopG * iy + baseBotG * fy;
		int curB = baseTopB * iy + baseBotB * fy;
		int stepR = drTop * iy + drBot * fy;
		int stepG = dgTop * iy + dgBot * fy;
		int stepB = dbTop * iy + dbBot * fy;

		for (uint32_t dx = 0; dx < 4; dx++) {
			uint32_t fg = fg32[j * 4 + dx];
			uint32_t w = fg >> 24;
			if (w) {
				uint32_t br = (uint32_t)(curR >> 12);
				uint32_t bg = (uint32_t)(curG >> 12);
				uint32_t bb = (uint32_t)(curB >> 12);
				uint32_t r = (fg & 0xFFu) + (((br * w) * 257u) >> 16);
				uint32_t g = ((fg >> 8) & 0xFFu) + (((bg * w) * 257u) >> 16);
				uint32_t b = ((fg >> 16) & 0xFFu) + (((bb * w) * 257u) >> 16);
				if (r > 255u) r = 255u;
				if (g > 255u) g = 255u;
				if (b > 255u) b = 255u;
				dst32[j * 4 + dx] = hdr ? PackHdrRgb((uint8_t)r, (uint8_t)g, (uint8_t)b)
					: (r | (g << 8) | (b << 16) | 0xFF000000u);
			} else {
				dst32[j * 4 + dx] = hdr
					? PackHdrRgb((uint8_t)(fg & 0xFFu), (uint8_t)((fg >> 8) & 0xFFu), (uint8_t)((fg >> 16) & 0xFFu))
					: (fg | 0xFF000000u);
			}
			curR += stepR;
			curG += stepG;
			curB += stepB;
		}
	}
}

bool CompositePremulOverLive(uint32_t* dst32, const uint32_t* fg32, const volatile uint32_t* cur,
	bool canRead, uint32_t fade255)
{
	bool any = false;
	for (int i = 0; i < 32; i++) {
		if ((fg32[i] >> 24) < 255u) { any = true; break; }
	}
	if (!any) return false;

	const bool hdr = g_hdrMode;
	const uint32_t fallbackBg = PackFbRgb(24, 24, 32);

	for (int i = 0; i < 32; i++) {
		uint32_t fg = fg32[i];
		uint32_t w = fg >> 24;
		if (w == 255u) {
			dst32[i] = canRead ? cur[i] : fallbackBg;
			continue;
		}
		uint32_t fgR = fg & 0xFFu;
		uint32_t fgG = (fg >> 8) & 0xFFu;
		uint32_t fgB = (fg >> 16) & 0xFFu;
		if (hdr) {
			uint32_t srcA = 255u - w;
			uint32_t ur = (fgR * 255u) / srcA; if (ur > 255u) ur = 255u;
			uint32_t ug = (fgG * 255u) / srcA; if (ug > 255u) ug = 255u;
			uint32_t ub = (fgB * 255u) / srcA; if (ub > 255u) ub = 255u;
			uint32_t fgFb = PackHdrRgb((uint8_t)ur, (uint8_t)ug, (uint8_t)ub);
			uint32_t effA = (fade255 < 255u) ? ((srcA * fade255 + 127u) / 255u) : srcA;
			uint32_t orig = canRead ? cur[i] : fallbackBg;
			dst32[i] = BlendFbPx(orig, fgFb, (uint8_t)effA);
			continue;
		}
		if (fade255 < 255u) {
			fgR = (fgR * fade255 + 127u) / 255u;
			fgG = (fgG * fade255 + 127u) / 255u;
			fgB = (fgB * fade255 + 127u) / 255u;
			uint32_t a = ((255u - w) * fade255 + 127u) / 255u;
			w = 255u - a;
		}
		if (w == 0) {
			dst32[i] = fgR | (fgG << 8) | (fgB << 16) | 0xFF000000u;
		} else {
			uint32_t orig = canRead ? cur[i] : fallbackBg;
			uint32_t r = fgR + ((((orig & 0xFFu) * w) * 257u) >> 16);
			uint32_t g = fgG + (((((orig >> 8) & 0xFFu) * w) * 257u) >> 16);
			uint32_t b = fgB + (((((orig >> 16) & 0xFFu) * w) * 257u) >> 16);
			if (r > 255u) r = 255u;
			if (g > 255u) g = 255u;
			if (b > 255u) b = 255u;
			dst32[i] = r | (g << 8) | (b << 16) | 0xFF000000u;
		}
	}
	return true;
}

namespace {
	uint8_t s_cornerShadow[kCornerR * kCornerR];

	uint32_t Isqrt32(uint32_t v)
	{
		uint32_t r = 0, bit = 1u << 30;
		while (bit > v) bit >>= 2;
		while (bit != 0) {
			if (v >= r + bit) {
				v -= r + bit;
				r = (r >> 1) + bit;
			} else {
				r >>= 1;
			}
			bit >>= 2;
		}
		return r;
	}
}

void BlendCornerBlockBuf(uint32_t* group, const volatile uint32_t* cur,
	uint32_t bx, uint32_t by, uint32_t cardW, uint32_t cardH, uint32_t fade255, bool drawShadow)
{
	const uint32_t rimWhite = PackFbRgb(255, 255, 255);
	const uint32_t shadowDark = PackFbRgb(6, 5, 10);
	uint32_t x0 = bx * 4u, y0 = by * 8u;
	for (uint32_t j = 0; j < 8; j++) {
		uint32_t py = y0 + j;
		uint32_t cy = (py < kCornerR) ? py : (py >= cardH - kCornerR ? (cardH - 1u - py) : kCornerR);
		if (cy >= kCornerR) continue;
		for (uint32_t dx = 0; dx < 4; dx++) {
			uint32_t px = x0 + dx;
			uint32_t cx = (px < kCornerR) ? px : (px >= cardW - kCornerR ? (cardW - 1u - px) : kCornerR);
			if (cx >= kCornerR) continue;
			uint32_t idx = j * 4u + dx;
			uint8_t cov = g_cornerCov[cy * kCornerR + cx];
			uint32_t bg = cur[idx];
			if (drawShadow && cov < 255) {
				uint8_t sa = s_cornerShadow[cy * kCornerR + cx];
				if (sa && fade255 < 255u) sa = (uint8_t)((sa * fade255 + 127u) / 255u);
				if (sa) bg = BlendFbPx(bg, shadowDark, sa);
			}
			if (cov == 0) {
				group[idx] = bg;
			} else {
				uint32_t card = group[idx];
				uint8_t rim = g_cornerRim[cy * kCornerR + cx];
				if (rim) card = BlendFbPx(card, rimWhite, rim);
				uint8_t effA = (fade255 < 255u) ? (uint8_t)((cov * fade255 + 127u) / 255u) : cov;
				group[idx] = (effA < 255u) ? BlendFbPx(bg, card, effA) : card;
			}
		}
	}
}

void DrawOuterDropShadow(uint64_t buffer, uint32_t rx, uint32_t ry, uint32_t rw, uint32_t rh, uint32_t fade255)
{
	if (fade255 == 0) return;
	const uint32_t pad = kShadowR;
	if (rx < pad || ry < pad || rx + rw + pad > 3840u || ry + rh + pad > 2160u) return;

	uint8_t* dst = (uint8_t*)buffer;
	const uint32_t shadowDark = PackFbRgb(6, 5, 10);
	const int32_t rad8 = (int32_t)kCornerR * 8;
	const int32_t maxD8 = (int32_t)pad * 8;
	const int32_t inL8 = (int32_t)rx * 8 + rad8;
	const int32_t inR8 = (int32_t)(rx + rw) * 8 - rad8;
	const int32_t inT8 = (int32_t)ry * 8 + rad8;
	const int32_t inB8 = (int32_t)(ry + rh) * 8 - rad8;

	auto drawStrip = [&](uint32_t xStart, uint32_t xEnd, uint32_t yStart, uint32_t yEnd) {
		uint32_t group[32];
		uint8_t alphas[32];
		for (uint32_t y = yStart; y < yEnd; y += 8u) {
			for (uint32_t x = xStart; x < xEnd; x += 4u) {
				bool any = false;
				for (uint32_t j = 0; j < 8u; j++) {
					int32_t py8 = (int32_t)(y + j) * 8 + 4;
					int32_t qy8 = (py8 < inT8) ? (inT8 - py8) : (py8 > inB8 ? (py8 - inB8) : 0);
					for (uint32_t dx = 0; dx < 4u; dx++) {
						int32_t px8 = (int32_t)(x + dx) * 8 + 4;
						int32_t qx8 = (px8 < inL8) ? (inL8 - px8) : (px8 > inR8 ? (px8 - inR8) : 0);
						uint32_t idx = j * 4u + dx;
						int32_t dist8;
						if (qx8 > 0 && qy8 > 0) {
							uint32_t d8 = Isqrt32((uint32_t)(qx8 * qx8 + qy8 * qy8));
							dist8 = (int32_t)d8 - rad8;
						} else {
							dist8 = (qx8 > qy8 ? qx8 : qy8) - rad8;
						}
						uint8_t a = 0;
						if (dist8 >= 0 && dist8 < maxD8) {
							uint32_t u = (uint32_t)(maxD8 - dist8) * 255u / (uint32_t)maxD8;
							uint32_t aa = (((u * u) / 255u) * 50u) / 255u;
							if (fade255 < 255u) aa = (aa * fade255 + 127u) / 255u;
							a = (uint8_t)aa;
							if (a > 0u) any = true;
						}
						alphas[idx] = a;
					}
				}
				if (!any) continue;
				uint8_t* blkPtr = dst + TiledOffset(x, y);
				const __m128i* s = (const __m128i*)blkPtr;
				__m128i* g = (__m128i*)group;
				for (int k = 0; k < 8; k++) _mm_storeu_si128(g + k, _mm_loadu_si128(s + k));
				for (uint32_t idx = 0; idx < 32u; idx++) {
					if (alphas[idx]) group[idx] = BlendFbPx(group[idx], shadowDark, alphas[idx]);
				}
				__m128i* d = (__m128i*)blkPtr;
				for (int k = 0; k < 8; k++) _mm_stream_si128(d + k, _mm_loadu_si128(g + k));
			}
		}
	};

	drawStrip(rx - pad, rx + rw + pad, ry - pad, ry);
	drawStrip(rx - pad, rx + rw + pad, ry + rh, ry + rh + pad);
	drawStrip(rx - pad, rx, ry, ry + rh);
	drawStrip(rx + rw, rx + rw + pad, ry, ry + rh);
}

void InitCornerMasks()
{
	const int32_t scale = 8;
	const int32_t r = (int32_t)kCornerR * scale;
	const int32_t r2 = r * r;
	const int32_t rOuter2 = (r - 8) * (r - 8);
	const int32_t maxD8 = (int32_t)kShadowR * scale;
	for (uint32_t y = 0; y < kCornerR; y++) {
		for (uint32_t x = 0; x < kCornerR; x++) {
			uint32_t covHits = 0, rimSum = 0;
			for (int sy = 0; sy < 4; sy++) {
				int32_t dy = r - ((int32_t)y * scale + sy * 2 + 1);
				for (int sx = 0; sx < 4; sx++) {
					int32_t dx = r - ((int32_t)x * scale + sx * 2 + 1);
					int32_t d2 = dx * dx + dy * dy;
					if (d2 <= r2) {
						covHits++;
						if (d2 > rOuter2) rimSum += 20u;
					}
				}
			}
			g_cornerCov[y * kCornerR + x] = (uint8_t)((covHits * 255u + 8u) / 16u);
			g_cornerRim[y * kCornerR + x] = covHits ? (uint8_t)(rimSum / covHits) : 0u;

			int32_t cx8 = r - ((int32_t)x * scale + 4);
			int32_t cy8 = r - ((int32_t)y * scale + 4);
			int32_t d8 = (int32_t)Isqrt32((uint32_t)(cx8 * cx8 + cy8 * cy8)) - r;
			if (d8 < 0) d8 = 0;
			if (d8 < maxD8) {
				uint32_t u = (uint32_t)(maxD8 - d8) * 255u / (uint32_t)maxD8;
				s_cornerShadow[y * kCornerR + x] = (uint8_t)((((u * u) / 255u) * 50u) / 255u);
			} else {
				s_cornerShadow[y * kCornerR + x] = 0u;
			}
		}
	}
}

} // namespace Detail
} // namespace Overlay
