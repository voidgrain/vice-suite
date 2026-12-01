#include "overlay/OverlayInternal.h"
#include "overlay/UiAssets.h"
#include <smmintrin.h>
#include <string.h>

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
		} else if (fk == FONT_MICRO) {
			*outH = UiAssets::kFontMicroHeight;
			*outW = UiAssets::kFontMicroWidths;
			*outAdv = UiAssets::kFontMicroAdvances;
			*outOff = UiAssets::kFontMicroOffsets;
			*outData = UiAssets::kFontMicroData;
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
	uint8_t r = (uint8_t)Div255Round((bg & 0xFFu) * inv + fgR * alpha);
	uint8_t g = (uint8_t)Div255Round(((bg >> 8) & 0xFFu) * inv + fgG * alpha);
	uint8_t b = (uint8_t)Div255Round(((bg >> 16) & 0xFFu) * inv + fgB * alpha);
	band[idx] = (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16);
	wBand[idx] = (uint8_t)Div255Round(wBand[idx] * inv);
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

void DrawRoundedBorderBandBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	int x0, int y0, int x1, int y1, int rad, uint32_t bandY,
	uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	int w = x1 - x0;
	int h = y1 - y0;
	if (w <= 2 || h <= 2 || a == 0) return;
	int yS = (int)bandY > y0 ? (int)bandY : y0;
	int yE = (int)(bandY + 8) < y1 ? (int)(bandY + 8) : y1;
	if (yS >= yE) return;
	int cx0 = x0 < 0 ? 0 : x0;
	int cx1 = x1 > (int)bufW ? (int)bufW : x1;
	if (cx0 >= cx1) return;

	if (rad * 2 > w) rad = w / 2;
	if (rad * 2 > h) rad = h / 2;
	int r2Out = rad * rad;
	int rIn = (rad > 1) ? (rad - 1) : 0;
	int r2In = rIn * rIn;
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
				if (d2 <= r2Out && d2 >= r2In) {
					BlendBandPxBuf(band, wBand, bandRow + (uint32_t)px, r, g, b, a);
				}
			} else if (py == y0 || py == y1 - 1 || px == x0 || px == x1 - 1) {
				BlendBandPxBuf(band, wBand, bandRow + (uint32_t)px, r, g, b, a);
			}
		}
	}
}

void DrawNavArrowBandBuf(uint32_t* band, uint8_t* wBand, uint32_t bufW,
	int cx, int cy, int rad, int deg, uint32_t bandY,
	uint8_t r, uint8_t g, uint8_t b, uint8_t maxA)
{
	if (rad < 4 || maxA == 0) return;
	int y0 = cy - rad - 1;
	int y1 = cy + rad + 2;
	int yS = (int)bandY > y0 ? (int)bandY : y0;
	int yE = (int)(bandY + 8) < y1 ? (int)(bandY + 8) : y1;
	if (yS >= yE) return;

	// Quarter-wave sine table in [0..256] (0..90 deg in 1-deg steps, 91 entries)
	static const uint16_t kSinQ[91] = {
		  0,  4,  9, 13, 18, 22, 27, 31, 36, 40, 44, 49, 53, 58, 62, 66,
		 71, 75, 79, 83, 88, 92, 96,100,104,108,112,116,120,124,128,132,
		136,139,143,147,150,154,158,161,165,168,171,175,178,181,184,187,
		190,193,196,199,202,204,207,210,212,215,217,219,222,224,226,228,
		230,232,234,236,237,239,241,242,243,245,246,247,248,249,250,251,
		252,253,253,254,254,255,255,255,256,256,256
	};
	auto sin256 = [&](int a) -> int {
		a %= 360;
		if (a < 0) a += 360;
		if (a <= 90) return (int)kSinQ[a];
		if (a <= 180) return (int)kSinQ[180 - a];
		if (a <= 270) return -(int)kSinQ[a - 180];
		return -(int)kSinQ[360 - a];
	};
	int s = sin256(deg);
	int c = sin256(deg + 90);

	// 4-point navigation dart in local coords (0 deg = pointing UP -Y), scaled by rad
	// Tip=(0,-1.0), RightWing=(+0.78,+0.82), TailNotch=(0,+0.38), LeftWing=(-0.78,+0.82)
	int lx[4] = { 0, (rad * 78) / 100, 0, -(rad * 78) / 100 };
	int ly[4] = { -rad, (rad * 82) / 100, (rad * 38) / 100, (rad * 82) / 100 };
	int vx[4], vy[4];
	for (int i = 0; i < 4; i++) {
		vx[i] = cx + ((lx[i] * c - ly[i] * s) >> 8);
		vy[i] = cy + ((lx[i] * s + ly[i] * c) >> 8);
	}

	int x0 = cx - rad - 1;
	int x1 = cx + rad + 2;
	if (x0 < 0) x0 = 0;
	if (x1 > (int)bufW) x1 = (int)bufW;

	// 2x2 supersampled anti-aliasing per pixel for razor-sharp edges at any rotation angle
	for (int py = yS; py < yE; py++) {
		uint32_t bandRow = (uint32_t)(py - (int)bandY) * bufW;
		for (int px = x0; px < x1; px++) {
			int hits = 0;
			for (int sy = 0; sy < 2; sy++) {
				for (int sx = 0; sx < 2; sx++) {
					int spx = px * 2 + sx;
					int spy = py * 2 + sy;
					auto edge2 = [&](int i0, int i1) -> int {
						return (spx - vx[i0] * 2) * (vy[i1] * 2 - vy[i0] * 2) -
							(spy - vy[i0] * 2) * (vx[i1] * 2 - vx[i0] * 2);
					};
					int a0 = edge2(0, 1), a1 = edge2(1, 2), a2 = edge2(2, 0);
					bool t1 = (a0 >= 0 && a1 >= 0 && a2 >= 0) || (a0 <= 0 && a1 <= 0 && a2 <= 0);
					int b0 = edge2(0, 2), b1 = edge2(2, 3), b2 = edge2(3, 0);
					bool t2 = (b0 >= 0 && b1 >= 0 && b2 >= 0) || (b0 <= 0 && b1 <= 0 && b2 <= 0);
					if (t1 || t2) hits++;
				}
			}
			if (hits > 0) {
				uint8_t a = (hits == 4) ? maxA : (uint8_t)((maxA * (uint32_t)hits) >> 2);
				BlendBandPxBuf(band, wBand, bandRow + (uint32_t)px, r, g, b, a);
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
				dst32[i] = (fg >> 24)
					? (g_hdrR[fg & 0xFFu] | g_hdrG[(fg >> 8) & 0xFFu] | g_hdrB[(fg >> 16) & 0xFFu])
					: PackHdrRgb((uint8_t)(fg & 0xFFu), (uint8_t)((fg >> 8) & 0xFFu), (uint8_t)((fg >> 16) & 0xFFu));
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
				dst32[j * 4 + dx] = hdr ? (g_hdrR[r] | g_hdrG[g] | g_hdrB[b])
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

namespace {
	constexpr uint32_t kShadowChunkBlocks = 128;
	constexpr uint32_t kMaxCornerBlocks   = 128;
	constexpr uint32_t kPromptChunkBlocks = 128;

	uint8_t  s_cornerShadow[kCornerR * kCornerR];
	uint8_t  s_shadowLinear[kShadowR];
	uint8_t  s_shadowStripCorner[kShadowR][kCornerR + kShadowR];
	uint32_t s_recip255[256];

	alignas(16) uint32_t s_workBlocks[kShadowChunkBlocks][32];
	uint32_t             s_workOffs[kShadowChunkBlocks];
	uint8_t              s_shadowAlphas[kShadowChunkBlocks][32];

	uint32_t             s_cornerBx[kMaxCornerBlocks];
	uint32_t             s_cornerBy[kMaxCornerBlocks];
	uint32_t             s_cornerIdx[kMaxCornerBlocks];

	inline void StreamLoadBlock(uint32_t* dst32, const uint8_t* srcPtr)
	{
		__m128i* d = (__m128i*)dst32;
		if (((uintptr_t)srcPtr & 15u) == 0u) {
			const __m128i* s = (const __m128i*)srcPtr;
			d[0] = _mm_stream_load_si128((__m128i*)(s + 0));
			d[1] = _mm_stream_load_si128((__m128i*)(s + 1));
			d[2] = _mm_stream_load_si128((__m128i*)(s + 2));
			d[3] = _mm_stream_load_si128((__m128i*)(s + 3));
			d[4] = _mm_stream_load_si128((__m128i*)(s + 4));
			d[5] = _mm_stream_load_si128((__m128i*)(s + 5));
			d[6] = _mm_stream_load_si128((__m128i*)(s + 6));
			d[7] = _mm_stream_load_si128((__m128i*)(s + 7));
		} else {
			const __m128i* s = (const __m128i*)srcPtr;
			for (int k = 0; k < 8; k++) d[k] = _mm_loadu_si128(s + k);
		}
	}

	inline void StreamStoreBlock(uint8_t* dstPtr, const uint32_t* src32)
	{
		const __m128i* s = (const __m128i*)src32;
		if (((uintptr_t)dstPtr & 15u) == 0u) {
			__m128i* d = (__m128i*)dstPtr;
			_mm_stream_si128(d + 0, _mm_load_si128(s + 0));
			_mm_stream_si128(d + 1, _mm_load_si128(s + 1));
			_mm_stream_si128(d + 2, _mm_load_si128(s + 2));
			_mm_stream_si128(d + 3, _mm_load_si128(s + 3));
			_mm_stream_si128(d + 4, _mm_load_si128(s + 4));
			_mm_stream_si128(d + 5, _mm_load_si128(s + 5));
			_mm_stream_si128(d + 6, _mm_load_si128(s + 6));
			_mm_stream_si128(d + 7, _mm_load_si128(s + 7));
		} else {
			__m128i* d = (__m128i*)dstPtr;
			for (int k = 0; k < 8; k++) _mm_storeu_si128(d + k, _mm_load_si128(s + k));
		}
	}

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

void BlendCornerBlockBuf(uint32_t* group, const uint32_t* cur,
	uint32_t bx, uint32_t by, uint32_t cardW, uint32_t cardH, uint32_t fade255, bool drawShadow)
{
	const uint32_t rimWhite = PackFbRgb(255, 255, 255);
	const uint32_t shadowDark = PackFbRgb(6, 5, 10);
	uint32_t x0 = bx * 4u, y0 = by * 8u;
	for (uint32_t j = 0; j < 8; j++) {
		uint32_t py = y0 + j;
		uint32_t cy = (py < kCornerR) ? py : (py >= cardH - kCornerR ? (cardH - 1u - py) : kCornerR);
		if (cy >= kCornerR) {
			if (fade255 < 255u) {
				for (uint32_t dx = 0; dx < 4; dx++) {
					uint32_t idx = j * 4u + dx;
					group[idx] = BlendFbPx(cur[idx], group[idx], (uint8_t)fade255);
				}
			}
			continue;
		}
		for (uint32_t dx = 0; dx < 4; dx++) {
			uint32_t px = x0 + dx;
			uint32_t cx = (px < kCornerR) ? px : (px >= cardW - kCornerR ? (cardW - 1u - px) : kCornerR);
			uint32_t idx = j * 4u + dx;
			if (cx >= kCornerR) {
				if (fade255 < 255u) group[idx] = BlendFbPx(cur[idx], group[idx], (uint8_t)fade255);
				continue;
			}
			uint8_t cov = g_cornerCov[cy * kCornerR + cx];
			uint32_t bg = cur[idx];
			if (drawShadow && cov < 255) {
				uint8_t sa = s_cornerShadow[cy * kCornerR + cx];
				if (sa && fade255 < 255u) sa = (uint8_t)Div255Round(sa * fade255);
				if (sa) bg = BlendFbPx(bg, shadowDark, sa);
			}
			if (cov == 0) {
				group[idx] = bg;
			} else {
				uint32_t card = group[idx];
				uint8_t rim = g_cornerRim[cy * kCornerR + cx];
				if (rim) card = BlendFbPx(card, rimWhite, rim);
				uint8_t effA = (fade255 < 255u) ? (uint8_t)Div255Round(cov * fade255) : cov;
				group[idx] = (effA < 255u) ? BlendFbPx(bg, card, effA) : card;
			}
		}
	}
}

void DrawBatchedCorners(uint64_t buffer, const uint32_t* fbCache, const uint32_t* tileOffs,
	uint32_t cols, uint32_t cardRows, uint32_t cardW, uint32_t cardH,
	bool canRead, uint32_t fade255, bool drawShadow)
{
	const uint32_t kCornerCols = (kCornerR + 3u) / 4u;
	const uint32_t kCornerRows = (kCornerR + 7u) / 8u;
	uint8_t* dst = (uint8_t*)buffer;

	uint32_t n = 0;
	for (uint32_t by = 0; by < cardRows; by++) {
		if (by >= kCornerRows && by + kCornerRows < cardRows) continue;
		for (uint32_t bx = 0; bx < cols; bx++) {
			if (bx >= kCornerCols && bx + kCornerCols < cols) continue;
			if (n >= kMaxCornerBlocks) break;
			uint32_t idx = by * cols + bx;
			s_cornerIdx[n] = idx;
			s_workOffs[n] = tileOffs[idx];
			s_cornerBx[n] = bx;
			s_cornerBy[n] = by;
			n++;
		}
	}
	if (n == 0) return;

	// Pass 1: Pure WC streaming read burst into shared L1 work buffer
	if (canRead) {
		for (uint32_t i = 0; i < n; i++) {
			StreamLoadBlock(s_workBlocks[i], dst + s_workOffs[i]);
		}
	}

	// Pass 2: Pure L1-cached corner blend in-place
	alignas(16) uint32_t tmp[32];
	for (uint32_t i = 0; i < n; i++) {
		memcpy(tmp, &fbCache[s_cornerIdx[i] * 32u], 128u);
		if (canRead) {
			BlendCornerBlockBuf(tmp, s_workBlocks[i],
				s_cornerBx[i], s_cornerBy[i], cardW, cardH, fade255, drawShadow);
		}
		memcpy(s_workBlocks[i], tmp, 128u);
	}

	// Pass 3: Pure WC streaming write burst
	for (uint32_t i = 0; i < n; i++) {
		StreamStoreBlock(dst + s_workOffs[i], s_workBlocks[i]);
	}
}

void DrawBatchedPrompts(uint64_t buffer, const uint32_t* fgCache, const uint32_t* tileOffs,
	const uint32_t* activeBlocks, uint32_t activeCount, bool canRead, uint32_t fade255)
{
	if (!activeCount || fade255 == 0) return;
	uint8_t* dst = (uint8_t*)buffer;
	const bool hdr = g_hdrMode;
	const uint32_t fallbackBg = PackFbRgb(24, 24, 32);

	for (uint32_t base = 0; base < activeCount; base += kPromptChunkBlocks) {
		uint32_t count = activeCount - base;
		if (count > kPromptChunkBlocks) count = kPromptChunkBlocks;

		// Pass 1: Pure WC streaming read burst
		if (canRead) {
			for (uint32_t k = 0; k < count; k++) {
				StreamLoadBlock(s_workBlocks[k], dst + tileOffs[activeBlocks[base + k]]);
			}
		} else {
			for (uint32_t k = 0; k < count; k++) {
				for (uint32_t i = 0; i < 32u; i++) s_workBlocks[k][i] = fallbackBg;
			}
		}

		// Pass 2: Pure L1-cached alpha composite (zero hardware divisions)
		for (uint32_t k = 0; k < count; k++) {
			const uint32_t* fg32 = &fgCache[activeBlocks[base + k] * 32u];
			uint32_t* dst32 = s_workBlocks[k];
			for (uint32_t i = 0; i < 32u; i++) {
				uint32_t fg = fg32[i];
				uint32_t w = fg >> 24;
				if (w == 255u) continue;
				uint32_t fgR = fg & 0xFFu;
				uint32_t fgG = (fg >> 8) & 0xFFu;
				uint32_t fgB = (fg >> 16) & 0xFFu;
				if (hdr) {
					uint32_t srcA = 255u - w;
					uint32_t mul = s_recip255[srcA];
					uint32_t ur = (fgR * mul + 2048u) >> 12; if (ur > 255u) ur = 255u;
					uint32_t ug = (fgG * mul + 2048u) >> 12; if (ug > 255u) ug = 255u;
					uint32_t ub = (fgB * mul + 2048u) >> 12; if (ub > 255u) ub = 255u;
					uint32_t fgFb = PackHdrRgb((uint8_t)ur, (uint8_t)ug, (uint8_t)ub);
					uint32_t effA = (fade255 < 255u) ? Div255Round(srcA * fade255) : srcA;
					dst32[i] = BlendFbPx(dst32[i], fgFb, (uint8_t)effA);
				} else {
					if (fade255 < 255u) {
						fgR = Div255Round(fgR * fade255);
						fgG = Div255Round(fgG * fade255);
						fgB = Div255Round(fgB * fade255);
						uint32_t a = Div255Round((255u - w) * fade255);
						w = 255u - a;
					}
					if (w == 0) {
						dst32[i] = fgR | (fgG << 8) | (fgB << 16) | 0xFF000000u;
					} else {
						uint32_t orig = dst32[i];
						uint32_t r = fgR + ((((orig & 0xFFu) * w) * 257u) >> 16);
						uint32_t g = fgG + (((((orig >> 8) & 0xFFu) * w) * 257u) >> 16);
						uint32_t b = fgB + (((((orig >> 16) & 0xFFu) * w) * 257u) >> 16);
						if (r > 255u) r = 255u;
						if (g > 255u) g = 255u;
						if (b > 255u) b = 255u;
						dst32[i] = r | (g << 8) | (b << 16) | 0xFF000000u;
					}
				}
			}
		}

		// Pass 3: Pure WC streaming write burst
		for (uint32_t k = 0; k < count; k++) {
			StreamStoreBlock(dst + tileOffs[activeBlocks[base + k]], s_workBlocks[k]);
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
	const uint32_t innerL = rx + kCornerR;
	const uint32_t innerR = rx + rw - kCornerR;
	const uint32_t innerT = ry + kCornerR;
	const uint32_t innerB = ry + rh - kCornerR;

	uint32_t n = 0;
	auto flushChunk = [&]() {
		if (n == 0) return;
		// Pass 1: Pure WC streaming read burst (16 KB, L1-resident)
		for (uint32_t i = 0; i < n; i++) {
			StreamLoadBlock(s_workBlocks[i], dst + s_workOffs[i]);
		}
		// Pass 2: Pure L1-cached shadow blend
		for (uint32_t i = 0; i < n; i++) {
			uint32_t* blk = s_workBlocks[i];
			const uint8_t* alphas = s_shadowAlphas[i];
			for (uint32_t idx = 0; idx < 32u; idx++) {
				uint8_t a = alphas[idx];
				if (a) blk[idx] = BlendFbPx(blk[idx], shadowDark, a);
			}
		}
		// Pass 3: Pure WC streaming write burst
		for (uint32_t i = 0; i < n; i++) {
			StreamStoreBlock(dst + s_workOffs[i], s_workBlocks[i]);
		}
		n = 0;
	};

	auto collectHStrip = [&](uint32_t yStart, uint32_t yEnd, bool isTop) {
		for (uint32_t y = yStart; y < yEnd; y += 8u) {
			for (uint32_t x = rx - pad; x < rx + rw + pad; x += 4u) {
				uint8_t* alphas = s_shadowAlphas[n];
				bool any = false;
				for (uint32_t j = 0; j < 8u; j++) {
					uint32_t py = y + j;
					uint32_t dOut = isTop ? (ry - 1u - py) : (py - (ry + rh));
					for (uint32_t dx = 0; dx < 4u; dx++) {
						uint32_t px = x + dx;
						uint8_t a;
						if (px < innerL) a = s_shadowStripCorner[dOut][innerL - 1u - px];
						else if (px >= innerR) a = s_shadowStripCorner[dOut][px - innerR];
						else a = s_shadowLinear[dOut];
						if (a && fade255 < 255u) a = (uint8_t)Div255Round(a * fade255);
						alphas[j * 4u + dx] = a;
						if (a) any = true;
					}
				}
				if (any) {
					s_workOffs[n] = (uint32_t)TiledOffset(x, y);
					n++;
					if (n == kShadowChunkBlocks) flushChunk();
				}
			}
		}
	};

	auto collectVStrip = [&](uint32_t xStart, uint32_t xEnd, bool isLeft) {
		for (uint32_t y = ry; y < ry + rh; y += 8u) {
			for (uint32_t x = xStart; x < xEnd; x += 4u) {
				uint8_t* alphas = s_shadowAlphas[n];
				bool any = false;
				for (uint32_t j = 0; j < 8u; j++) {
					uint32_t py = y + j;
					int dAlong = (py < innerT) ? (int)(innerT - 1u - py)
						: (py >= innerB ? (int)(py - innerB) : -1);
					for (uint32_t dx = 0; dx < 4u; dx++) {
						uint32_t px = x + dx;
						uint32_t dOut = isLeft ? (rx - 1u - px) : (px - (rx + rw));
						uint8_t a = (dAlong >= 0) ? s_shadowStripCorner[dOut][dAlong] : s_shadowLinear[dOut];
						if (a && fade255 < 255u) a = (uint8_t)Div255Round(a * fade255);
						alphas[j * 4u + dx] = a;
						if (a) any = true;
					}
				}
				if (any) {
					s_workOffs[n] = (uint32_t)TiledOffset(x, y);
					n++;
					if (n == kShadowChunkBlocks) flushChunk();
				}
			}
		}
	};

	collectHStrip(ry - pad, ry, true);
	collectHStrip(ry + rh, ry + rh + pad, false);
	collectVStrip(rx - pad, rx, true);
	collectVStrip(rx + rw, rx + rw + pad, false);
	flushChunk();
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

	// Precompute straight & corner outer drop-shadow LUTs (zero runtime Isqrt/div)
	for (uint32_t dOut = 0; dOut < kShadowR; dOut++) {
		int32_t dist8 = (int32_t)dOut * 8 + 4;
		if (dist8 < maxD8) {
			uint32_t u = (uint32_t)(maxD8 - dist8) * 255u / (uint32_t)maxD8;
			s_shadowLinear[dOut] = (uint8_t)((((u * u) / 255u) * 50u) / 255u);
		} else {
			s_shadowLinear[dOut] = 0u;
		}
		int32_t qOut8 = r + (int32_t)dOut * 8 + 4;
		for (uint32_t dAlong = 0; dAlong < kCornerR + kShadowR; dAlong++) {
			int32_t qAlong8 = (int32_t)dAlong * 8 + 4;
			int32_t cd8 = (int32_t)Isqrt32((uint32_t)(qAlong8 * qAlong8 + qOut8 * qOut8)) - r;
			if (cd8 >= 0 && cd8 < maxD8) {
				uint32_t u = (uint32_t)(maxD8 - cd8) * 255u / (uint32_t)maxD8;
				s_shadowStripCorner[dOut][dAlong] = (uint8_t)((((u * u) / 255u) * 50u) / 255u);
			} else {
				s_shadowStripCorner[dOut][dAlong] = 0u;
			}
		}
	}

	// Precompute 12-bit reciprocal table for fast division-free HDR unpremultiply
	s_recip255[0] = 0;
	for (uint32_t a = 1; a < 256u; a++) {
		s_recip255[a] = (255u * 4096u + (a >> 1)) / a;
	}
	RefreshHdrLut1D();
}

void RefreshHdrLut1D()
{
	for (uint32_t v = 0; v < 256u; v++) {
		uint32_t pq = HdrLut::kLin12ToPq10[HdrLut::kSrgb8ToLin12[v]];
		g_hdrR[v] = pq;
		g_hdrG[v] = pq << 10;
		g_hdrB[v] = (pq << 20) | g_hdrAlphaBits;
	}
}

} // namespace Detail
} // namespace Overlay
