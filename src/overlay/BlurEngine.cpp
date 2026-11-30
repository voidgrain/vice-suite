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

	template <int kCells>
	bool CaptureSmoothBgState(uint64_t buffer, uint32_t rx, uint32_t ry, uint32_t rw, int maxY,
		BlurState<kCells>& st, int bw, int bh, uint64_t nowMs)
	{
		// 9-tap jittered 3x3 sampling grid across each 64x64 cell
		static const int kTaps9[9][2] = {
			{ 10,  8 }, { 32, 14 }, { 54, 10 },
			{ 14, 32 }, { 30, 34 }, { 52, 30 },
			{  8, 52 }, { 34, 54 }, { 54, 50 }
		};

		for (int gy = 0; gy < bh; gy++) {
			for (int gx = 0; gx < bw; gx++) {
				uint32_t sumR = 0, sumG = 0, sumB = 0;
				uint32_t minL = 0xFFFFFFFFu, maxL = 0;
				uint32_t minR = 0, minG = 0, minB = 0;
				uint32_t maxR = 0, maxG = 0, maxB = 0;
				for (int t = 0; t < 9; t++) {
					int sx = gx * (int)kBlurStep + kTaps9[t][0];
					int sy = gy * (int)kBlurStep + kTaps9[t][1];
					if (sx < 8) sx = 8; else if (sx > (int)rw - 8) sx = (int)rw - 8;
					if (sy < 8) sy = 8; else if (sy > maxY) sy = maxY;
					uint32_t c = *(const volatile uint32_t*)(buffer + TiledOffset(rx + (uint32_t)sx, ry + (uint32_t)sy));
					uint32_t cr, cg, cb;
					UnpackFbRgb(c, &cr, &cg, &cb);
					uint32_t l = cr * 77u + cg * 150u + cb * 29u;
					sumR += cr; sumG += cg; sumB += cb;
					if (l < minL) { minL = l; minR = cr; minG = cg; minB = cb; }
					if (l >= maxL) { maxL = l; maxR = cr; maxG = cg; maxB = cb; }
				}
				// 7-of-9 trimmed mean: drop single brightest & darkest tap to suppress specular spikes
				uint32_t remR = (sumR > minR + maxR) ? (sumR - minR - maxR) : 0u;
				uint32_t remG = (sumG > minG + maxG) ? (sumG - minG - maxG) : 0u;
				uint32_t remB = (sumB > minB + maxB) ? (sumB - minB - maxB) : 0u;
				uint32_t mr = (remR + 3u) / 7u;
				uint32_t mg = (remG + 3u) / 7u;
				uint32_t mb = (remB + 3u) / 7u;
				// Soft highlight knee above 175 -> smoothly compresses bright HDR sky/sun into [175..215]
				if (mr > 175u) mr = 175u + ((mr - 175u) >> 1);
				if (mg > 175u) mg = 175u + ((mg - 175u) >> 1);
				if (mb > 175u) mb = 175u + ((mb - 175u) >> 1);
				// Frosted glass diffusion (55% desaturation toward luma)
				uint32_t luma = (mr * 77u + mg * 150u + mb * 29u) >> 8;
				mr = (mr * 115u + luma * 141u + 128u) >> 8;
				mg = (mg * 115u + luma * 141u + 128u) >> 8;
				mb = (mb * 115u + luma * 141u + 128u) >> 8;
				st.spatial[gy * bw + gx] = PackRgb((uint8_t)mr, (uint8_t)mg, (uint8_t)mb);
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

		// 1. Mid-clear black-frame rejection (requires 2 consecutive dark frames)
		bool looksBlackClear = (st.avgLuma >= 16u) && (candLuma <= 3u || nearBlack * 100 >= total * 85);
		if (looksBlackClear) {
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
		if (st.stableFrames >= 2 && lumaDelta >= 34) {
			int prevDiff = st.hasPrevCand ? ((int)candLuma - (int)st.prevCandLuma) : 999;
			if (prevDiff < 0) prevDiff = -prevDiff;
			if (prevDiff > 20) {
				st.prevCandLuma = candLuma;
				st.hasPrevCand = true;
				return false;
			}
		}
		st.prevCandLuma = candLuma;
		st.hasPrevCand = true;
		if (st.stableFrames < 255) st.stableFrames++;

		// 3. Time-scaled 8.8 fixed-point EMA + slew-rate limiter (<= 10 RGB/frame)
		uint64_t dt = (st.lastCaptureMs > 0 && nowMs > st.lastCaptureMs) ? (nowMs - st.lastCaptureMs) : 33u;
		if (dt < 16u) dt = 16u;
		if (dt > 50u) dt = 50u;
		st.lastCaptureMs = nowMs;

		int alpha256 = (int)((dt * 256u) / (dt + 240u));
		if (alpha256 < 12) alpha256 = 12;
		if (alpha256 > 64) alpha256 = 64;
		int maxStep88 = (int)(dt * 72u);
		if (maxStep88 < 1024) maxStep88 = 1024;
		if (maxStep88 > 2560) maxStep88 = 2560;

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

	bool BufferHasSentinelAt(uint64_t buffer, uint32_t rx, uint32_t ry,
		const uint32_t* sx, const uint32_t* sy, uint32_t expect)
	{
		if (!expect) return false;
		for (int i = 0; i < 4; i++) {
			uint32_t px = *(const volatile uint32_t*)(buffer + TiledOffset(rx + sx[i], ry + sy[i]));
			if (px != expect) return false;
		}
		return true;
	}
}

bool CaptureSmoothBg(uint64_t buffer, uint64_t nowMs)
{
	return CaptureSmoothBgState(buffer, kX, kY, kW, (int)kMaxCardH - 8,
		g_panelBlur, kBlurW, kBlurH, nowMs);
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

bool BufferHasSentinel(uint64_t buffer, uint32_t expect)
{
	return BufferHasSentinelAt(buffer, kX, kY, kSentX, kSentY, expect);
}

bool BufferHasToastSentinel(uint64_t buffer, uint32_t expect, uint32_t toastY)
{
	return BufferHasSentinelAt(buffer, kToastX, toastY, kToastSentX, kToastSentY, expect);
}

bool BufferHasSpeedoSentinel(uint64_t buffer, uint32_t expect)
{
	return BufferHasSentinelAt(buffer, kSpeedoX, kSpeedoY, kSpeedoSentX, kSpeedoSentY, expect);
}

} // namespace Detail
} // namespace Overlay
