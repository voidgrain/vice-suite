#include "overlay/OverlayInternal.h"
#include "game/Engine.h"
#include "core/VideoOut.h"
#include "core/Runtime.h"
#include "core/Log.h"
#include <video_out.h>
#include <atomic>
#include <emmintrin.h>
#include <string.h>

namespace Overlay {

namespace Detail {
	Snapshot g_snap = {};
	Snapshot g_nextSnap = {};
	ToastState g_toast = {};

	BlurState<kBlurW * kBlurH>             g_panelBlur = {};
	BlurState<kToastBlurW * kToastBlurH>   g_toastBlur = {};
	BlurState<kSpeedoBlurW * kSpeedoBlurH> g_speedoBlur = {};

	uint32_t g_tileOffs[kMaxBlockCount];
	uint32_t g_toastTileOffs[kToastBlocks];
	uint32_t g_toastStackedTileOffs[kToastBlocks];
	uint32_t g_speedoTileOffs[kSpeedoBlocks];
	uint32_t* g_fgCache = nullptr;
	uint32_t* g_toastCache = nullptr;
	uint32_t* g_speedoCache = nullptr;

	uint8_t g_cornerCov[kCornerR * kCornerR];
	uint8_t g_cornerRim[kCornerR * kCornerR];

	bool     g_cacheValid = false;
	bool     g_closing = false;
	uint64_t g_closeStartMs = 0;
	uint32_t g_sentinelPx[2] = {};
	uint32_t g_toastSentPx[2] = {};
	uint32_t g_toastSentY[2] = { kToastY, kToastY };
	uint32_t g_speedoSentPx[2] = {};
	uint64_t g_toastDrawSeq[2] = {};
	uint32_t g_toastDrawRev[2] = {};
	uint64_t g_speedoDrawSeq[2] = {};
	uint32_t g_toastCachedRev = 0;
	int      g_speedoCachedVal = -1;
	uint64_t g_openStartMs = 0;
	uint64_t g_panelFadeSeq[2] = {};

	uint64_t g_buffers[2] = {};
	bool     g_writable[2] = {};
	bool     g_readable[2] = {};
	bool     g_hdrMode = false;
	uint32_t g_hdrAlphaBits = 0xC0000000u;
}

using namespace Detail;

namespace {
	const uint64_t kKnownBuffers[2] = { 0x1055C20000ull, 0x1057C00000ull };
	const int32_t  kKnownHandle     = 1309671936;

	std::atomic<int32_t> s_handle{-1};
	uint32_t s_handleProbedLog = 0;
	int32_t  s_activeHandle = -1;
	bool     s_ready = false, s_failed = false, s_dcbSynced = false;
	bool     s_hdrProbedOnce = false;
	uint8_t  s_hdrMismatchStreak = 0;
	uint64_t s_lastHdrProbeMs = 0;
	uint64_t s_startMs = 0, s_lastDrawMs = 0, s_lastBlurMs = 0;
	uint64_t s_lastDcbSeq = 0, s_lastDcbFlipMs = 0;
	uint64_t s_lastToastBlurMs = 0, s_lastSpeedoBlurMs = 0;
	int64_t  s_lastFlip = -1;
	int      s_speedoAlpha = 0;
	uint64_t s_speedoAlphaMs = 0;

	void QueryProtection(uint64_t addr, bool* outWrite, bool* outRead)
	{
		SceKernelVirtualQueryInfo info;
		memset(&info, 0, sizeof(info));
		bool ok = sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) >= 0 && info.isCommitted &&
			(uint64_t)info.start <= addr && (uint64_t)info.end >= addr + kBufferBytes;
		*outWrite = ok && (info.protection & SCE_KERNEL_PROT_CPU_WRITE);
		*outRead  = ok && (info.protection & SCE_KERNEL_PROT_CPU_READ);
	}

	// Auto-detects SDR (RGBA8) vs HDR (A2B10G10R10 BT.2020 PQ)
	void ProbeHdrFormat(uint64_t nowMs)
	{
		uint64_t interval = s_hdrProbedOnce ? 2000u : 250u;
		if (s_lastHdrProbeMs != 0 && nowMs - s_lastHdrProbeMs < interval) return;
		s_lastHdrProbeMs = nowMs;

		uint64_t buf = 0;
		if (g_readable[0]) buf = g_buffers[0];
		else if (g_readable[1]) buf = g_buffers[1];
		if (!buf) return;

		int litCount = 0, sdrVotes = 0, hdrVotes = 0, a3Votes = 0, a0Votes = 0;
		for (uint32_t iy = 0; iy < 8; iy++) {
			uint32_t y = 192u + iy * 224u;
			for (uint32_t ix = 0; ix < 8; ix++) {
				uint32_t x = 256u + ix * 256u;
				uint32_t px = *(const volatile uint32_t*)(buf + TiledOffset(x, y));
				if (px == 0 || (px & 0x00FFFFFFu) == 0) continue;
				litCount++;
				uint32_t topByte = px >> 24;
				if (topByte == 0xFFu) {
					sdrVotes++;
				} else if (topByte != 0x00u) {
					hdrVotes++;
					uint32_t a2 = px >> 30;
					if (a2 == 3u) a3Votes++;
					else if (a2 == 0u) a0Votes++;
				}
			}
		}
		if (litCount < 6) return;

		bool wantHdr = (hdrVotes >= 4 && hdrVotes >= sdrVotes);
		uint32_t wantAlpha = (wantHdr && a0Votes > a3Votes) ? 0x00000000u : 0xC0000000u;
		bool changed = (!s_hdrProbedOnce) || (wantHdr != g_hdrMode) || (wantHdr && wantAlpha != g_hdrAlphaBits);
		if (!changed) {
			s_hdrMismatchStreak = 0;
			return;
		}
		if (s_hdrProbedOnce) {
			s_hdrMismatchStreak++;
			if (s_hdrMismatchStreak < 2) return;
		}
		s_hdrMismatchStreak = 0;
		s_hdrProbedOnce = true;

		g_hdrMode = wantHdr;
		g_hdrAlphaBits = wantAlpha;
		g_cacheValid = false;
		g_panelBlur.Reset();
		g_toastBlur.Reset();
		g_speedoBlur.Reset();
		g_toastCachedRev = 0;
		g_speedoCachedVal = -1;
		g_sentinelPx[0] = g_sentinelPx[1] = 0;
		g_toastSentPx[0] = g_toastSentPx[1] = 0;
		g_toastDrawSeq[0] = g_toastDrawSeq[1] = 0;
		g_speedoSentPx[0] = g_speedoSentPx[1] = 0;
		g_speedoDrawSeq[0] = g_speedoDrawSeq[1] = 0;
		Log("overlay: pixel format -> %s (lit=%d hdr=%d sdr=%d alpha=0x%08x)",
			g_hdrMode ? "HDR A2B10G10R10 PQ" : "SDR RGBA8",
			litCount, hdrVotes, sdrVotes, (unsigned)g_hdrAlphaBits);
	}

	void Setup()
	{
		bool any = false;
		for (int i = 0; i < 2; i++) {
			uint64_t a = VideoOut::BufferAddress(i);
			g_buffers[i] = a ? a : kKnownBuffers[i];
			QueryProtection(g_buffers[i], &g_writable[i], &g_readable[i]);
			any |= g_writable[i];
		}
		if (!any) {
			if (NowMs() - s_startMs >= 15000) {
				Log("overlay: no writable display buffer");
				s_failed = true;
			}
			return;
		}
		for (uint32_t by = 0; by < kMaxBlockRows; by++)
			for (uint32_t bx = 0; bx < kBlockCols; bx++)
				g_tileOffs[by * kBlockCols + bx] = (uint32_t)TiledOffset(kX + bx * 4u, kY + by * 8u);
		for (uint32_t by = 0; by < kToastRows; by++) {
			for (uint32_t bx = 0; bx < kToastCols; bx++) {
				g_toastTileOffs[by * kToastCols + bx] = (uint32_t)TiledOffset(kToastX + bx * 4u, kToastY + by * 8u);
				g_toastStackedTileOffs[by * kToastCols + bx] = (uint32_t)TiledOffset(kToastX + bx * 4u, kToastStackedY + by * 8u);
			}
		}
		for (uint32_t by = 0; by < kSpeedoRows; by++)
			for (uint32_t bx = 0; bx < kSpeedoCols; bx++)
				g_speedoTileOffs[by * kSpeedoCols + bx] = (uint32_t)TiledOffset(kSpeedoX + bx * 4u, kSpeedoY + by * 8u);

		InitCornerMasks();
		g_fgCache     = (uint32_t*)Runtime::AllocAnon((size_t)kW * kMaxH * 4u);
		g_toastCache  = (uint32_t*)Runtime::AllocAnon((size_t)kToastW * kToastH * 4u);
		g_speedoCache = (uint32_t*)Runtime::AllocAnon((size_t)kSpeedoW * kSpeedoH * 4u);

		SceVideoOutFlipStatus st;
		s_activeHandle = s_handle.load();
		if (s_activeHandle < 0 && sceVideoOutGetFlipStatus(kKnownHandle, &st) == 0) s_activeHandle = kKnownHandle;
		Log("overlay: buffers %llx %llx (rw=%d/%d), handle %d, cache=%p toast=%p",
			(unsigned long long)g_buffers[0], (unsigned long long)g_buffers[1],
			g_readable[0], g_readable[1], s_activeHandle, g_fgCache, g_toastCache);
		s_ready = true;
	}
}

void Start()
{
	s_startMs = NowMs();
}

void Poll()
{
	if (s_failed) return;
	if (!s_ready) {
		static uint64_t s_lastTryMs = 0;
		uint64_t nowTry = NowMs();
		if (nowTry - s_startMs < 150) return;
		if (s_lastTryMs != 0 && nowTry - s_lastTryMs < 500) return;
		s_lastTryMs = nowTry;
		Setup();
		if (!s_ready) return;
	}

	uint64_t now = NowMs();
	ProbeHdrFormat(now);
	bool toastLive = (g_toast.untilMs > 0 && now < g_toast.untilMs);
	if (!toastLive && g_toastBlur.captured) g_toastBlur.Reset();

	int speedoMode = PinStore::GetSpeedoMode();
	Engine::Status engSt = Engine::GetStatus();
	bool wantSpeedo = (speedoMode > 0 && engSt.inVeh);
	{
		uint64_t dt = (s_speedoAlphaMs > 0 && now > s_speedoAlphaMs) ? (now - s_speedoAlphaMs) : 16u;
		if (dt > 100u) dt = 100u;
		s_speedoAlphaMs = now;
		int step = (int)((dt * 255u) / 180u);
		if (step < 1) step = 1;
		if (wantSpeedo) {
			s_speedoAlpha += step;
			if (s_speedoAlpha > 255) s_speedoAlpha = 255;
		} else if (s_speedoAlpha > 0) {
			s_speedoAlpha -= step;
			if (s_speedoAlpha <= 0) {
				s_speedoAlpha = 0;
				g_speedoBlur.Reset();
			}
		}
	}
	bool speedoLive = (s_speedoAlpha > 0);
	int rawKmh = engSt.speedKmh < 0 ? 0 : (engSt.speedKmh > 999 ? 999 : engSt.speedKmh);
	int dispSpd = (speedoMode == 2) ? ((rawKmh * 621 + 500) / 1000) : rawKmh;
	if (dispSpd > 999) dispSpd = 999;

	if (g_closing && (now >= g_closeStartMs + kPanelFadeOutMs)) {
		g_closing = false;
		g_openStartMs = 0;
		g_panelBlur.Reset();
		g_cacheValid = false;
	}
	bool panelLive = g_snap.open || g_closing;

	if (!panelLive && !toastLive && !speedoLive) return;

	if (s_activeHandle < 0) s_activeHandle = s_handle.load();
	SceVideoOutFlipStatus st;
	if (s_activeHandle >= 0 && sceVideoOutGetFlipStatus(s_activeHandle, &st) == 0) {
		if ((int64_t)st.count == s_lastFlip) return;
		s_lastFlip = (int64_t)st.count;
		int cur = st.currentBuffer;
		if (cur >= 0 && cur < 2 && g_writable[cur]) {
			if (panelLive) DrawPanel(g_buffers[cur], cur, true, now, (uint64_t)st.count);
			if (toastLive) DrawToast(g_buffers[cur], cur, now, true, speedoLive);
			if (speedoLive) DrawSpeedo(g_buffers[cur], cur, now, (uint32_t)s_speedoAlpha, dispSpd, rawKmh, speedoMode, true);
			_mm_sfence();
		}
		return;
	}

	uint64_t fseq = VideoOut::FlipSeq();
	if (fseq != s_lastDcbSeq) s_lastDcbFlipMs = now;
	if (fseq == s_lastDcbSeq && now - s_lastDrawMs < 4) return;
	s_lastDrawMs = now;
	s_lastDcbSeq = fseq;

	int32_t nextBuf = VideoOut::FlipBuffer();
	int first = (nextBuf == 0 || nextBuf == 1) ? (1 - nextBuf) : 0;
	if (fseq != 0 && !s_dcbSynced && (nextBuf == 0 || nextBuf == 1)) {
		s_dcbSynced = true;
		Log("overlay: flip-synced via DcbSetFlip (next=%d)", (int)nextBuf);
	}

	bool backBufReadyForBlur = (!s_dcbSynced) || (now - s_lastDcbFlipMs >= 8);
	bool allowBlur       = (!g_panelBlur.captured)  || (now - s_lastBlurMs >= 24);
	bool allowToastBlur  = (!g_toastBlur.captured)  || (now - s_lastToastBlurMs >= 24);
	bool allowSpeedoBlur = (!g_speedoBlur.captured) || (now - s_lastSpeedoBlurMs >= 24);
	for (int k = 0; k < 2; k++) {
		int idx = (k == 0) ? first : (1 - first);
		if (!g_writable[idx]) continue;
		bool bufBlurOk = (k == 0) || backBufReadyForBlur;
		bool canBlurHere = allowBlur && (bufBlurOk || !g_panelBlur.captured);
		if (panelLive) {
			if (DrawPanel(g_buffers[idx], idx, canBlurHere, now, fseq)) {
				s_lastBlurMs = now;
				allowBlur = false;
			}
		}
		if (toastLive && (fseq != g_toastDrawSeq[idx] || g_toast.rev != g_toastDrawRev[idx])) {
			bool canToastBlurHere = allowToastBlur && (bufBlurOk || !g_toastBlur.captured);
			if (DrawToast(g_buffers[idx], idx, now, canToastBlurHere, speedoLive)) {
				s_lastToastBlurMs = now;
				allowToastBlur = false;
			}
			g_toastDrawSeq[idx] = fseq;
			g_toastDrawRev[idx] = g_toast.rev;
		}
		if (speedoLive && fseq != g_speedoDrawSeq[idx]) {
			bool canSpeedoBlurHere = allowSpeedoBlur && (bufBlurOk || !g_speedoBlur.captured);
			if (DrawSpeedo(g_buffers[idx], idx, now, (uint32_t)s_speedoAlpha, dispSpd, rawKmh, speedoMode, canSpeedoBlurHere)) {
				s_lastSpeedoBlurMs = now;
				allowSpeedoBlur = false;
			}
			g_speedoDrawSeq[idx] = fseq;
		}
	}
	_mm_sfence();
}

void SetVideoHandle(int32_t handle)
{
	if (handle < 0 || s_handle.load() >= 0) return;
	SceVideoOutFlipStatus st;
	memset(&st, 0, sizeof(st));
	int32_t rc = sceVideoOutGetFlipStatus(handle, &st);
	if (__atomic_exchange_n(&s_handleProbedLog, 1u, __ATOMIC_ACQ_REL) == 0u) {
		Log("overlay: video handle probe %d (0x%x) -> rc=0x%x curBuf=%d count=%llu",
			handle, (unsigned)handle, (unsigned)rc, st.currentBuffer, (unsigned long long)st.count);
	}
	if (rc != 0) return;
	s_handle.store(handle);
}

} // namespace Overlay
