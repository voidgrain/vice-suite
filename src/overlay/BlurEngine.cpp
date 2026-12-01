#include "overlay/OverlayInternal.h"

namespace Overlay {
namespace Detail {

namespace {
	// Separable 5-tap Gaussian [1, 4, 6, 4, 1] / 16
	void GaussBlurGrid5(const uint32_t* src, uint32_t* tmp, uint32_t* dst, int bw, int bh)
	{
		auto clampIdx = [](int v, int hi) -> int {
			return v < 0 ? 0 : (v >= hi ? hi - 1 : v);
		};
		for (int gy = 0; gy < bh; gy++) {
			const uint32_t* row = &src[gy * bw];
			uint32_t* outRow = &tmp[gy * bw];
			for (int gx = 0; gx < bw; gx++) {
				uint32_t c0 = row[clampIdx(gx - 2, bw)];
				uint32_t c1 = row[clampIdx(gx - 1, bw)];
				uint32_t c2 = row[gx];
				uint32_t c3 = row[clampIdx(gx + 1, bw)];
				uint32_t c4 = row[clampIdx(gx + 2, bw)];
				uint32_t r = ((c0 & 0xFFu) + ((c1 & 0xFFu) << 2) + (c2 & 0xFFu) * 6u + ((c3 & 0xFFu) << 2) + (c4 & 0xFFu) + 8u) >> 4;
				uint32_t g = (((c0 >> 8) & 0xFFu) + (((c1 >> 8) & 0xFFu) << 2) + ((c2 >> 8) & 0xFFu) * 6u + (((c3 >> 8) & 0xFFu) << 2) + ((c4 >> 8) & 0xFFu) + 8u) >> 4;
				uint32_t b = (((c0 >> 16) & 0xFFu) + (((c1 >> 16) & 0xFFu) << 2) + ((c2 >> 16) & 0xFFu) * 6u + (((c3 >> 16) & 0xFFu) << 2) + ((c4 >> 16) & 0xFFu) + 8u) >> 4;
				outRow[gx] = PackRgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
			}
		}
		for (int gy = 0; gy < bh; gy++) {
			const uint32_t* r0 = &tmp[clampIdx(gy - 2, bh) * bw];
			const uint32_t* r1 = &tmp[clampIdx(gy - 1, bh) * bw];
			const uint32_t* r2 = &tmp[gy * bw];
			const uint32_t* r3 = &tmp[clampIdx(gy + 1, bh) * bw];
			const uint32_t* r4 = &tmp[clampIdx(gy + 2, bh) * bw];
			uint32_t* outRow = &dst[gy * bw];
			for (int gx = 0; gx < bw; gx++) {
				uint32_t c0 = r0[gx], c1 = r1[gx], c2 = r2[gx], c3 = r3[gx], c4 = r4[gx];
				uint32_t r = ((c0 & 0xFFu) + ((c1 & 0xFFu) << 2) + (c2 & 0xFFu) * 6u + ((c3 & 0xFFu) << 2) + (c4 & 0xFFu) + 8u) >> 4;
				uint32_t g = (((c0 >> 8) & 0xFFu) + (((c1 >> 8) & 0xFFu) << 2) + ((c2 >> 8) & 0xFFu) * 6u + (((c3 >> 8) & 0xFFu) << 2) + ((c4 >> 8) & 0xFFu) + 8u) >> 4;
				uint32_t b = (((c0 >> 16) & 0xFFu) + (((c1 >> 16) & 0xFFu) << 2) + ((c2 >> 16) & 0xFFu) * 6u + (((c3 >> 16) & 0xFFu) << 2) + ((c4 >> 16) & 0xFFu) + 8u) >> 4;
				outRow[gx] = PackRgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
			}
		}
	}

	inline uint16_t StepFixed88(uint16_t cur88, uint8_t target8, int alpha256, int maxStep88)
	{
		int tgt88 = (int)target8 << 8;
		int diff = tgt88 - (int)cur88;
		if (diff == 0) return cur88;
		int step = (diff * alpha256) >> 8;
		if (step == 0) step = (diff > 0) ? 16 : -16;
		if (step > maxStep88) step = maxStep88;
		else if (step < -maxStep88) step = -maxStep88;
		if ((diff > 0 && step > diff) || (diff < 0 && step < diff)) step = diff;
		int next = (int)cur88 + step;
		if (next < 0) next = 0;
		else if (next > (255 << 8)) next = (255 << 8);
		return (uint16_t)next;
	}

	inline uint32_t AvgRgb2(uint32_t a, uint32_t b)
	{
		uint32_t r = ((a & 0xFFu) + (b & 0xFFu) + 1u) >> 1;
		uint32_t g = (((a >> 8) & 0xFFu) + ((b >> 8) & 0xFFu) + 1u) >> 1;
		uint32_t bl = (((a >> 16) & 0xFFu) + ((b >> 16) & 0xFFu) + 1u) >> 1;
		return PackRgb((uint8_t)r, (uint8_t)g, (uint8_t)bl);
	}

	template <int kCells>
	bool CaptureSmoothBgState(uint64_t buffer, uint32_t rx, uint32_t ry, uint32_t rw, int maxY,
		BlurState<kCells>& st, int bw, int bh, uint64_t nowMs)
	{
		// Coarse 128x128 (2-cell stride) 3-tap median-of-3 sampling:
		// Drops both single bright outliers (headlights) and dark outliers (poles/bars)
		// while cutting WC framebuffer reads by >5x (~240 reads for the whole 4K panel = <0.15 ms!).
		static const int kTaps3[3][2] = { { 20, 22 }, { 64, 68 }, { 108, 102 } };

		int lastEvenX = ((bw - 1) & ~1);
		int lastEvenY = ((bh - 1) & ~1);

		for (int gy = 0; gy < bh; gy += 2) {
			for (int gx = 0; gx < bw; gx += 2) {
				uint32_t tr[3], tg[3], tb[3], tl[3];
				for (int t = 0; t < 3; t++) {
					int sx = gx * (int)kBlurStep + kTaps3[t][0];
					int sy = gy * (int)kBlurStep + kTaps3[t][1];
					if (sx < 8) sx = 8; else if (sx > (int)rw - 8) sx = (int)rw - 8;
					if (sy < 8) sy = 8; else if (sy > maxY) sy = maxY;
					uint32_t c = *(const volatile uint32_t*)(buffer + TiledOffset(rx + (uint32_t)sx, ry + (uint32_t)sy));
					uint32_t cr, cg, cb;
					UnpackFbRgb(c, &cr, &cg, &cb);
					tr[t] = cr; tg[t] = cg; tb[t] = cb;
					tl[t] = cr * 77u + cg * 150u + cb * 29u;
				}
				// Median of 3 by luminance
				int mid = 1;
				if ((tl[0] >= tl[1] && tl[0] <= tl[2]) || (tl[0] <= tl[1] && tl[0] >= tl[2])) mid = 0;
				else if ((tl[2] >= tl[0] && tl[2] <= tl[1]) || (tl[2] <= tl[0] && tl[2] >= tl[1])) mid = 2;
				uint32_t mr = tr[mid], mg = tg[mid], mb = tb[mid];

				// Soft highlight knee above 170 -> smoothly compresses bright HDR sky/sun into [170..208]
				if (mr > 170u) mr = 170u + (((mr - 170u) * 115u) >> 8);
				if (mg > 170u) mg = 170u + (((mg - 170u) * 115u) >> 8);
				if (mb > 170u) mb = 170u + (((mb - 170u) * 115u) >> 8);
				// Frosted glass diffusion (55% desaturation toward luma)
				uint32_t luma = (mr * 77u + mg * 150u + mb * 29u) >> 8;
				mr = (mr * 115u + luma * 141u + 128u) >> 8;
				mg = (mg * 115u + luma * 141u + 128u) >> 8;
				mb = (mb * 115u + luma * 141u + 128u) >> 8;
				st.spatial[gy * bw + gx] = PackRgb((uint8_t)mr, (uint8_t)mg, (uint8_t)mb);
			}
			// Interpolate odd columns on this even row
			for (int gx = 1; gx < bw; gx += 2) {
				uint32_t leftC = st.spatial[gy * bw + (gx - 1)];
				uint32_t rightC = (gx + 1 < bw) ? st.spatial[gy * bw + (gx + 1)] : st.spatial[gy * bw + lastEvenX];
				st.spatial[gy * bw + gx] = AvgRgb2(leftC, rightC);
			}
		}
		// Interpolate odd rows between even rows
		for (int gy = 1; gy < bh; gy += 2) {
			int botY = (gy + 1 < bh) ? (gy + 1) : lastEvenY;
			for (int gx = 0; gx < bw; gx++) {
				st.spatial[gy * bw + gx] = AvgRgb2(st.spatial[(gy - 1) * bw + gx], st.spatial[botY * bw + gx]);
			}
		}

		GaussBlurGrid5(st.spatial, st.tmp, st.spatial, bw, bh);
		GaussBlurGrid5(st.spatial, st.tmp, st.spatial, bw, bh);

		const int total = bw * bh;
		uint32_t sumLuma = 0;
		int nearBlack = 0;
		for (int i = 0; i < total; i++) {
			uint32_t c = st.spatial[i];
			uint32_t l = ((c & 0xFFu) * 77u + ((c >> 8) & 0xFFu) * 150u + ((c >> 16) & 0xFFu) * 29u) >> 8;
			sumLuma += l;
			if (l <= 2u) nearBlack++;
		}
		uint32_t candLuma = sumLuma / (uint32_t)total;

		if (!st.captured) {
			if (nearBlack == total && st.pendingBlackCount < 2) {
				st.pendingBlackCount++;
				return false;
			}
			for (int i = 0; i < total; i++) {
				uint32_t c = st.spatial[i];
				st.accumR[i] = (uint16_t)((c & 0xFFu) << 8);
				st.accumG[i] = (uint16_t)(((c >> 8) & 0xFFu) << 8);
				st.accumB[i] = (uint16_t)(((c >> 16) & 0xFFu) << 8);
				st.out[i] = c;
			}
			st.captured = true;
			st.avgLuma = candLuma;
			st.prevCandLuma = candLuma;
			st.hasPrevCand = true;
			st.pendingBlackCount = 0;
			st.stableFrames = 1;
			st.lastCaptureMs = nowMs;
			return true;
		}

		// 1. Mid-clear black-frame or full-white flash rejection (requires 2 consecutive frames)
		// Note: post-knee max channel value is 208, so >= 196 catches sudden near-white flashes.
		bool looksBlackClear = (st.avgLuma >= 14u) && (candLuma <= 4u || nearBlack * 100 >= total * 80);
		bool looksWhiteFlash = (st.avgLuma <= 145u) && (candLuma >= 196u);
		if (looksBlackClear || looksWhiteFlash) {
			if (st.pendingBlackCount < 2) {
				st.pendingBlackCount++;
				st.prevCandLuma = candLuma;
				st.hasPrevCand = true;
				return false;
			}
		} else {
			st.pendingBlackCount = 0;
		}

		// 2. 1-frame spike confirmation: wait 1 frame before accepting an abrupt global jump
		int lumaDelta = (int)candLuma - (int)st.avgLuma;
		if (lumaDelta < 0) lumaDelta = -lumaDelta;
		if (st.stableFrames >= 2 && lumaDelta >= 26) {
			int prevDiff = st.hasPrevCand ? ((int)candLuma - (int)st.prevCandLuma) : 999;
			if (prevDiff < 0) prevDiff = -prevDiff;
			if (prevDiff > 16) {
				st.prevCandLuma = candLuma;
				st.hasPrevCand = true;
				return false;
			}
		}
		st.prevCandLuma = candLuma;
		st.hasPrevCand = true;
		if (st.stableFrames < 255) st.stableFrames++;

		// 3. Time-scaled 8.8 fixed-point EMA + tight slew-rate limiter (<= ~8 RGB per 100ms update)
		uint64_t dt = (st.lastCaptureMs > 0 && nowMs > st.lastCaptureMs) ? (nowMs - st.lastCaptureMs) : 100u;
		if (dt < 16u) dt = 16u;
		if (dt > 120u) dt = 120u;
		st.lastCaptureMs = nowMs;

		int alpha256 = (int)((dt * 256u) / (dt + 320u));
		if (alpha256 < 10) alpha256 = 10;
		if (alpha256 > 76) alpha256 = 76;
		int maxStep88 = (int)(dt * 24u);
		if (maxStep88 < 512) maxStep88 = 512;
		if (maxStep88 > 2048) maxStep88 = 2048;

		uint32_t outLumaSum = 0;
		for (int i = 0; i < total; i++) {
			uint32_t n = st.spatial[i];
			uint16_t nr = StepFixed88(st.accumR[i], (uint8_t)(n & 0xFFu), alpha256, maxStep88);
			uint16_t ng = StepFixed88(st.accumG[i], (uint8_t)((n >> 8) & 0xFFu), alpha256, maxStep88);
			uint16_t nb = StepFixed88(st.accumB[i], (uint8_t)((n >> 16) & 0xFFu), alpha256, maxStep88);
			st.accumR[i] = nr;
			st.accumG[i] = ng;
			st.accumB[i] = nb;
			uint8_t r8 = (uint8_t)((nr + 128u) >> 8);
			uint8_t g8 = (uint8_t)((ng + 128u) >> 8);
			uint8_t b8 = (uint8_t)((nb + 128u) >> 8);
			st.out[i] = PackRgb(r8, g8, b8);
			outLumaSum += (r8 * 77u + g8 * 150u + b8 * 29u) >> 8;
		}
		st.avgLuma = outLumaSum / (uint32_t)total;
		return true;
	}

	int CountSentinelsAt(uint64_t buffer, uint32_t rx, uint32_t ry,
		const uint32_t* sx, const uint32_t* sy, int count, uint32_t expect)
	{
		if (!expect) return 0;
		int hits = 0;
		for (int i = 0; i < count; i++) {
			uint32_t px = *(const volatile uint32_t*)(buffer + TiledOffset(rx + sx[i], ry + sy[i]));
			if (px == expect) hits++;
		}
		return hits;
	}
}

bool CaptureSmoothBg(uint64_t buffer, uint64_t nowMs, uint32_t /*cardH*/)
{
	// Always sample full kMaxCardH so switching between short/tall tabs never shifts blur luma
	return CaptureSmoothBgState(buffer, kX, kY, kW, (int)kMaxCardH - 8,
		g_panelBlur, kBlurW, kBlurH, nowMs);
}

bool CaptureQuickGpsBg(uint64_t buffer, uint64_t nowMs)
{
	return CaptureSmoothBgState(buffer, kQgpsX, kQgpsY, kQgpsW, (int)kQgpsCardH - 8,
		g_panelBlur, kQgpsBlurW, kQgpsBlurH, nowMs);
}

bool CaptureCapBg(uint64_t buffer, uint64_t nowMs)
{
	return CaptureSmoothBgState(buffer, kCapX, kCapY, kCapW, (int)kCapH - 8,
		g_panelBlur, kCapBlurW, kCapBlurH, nowMs);
}

bool CaptureToastBg(uint64_t buffer, uint64_t nowMs, uint32_t toastY)
{
	return CaptureSmoothBgState(buffer, kToastX, toastY, kToastW, (int)kToastH - 8,
		g_toastBlur, kToastBlurW, kToastBlurH, nowMs);
}

bool CaptureSpeedoBg(uint64_t buffer, uint64_t nowMs)
{
	return CaptureSmoothBgState(buffer, kSpeedoX, kSpeedoY, kSpeedoW, (int)kSpeedoH - 8,
		g_speedoBlur, kSpeedoBlurW, kSpeedoBlurH, nowMs);
}

int CountPanelSentinels(uint64_t buffer, uint32_t expect, uint32_t botY)
{
	uint32_t sy[6] = { kSentTopY, kSentTopY, kSentMidY, kSentMidY, botY, botY };
	return CountSentinelsAt(buffer, kX, kY, kSentX, sy, 6, expect);
}

int CountQuickGpsSentinels(uint64_t buffer, uint32_t expect)
{
	return CountSentinelsAt(buffer, kQgpsX, kQgpsY, kQgpsSentX, kQgpsSentY, 4, expect);
}

int CountCapSentinels(uint64_t buffer, uint32_t expect)
{
	return CountSentinelsAt(buffer, kCapX, kCapY, kQgpsSentX, kCapSentY, 4, expect);
}

int CountToastSentinels(uint64_t buffer, uint32_t expect, uint32_t toastY)
{
	return CountSentinelsAt(buffer, kToastX, toastY, kToastSentX, kToastSentY, 4, expect);
}

int CountSpeedoSentinels(uint64_t buffer, uint32_t expect)
{
	return CountSentinelsAt(buffer, kSpeedoX, kSpeedoY, kSpeedoSentX, kSpeedoSentY, 4, expect);
}

} // namespace Detail
} // namespace Overlay
