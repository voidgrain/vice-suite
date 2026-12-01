#include "overlay/OverlayInternal.h"
#include "game/Engine.h"
#include "game/Offsets.h"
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
	uint32_t g_qgpsTileOffs[kQgpsMaxBlocks];
	uint32_t g_toastTileOffs[kToastBlocks];
	uint32_t g_toastStackedTileOffs[kToastBlocks];
	uint32_t g_speedoTileOffs[kSpeedoBlocks];
	uint32_t* g_fgCache = nullptr;
	uint32_t* g_toastCache = nullptr;
	uint32_t* g_speedoCache = nullptr;

	QuickGps::View g_qgps = {};
	bool     g_qgpsCacheValid = false;
	bool     g_qgpsClosing = false;
	uint64_t g_qgpsOpenStartMs = 0;
	uint64_t g_qgpsCloseStartMs = 0;
	uint32_t g_qgpsSentPx[kMaxDispBufs] = {};
	uint32_t g_qgpsSentBotY[kMaxDispBufs] = {};
	uint64_t g_qgpsFadeSeq[kMaxDispBufs] = {};

	uint8_t g_cornerCov[kCornerR * kCornerR];
	uint8_t g_cornerRim[kCornerR * kCornerR];
	uint32_t g_hdrR[256] = {};
	uint32_t g_hdrG[256] = {};
	uint32_t g_hdrB[256] = {};

	bool     g_cacheValid = false;
	bool     g_toastCacheValid = false;
	bool     g_speedoCacheValid = false;
	bool     g_closing = false;
	uint64_t g_closeStartMs = 0;
	uint32_t g_sentinelPx[kMaxDispBufs] = {};
	uint32_t g_sentBotY[kMaxDispBufs] = {};
	uint32_t g_toastSentPx[kMaxDispBufs] = {};
	uint32_t g_toastSentY[kMaxDispBufs] = {};
	uint32_t g_speedoSentPx[kMaxDispBufs] = {};
	uint64_t g_toastDrawSeq[kMaxDispBufs] = {};
	uint32_t g_toastDrawRev[kMaxDispBufs] = {};
	uint64_t g_speedoDrawSeq[kMaxDispBufs] = {};
	uint32_t g_toastCachedRev = 0;
	int      g_speedoCachedVal = -1;
	uint64_t g_openStartMs = 0;
	uint64_t g_panelFadeSeq[kMaxDispBufs] = {};

	uint64_t g_buffers[kMaxDispBufs] = {};
	bool     g_writable[kMaxDispBufs] = {};
	bool     g_readable[kMaxDispBufs] = {};
	int      g_bufCount = 0;
	bool     g_hdrMode = false;
	uint32_t g_hdrAlphaBits = 0xC0000000u;
}

using namespace Detail;

namespace {
	std::atomic<int32_t> s_handle{-1};
	uint32_t s_handleProbedLog = 0;
	int32_t  s_activeHandle = -1;
	uint32_t s_lastBufGen = 0;
	uint64_t s_lastBufCheckMs = 0;
	uint64_t s_lastHandleRetryMs = 0;
	bool     s_ready = false, s_failed = false, s_dcbSynced = false, s_hwFlipSynced = false;
	bool     s_hdrProbedOnce = false;
	uint8_t  s_hdrMismatchStreak = 0;
	uint64_t s_lastHdrProbeMs = 0;
	uint64_t s_startMs = 0, s_lastBlurMs = 0;
	uint64_t s_lastToastBlurMs = 0, s_lastSpeedoBlurMs = 0;
	uint64_t s_toastHiddenSinceMs = 0, s_panelHiddenSinceMs = 0;
	int64_t  s_lastFlip = -1;
	uint64_t s_lastFlipMs = 0;
	uint64_t s_lastVblankUs = 0;
	uint64_t s_flipPeriodUs = 33333u;
	bool     s_overlayActive = false;
	uint32_t s_lastFlipPanelRev = 0, s_lastFlipCardH = 0, s_lastFlipToastRev = 0, s_lastFlipQgpsRev = 0, s_lastFlipQgpsCardH = 0;
	uint64_t s_preDrawnFlip = 0;
	bool     s_prePanel = false, s_preQgps = false, s_preToast = false, s_preSpeedo = false;
	uint32_t s_lastBackPanelRev = 0, s_lastBackCardH = 0, s_lastBackToastRev = 0, s_lastBackQgpsRev = 0, s_lastBackQgpsCardH = 0;
	int      s_fgOwner = 0; // 0=none, 1=panel, 2=qgps
	uint32_t s_panelDiagCount = 0, s_panelDiagPreHits = 0;
	uint32_t s_panelDiagGcQMask = 0, s_panelDiagPendMask = 0;
	uint32_t s_panelDiagRebCnt = 0;
	uint64_t s_panelDiagWakeSum = 0;
	DrawStats s_panelDiagStats = {};
	int      s_speedoAlpha = 0;
	uint64_t s_speedoAlphaMs = 0;

	bool ReadableGlobal(uint64_t addr, size_t len)
	{
		if (addr < 0x100000ull) return false;
		SceKernelVirtualQueryInfo info;
		memset(&info, 0, sizeof(info));
		return sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) >= 0 &&
			(info.isCommitted || info.isDirectMemory || info.isMapped) &&
			(info.protection & SCE_KERNEL_PROT_CPU_READ) &&
			(uint64_t)info.start <= addr && (uint64_t)info.end >= addr + len;
	}

	void QueryProtection(uint64_t addr, bool* outWrite, bool* outRead)
	{
		*outWrite = false;
		*outRead = false;
		if (addr < 0x100000ull) return;
		SceKernelVirtualQueryInfo info;
		memset(&info, 0, sizeof(info));
		bool ok = sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) >= 0 &&
			(info.isCommitted || info.isDirectMemory || info.isMapped) &&
			(uint64_t)info.start <= addr && (uint64_t)info.end >= addr + kBufferBytes;
		*outWrite = ok && (info.protection & SCE_KERNEL_PROT_CPU_WRITE);
		*outRead  = ok && (info.protection & SCE_KERNEL_PROT_CPU_READ);
	}

	void ResetSentinels()
	{
		memset(g_sentinelPx, 0, sizeof(g_sentinelPx));
		memset(g_qgpsSentPx, 0, sizeof(g_qgpsSentPx));
		memset(g_toastSentPx, 0, sizeof(g_toastSentPx));
		memset(g_toastDrawSeq, 0, sizeof(g_toastDrawSeq));
		memset(g_speedoSentPx, 0, sizeof(g_speedoSentPx));
		memset(g_speedoDrawSeq, 0, sizeof(g_speedoDrawSeq));
		memset(g_panelFadeSeq, 0, sizeof(g_panelFadeSeq));
		memset(g_qgpsFadeSeq, 0, sizeof(g_qgpsFadeSeq));
	}

	// Firmware-independent display buffer discovery: merges live RegisterBuffers2 hook
	// with GTA VI's live eboot.bin SceVideoOutBuffers[6] global (works across all PS5 FWs).
	bool DiscoverBuffers(bool* outChanged, const char** outSource)
	{
		if (outChanged) *outChanged = false;
		uint64_t cand[kMaxDispBufs] = {};
		bool fromHook = false, fromEboot = false;

		int hookCnt = VideoOut::BufferCount();
		if (hookCnt > kMaxDispBufs) hookCnt = kMaxDispBufs;
		for (int i = 0; i < hookCnt; i++) {
			uint64_t a = VideoOut::BufferAddress(i);
			if (a >= 0x100000ull) {
				cand[i] = a;
				fromHook = true;
			}
		}

		uint64_t eboot = Runtime::EbootBase();
		if (eboot && ReadableGlobal(eboot + Offsets::VideoOutBuffers, 6u * sizeof(SceVideoOutBuffers))) {
			int ebootCnt = 0;
			if (ReadableGlobal(eboot + Offsets::VideoOutBufCount, 4u)) {
				int32_t rawCnt = *(const volatile int32_t*)(eboot + Offsets::VideoOutBufCount);
				if (rawCnt >= 1 && rawCnt <= 6) ebootCnt = rawCnt;
			}
			int scanLimit = (ebootCnt > 0) ? ebootCnt : 6;
			const auto* bufs = (const SceVideoOutBuffers*)(eboot + Offsets::VideoOutBuffers);
			for (int i = 0; i < scanLimit && i < kMaxDispBufs; i++) {
				uint64_t a = (uint64_t)*(void* const volatile*)&bufs[i].data;
				if (a < 0x100000ull) {
					if (ebootCnt == 0) break;
					continue;
				}
				if (!cand[i]) {
					cand[i] = a;
					fromEboot = true;
				}
			}
		}

		int newCount = 0;
		for (int i = 0; i < kMaxDispBufs; i++) {
			if (cand[i]) newCount = i + 1;
		}
		if (newCount == 0) return false;

		bool diff = (newCount != g_bufCount);
		for (int i = 0; i < kMaxDispBufs && !diff; i++) {
			if (cand[i] != g_buffers[i]) diff = true;
		}
		if (!diff && s_ready) return true;

		bool w[kMaxDispBufs] = {};
		bool r[kMaxDispBufs] = {};
		bool anyW = false;
		for (int i = 0; i < newCount; i++) {
			if (cand[i]) {
				QueryProtection(cand[i], &w[i], &r[i]);
				anyW |= w[i];
			}
		}
		if (!anyW) return false;

		for (int i = 0; i < kMaxDispBufs; i++) {
			g_buffers[i]  = (i < newCount) ? cand[i] : 0;
			g_writable[i] = (i < newCount) ? w[i] : false;
			g_readable[i] = (i < newCount) ? r[i] : false;
		}
		g_bufCount = newCount;
		if (outChanged) *outChanged = diff;
		if (outSource) {
			if (fromHook && fromEboot) *outSource = "hook+eboot";
			else if (fromHook) *outSource = "hook";
			else *outSource = "eboot";
		}
		return true;
	}

	bool DiscoverHandle()
	{
		if (s_activeHandle >= 0) return true;
		int32_t h = s_handle.load();
		if (h >= 0) {
			s_activeHandle = h;
			return true;
		}
		uint64_t eboot = Runtime::EbootBase();
		if (eboot && ReadableGlobal(eboot + Offsets::VideoOutHandle, 4u)) {
			int32_t eh = *(const volatile int32_t*)(eboot + Offsets::VideoOutHandle);
			if (eh >= 0) {
				SceVideoOutFlipStatus st;
				memset(&st, 0, sizeof(st));
				if (sceVideoOutGetFlipStatus(eh, &st) == 0) {
					s_activeHandle = eh;
					s_handle.store(eh);
					return true;
				}
			}
		}
		return false;
	}

	// Auto-detects SDR (RGBA8) vs HDR (A2B10G10R10 BT.2020 PQ)
	void ProbeHdrFormat(uint64_t nowMs)
	{
		uint64_t interval = s_hdrProbedOnce ? 2000u : 250u;
		if (s_lastHdrProbeMs != 0 && nowMs - s_lastHdrProbeMs < interval) return;
		s_lastHdrProbeMs = nowMs;

		uint64_t buf = 0;
		for (int i = 0; i < g_bufCount; i++) {
			if (g_readable[i] && g_buffers[i]) { buf = g_buffers[i]; break; }
		}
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
		RefreshHdrLut1D();
		g_cacheValid = false;
		InvalidateQuickGpsCache();
		g_toastCacheValid = false;
		g_speedoCacheValid = false;
		g_panelBlur.Reset();
		g_toastBlur.Reset();
		g_speedoBlur.Reset();
		g_toastCachedRev = 0;
		g_speedoCachedVal = -1;
		ResetSentinels();
		Log("overlay: pixel format -> %s (lit=%d hdr=%d sdr=%d alpha=0x%08x)",
			g_hdrMode ? "HDR A2B10G10R10 PQ" : "SDR RGBA8",
			litCount, hdrVotes, sdrVotes, (unsigned)g_hdrAlphaBits);
	}

	void Setup()
	{
		bool changed = false;
		const char* src = "none";
		if (!DiscoverBuffers(&changed, &src)) {
			if (NowMs() - s_startMs >= 45000) {
				Log("overlay: no writable display buffer after 45s (hook=%d eboot=0x%llx)",
					VideoOut::BufferCount(), (unsigned long long)Runtime::EbootBase());
				s_failed = true;
			}
			return;
		}
		for (int i = 0; i < kMaxDispBufs; i++) {
			g_sentBotY[i] = kMaxCardH - 8u;
			g_qgpsSentBotY[i] = kQgpsMaxCardH - 8u;
			g_toastSentY[i] = kToastY;
		}
		for (uint32_t by = 0; by < kMaxBlockRows; by++)
			for (uint32_t bx = 0; bx < kBlockCols; bx++)
				g_tileOffs[by * kBlockCols + bx] = (uint32_t)TiledOffset(kX + bx * 4u, kY + by * 8u);
		for (uint32_t by = 0; by < kQgpsMaxRows; by++)
			for (uint32_t bx = 0; bx < kQgpsCols; bx++)
				g_qgpsTileOffs[by * kQgpsCols + bx] = (uint32_t)TiledOffset(kQgpsX + bx * 4u, kQgpsY + by * 8u);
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

		DiscoverHandle();
		uint32_t dispW = 0, dispH = 0, dispFmt = 0;
		uint64_t eboot = Runtime::EbootBase();
		if (eboot && ReadableGlobal(eboot + Offsets::VideoOutWidth, 20u)) {
			dispW   = *(const volatile uint32_t*)(eboot + Offsets::VideoOutWidth);
			dispH   = *(const volatile uint32_t*)(eboot + Offsets::VideoOutHeight);
			dispFmt = *(const volatile uint8_t*)(eboot + Offsets::VideoOutFmt);
		}
		s_lastBufGen = VideoOut::BufferGen();
		s_lastBufCheckMs = NowMs();
		Log("overlay: display %ux%u fmt=%u src=%s bufs=%d [%llx %llx] rw=%d/%d handle=0x%x cache=%p toast=%p",
			(unsigned)dispW, (unsigned)dispH, (unsigned)dispFmt, src, g_bufCount,
			(unsigned long long)g_buffers[0], (unsigned long long)g_buffers[1],
			g_readable[0], g_readable[1], (unsigned)s_activeHandle, g_fgCache, g_toastCache);
		s_ready = true;
	}
}

void Start()
{
	s_startMs = NowMs();
}

bool NearVblank()
{
	if (!s_overlayActive || !s_hwFlipSynced || !s_lastVblankUs) return false;
	uint64_t nowUs = sceKernelGetProcessTime();
	if (nowUs < s_lastVblankUs) return false;
	uint64_t el = nowUs - s_lastVblankUs;
	uint64_t guardStart = (s_flipPeriodUs > 4500u) ? (s_flipPeriodUs - 4500u) : 0u;
	return el >= guardStart && el < s_flipPeriodUs + 4000u;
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
	uint32_t curGen = VideoOut::BufferGen();
	if (curGen != s_lastBufGen || (now - s_lastBufCheckMs >= 2000u)) {
		s_lastBufGen = curGen;
		s_lastBufCheckMs = now;
		bool bufChanged = false;
		const char* src = "eboot";
		if (DiscoverBuffers(&bufChanged, &src) && bufChanged) {
			ResetSentinels();
			g_panelBlur.Reset();
			g_toastBlur.Reset();
			g_speedoBlur.Reset();
			Log("overlay: display buffers updated src=%s bufs=%d [%llx %llx]",
				src, g_bufCount, (unsigned long long)g_buffers[0], (unsigned long long)g_buffers[1]);
		}
	}
	ProbeHdrFormat(now);
	int curOpacity = PinStore::GetOpacity();
	if (curOpacity >= 100) {
		if (g_panelBlur.captured) { g_panelBlur.Reset(); g_cacheValid = false; g_qgpsCacheValid = false; }
		if (g_toastBlur.captured) { g_toastBlur.Reset(); g_toastCacheValid = false; }
		if (g_speedoBlur.captured) { g_speedoBlur.Reset(); g_speedoCacheValid = false; }
	}

	bool toastLive = (g_toast.untilMs > 0 && now < g_toast.untilMs);
	if (toastLive) {
		s_toastHiddenSinceMs = 0;
	} else if (g_toastBlur.captured) {
		if (!s_toastHiddenSinceMs) s_toastHiddenSinceMs = now;
		else if (now - s_toastHiddenSinceMs >= 250u) g_toastBlur.Reset();
	}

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
		g_cacheValid = false;
	}
	if (g_qgpsClosing && (now >= g_qgpsCloseStartMs + kPanelFadeOutMs)) {
		g_qgpsClosing = false;
		g_qgpsOpenStartMs = 0;
		InvalidateQuickGpsCache();
	}

	bool panelLive = g_snap.open || g_closing;
	bool qgpsLive  = !panelLive && (g_qgps.open || g_qgpsClosing);
	int wantOwner  = panelLive ? 1 : (qgpsLive ? 2 : 0);

	if (wantOwner != s_fgOwner) {
		if (wantOwner != 0) {
			g_panelBlur.Reset();
			g_cacheValid = false;
			InvalidateQuickGpsCache();
			memset(g_sentinelPx, 0, sizeof(g_sentinelPx));
			memset(g_qgpsSentPx, 0, sizeof(g_qgpsSentPx));
			s_lastFlipQgpsRev = 0;
			s_lastBackQgpsRev = 0;
			s_lastFlipQgpsCardH = 0;
			s_lastBackQgpsCardH = 0;
			s_preQgps = false;
			s_prePanel = false;
		}
		s_fgOwner = wantOwner;
	}

	if (wantOwner != 0) {
		s_panelHiddenSinceMs = 0;
	} else if (g_panelBlur.captured) {
		if (!s_panelHiddenSinceMs) s_panelHiddenSinceMs = now;
		else if (now - s_panelHiddenSinceMs >= 250u) g_panelBlur.Reset();
	}

	if (!panelLive && !qgpsLive && !toastLive && !speedoLive) {
		s_overlayActive = false;
		PreparePanelCache();
		return;
	}
	s_overlayActive = true;

	if (s_activeHandle < 0 && (s_lastHandleRetryMs == 0 || now - s_lastHandleRetryMs >= 500u)) {
		s_lastHandleRetryMs = now;
		DiscoverHandle();
	}
	SceVideoOutFlipStatus st;
	memset(&st, 0, sizeof(st));
	if (s_activeHandle >= 0 && sceVideoOutGetFlipStatus(s_activeHandle, &st) == 0) {
		int cur = st.currentBuffer;
		if (cur < 0 || cur >= g_bufCount || !g_buffers[cur]) return;
		int back = (g_bufCount > 1) ? ((cur + 1) % g_bufCount) : cur;
		if (g_bufCount > 2) {
			int32_t hint = VideoOut::FlipBuffer();
			if (hint >= 0 && hint < g_bufCount && hint != cur && g_buffers[hint]) back = hint;
		}
		bool newFlip = ((int64_t)st.count != s_lastFlip);
		uint64_t nowUs = sceKernelGetProcessTime();
		if (!s_hwFlipSynced) {
			s_hwFlipSynced = true;
			Log("overlay: flip-synced via GetFlipStatus (handle=0x%x cur=%d count=%llu gcQ=%d pend=%d)",
				(unsigned)s_activeHandle, cur, (unsigned long long)st.count, st.gcQueueNum, st.flipPendingNum);
		}
		if (panelLive && s_panelDiagCount < 90u) {
			if (st.gcQueueNum >= 0 && st.gcQueueNum < 16) s_panelDiagGcQMask |= (1u << st.gcQueueNum);
			if (st.flipPendingNum >= 0 && st.flipPendingNum < 16) s_panelDiagPendMask |= (1u << st.flipPendingNum);
		}

		// Record whether the newly-flipped front buffer `cur` was ALREADY pre-composited before VBlank
		bool curPanelPre  = (s_preDrawnFlip == st.count && s_prePanel);
		bool curQgpsPre   = (s_preDrawnFlip == st.count && s_preQgps);
		bool curToastPre  = (s_preDrawnFlip == st.count && s_preToast);
		bool curSpeedoPre = (s_preDrawnFlip == st.count && s_preSpeedo);
		if (newFlip) {
			uint64_t vbUs = (st.processTime > 0 && nowUs >= st.processTime && (nowUs - st.processTime) < 100000u)
				? st.processTime : nowUs;
			if (s_lastVblankUs > 0 && vbUs > s_lastVblankUs) {
				uint64_t per = vbUs - s_lastVblankUs;
				if (per >= 15000u && per <= 40000u) {
					s_flipPeriodUs = (s_flipPeriodUs * 7u + per) >> 3;
				}
			}
			uint64_t wakeUs = (nowUs >= vbUs) ? (nowUs - vbUs) : 0u;
			s_lastVblankUs = vbUs;
			s_lastFlip = (int64_t)st.count;
			s_lastFlipMs = now;
			if (curPanelPre) {
				s_lastFlipPanelRev = s_lastBackPanelRev;
				s_lastFlipCardH = s_lastBackCardH;
			}
			if (curQgpsPre) {
				s_lastFlipQgpsRev = s_lastBackQgpsRev;
				s_lastFlipQgpsCardH = s_lastBackQgpsCardH;
			}
			if (curToastPre) s_lastFlipToastRev = s_lastBackToastRev;

			if (panelLive && s_panelDiagCount < 90u) {
				if (curPanelPre) s_panelDiagPreHits++;
				s_panelDiagWakeSum += wakeUs;
				s_panelDiagCount++;
				if (s_panelDiagCount == 90u) {
					uint64_t avgWake = s_panelDiagWakeSum / 90u;
					uint64_t avgBlur = s_panelDiagStats.blurUs / 90u;
					uint64_t avgCard = s_panelDiagStats.cardUs / 90u;
					uint64_t avgCrn  = s_panelDiagStats.cornersUs / 90u;
					uint64_t avgPrm  = s_panelDiagStats.promptsUs / 90u;
					uint64_t avgShd  = s_panelDiagStats.shadowUs / 90u;
					uint64_t avgReb  = s_panelDiagRebCnt ? (s_panelDiagStats.rebuildUs / s_panelDiagRebCnt) : 0u;
					Log("overlay: panel stats (90): pre=%u/90 wake=%llu blur=%llu card=%llu crn=%llu prm=%llu shd=%llu reb=%llu(%u) gcQ=0x%x pend=0x%x",
						(unsigned)s_panelDiagPreHits, (unsigned long long)avgWake,
						(unsigned long long)avgBlur, (unsigned long long)avgCard,
						(unsigned long long)avgCrn, (unsigned long long)avgPrm,
						(unsigned long long)avgShd, (unsigned long long)avgReb, (unsigned)s_panelDiagRebCnt,
						(unsigned)s_panelDiagGcQMask, (unsigned)s_panelDiagPendMask);
				}
			}
		}

		uint64_t sinceVbUs = (nowUs >= s_lastVblankUs) ? (nowUs - s_lastVblankUs) : 0u;
		DrawStats* diagPtr = (panelLive && s_panelDiagCount < 90u) ? &s_panelDiagStats : nullptr;

		// Phase 1 (PREFERRED when GPU finishes early): Composite onto GPU-finished OFF-SCREEN back buffer BEFORE VBlank.
		bool backReady = (st.gcQueueNum == 0 && st.flipPendingNum > 0 && g_writable[back]);
		uint64_t nextFlipCount = st.count + 1u;
		bool blittedNow = false;
		if (backReady) {
			if (s_preDrawnFlip != nextFlipCount) {
				s_preDrawnFlip = nextFlipCount;
				s_prePanel = false;
				s_preQgps = false;
				s_preToast = false;
				s_preSpeedo = false;
			}
			bool wantBackPanel  = panelLive  && (!s_prePanel  || g_snap.rev != s_lastBackPanelRev);
			bool wantBackQgps   = qgpsLive   && (!s_preQgps   || QuickGpsPendingRev() != s_lastBackQgpsRev);
			bool wantBackToast  = toastLive  && (!s_preToast  || g_toast.rev != s_lastBackToastRev);
			bool wantBackSpeedo = speedoLive && (!s_preSpeedo);
			if (wantBackPanel || wantBackQgps || wantBackToast || wantBackSpeedo) {
				bool allowBlur       = (!g_panelBlur.captured)  || (now - s_lastBlurMs >= 100);
				bool allowToastBlur  = (!g_toastBlur.captured)  || (now - s_lastToastBlurMs >= 100);
				bool allowSpeedoBlur = (!g_speedoBlur.captured) || (now - s_lastSpeedoBlurMs >= 100);
				if (wantBackPanel) {
					if (DrawPanel(g_buffers[back], back, !s_prePanel && allowBlur, now, nextFlipCount, false, diagPtr)) {
						s_lastBlurMs = now;
					}
					s_prePanel = true;
					s_lastBackPanelRev = PanelCacheRev();
					s_lastBackCardH = PanelCacheCardH();
				} else if (wantBackQgps) {
					if (DrawQuickGps(g_buffers[back], back, !s_preQgps && allowBlur, now, nextFlipCount, false)) {
						s_lastBlurMs = now;
					}
					s_preQgps = true;
					s_lastBackQgpsRev = QuickGpsCacheRev();
					s_lastBackQgpsCardH = QuickGpsCacheCardH();
				}
				if (wantBackToast) {
					if (DrawToast(g_buffers[back], back, now, !s_preToast && allowToastBlur, speedoLive, false)) {
						s_lastToastBlurMs = now;
					}
					s_preToast = true;
					s_lastBackToastRev = g_toast.rev;
				}
				if (wantBackSpeedo) {
					if (DrawSpeedo(g_buffers[back], back, now, (uint32_t)s_speedoAlpha, dispSpd, rawKmh, speedoMode,
						allowSpeedoBlur, false)) {
						s_lastSpeedoBlurMs = now;
					}
					s_preSpeedo = true;
				}
				_mm_sfence();
				blittedNow = true;
			}
		}

		// Phase 2: Immediately right after VBlank (within ~0.25 ms, beating HDMI scanout!) when GPU
		// finished right at VBlank so Phase 1 had no window; plus tear-free same-height input updates between refreshes.
		bool flipsStalled = (s_lastFlipMs > 0 && now > s_lastFlipMs + 80u);
		bool safeMidWindow = (sinceVbUs >= 12500u && sinceVbUs + 6000u < s_flipPeriodUs);
		uint32_t builtRev = PanelCacheRev();
		uint32_t builtCardH = PanelCacheCardH();
		uint32_t builtQgpsRev = QuickGpsCacheRev();
		uint32_t builtQgpsCardH = QuickGpsCacheCardH();
		bool sameHeightInput = safeMidWindow && (builtRev != 0u) && (builtRev != s_lastFlipPanelRev) &&
			(builtCardH == s_lastFlipCardH) && !backReady;
		bool qgpsMidUpdate = safeMidWindow && (builtQgpsRev != 0u) && (builtQgpsRev != s_lastFlipQgpsRev) &&
			(builtQgpsCardH == s_lastFlipQgpsCardH) && !backReady;
		bool wantCurPanel  = panelLive  && g_writable[cur] && ((newFlip && !curPanelPre) || sameHeightInput || (flipsStalled && builtRev != s_lastFlipPanelRev));
		bool wantCurQgps   = qgpsLive   && g_writable[cur] && ((newFlip && !curQgpsPre)  || qgpsMidUpdate   || (flipsStalled && builtQgpsRev != s_lastFlipQgpsRev));
		bool wantCurToast  = toastLive  && g_writable[cur] && ((newFlip && !curToastPre) || (flipsStalled && g_toast.rev != s_lastFlipToastRev));
		bool wantCurSpeedo = speedoLive && g_writable[cur] && (newFlip && !curSpeedoPre);
		if (wantCurPanel || wantCurQgps || wantCurToast || wantCurSpeedo) {
			bool allowBlur       = newFlip && ((!g_panelBlur.captured)  || (now - s_lastBlurMs >= 100));
			bool allowToastBlur  = newFlip && ((!g_toastBlur.captured)  || (now - s_lastToastBlurMs >= 100));
			bool allowSpeedoBlur = newFlip && ((!g_speedoBlur.captured) || (now - s_lastSpeedoBlurMs >= 100));
			if (wantCurPanel) {
				if (DrawPanel(g_buffers[cur], cur, allowBlur || !g_panelBlur.captured, now, st.count, true, diagPtr)) {
					s_lastBlurMs = now;
				}
				s_lastFlipPanelRev = PanelCacheRev();
				s_lastFlipCardH = PanelCacheCardH();
			} else if (wantCurQgps) {
				if (DrawQuickGps(g_buffers[cur], cur, allowBlur || !g_panelBlur.captured, now, st.count, true)) {
					s_lastBlurMs = now;
				}
				s_lastFlipQgpsRev = QuickGpsCacheRev();
				s_lastFlipQgpsCardH = QuickGpsCacheCardH();
			}
			if (wantCurToast) {
				if (DrawToast(g_buffers[cur], cur, now, allowToastBlur || !g_toastBlur.captured, speedoLive, true)) {
					s_lastToastBlurMs = now;
				}
				s_lastFlipToastRev = g_toast.rev;
			}
			if (wantCurSpeedo) {
				if (DrawSpeedo(g_buffers[cur], cur, now, (uint32_t)s_speedoAlpha, dispSpd, rawKmh, speedoMode,
					allowSpeedoBlur || !g_speedoBlur.captured, true)) {
					s_lastSpeedoBlurMs = now;
				}
			}
			_mm_sfence();
			blittedNow = true;
		}

		// Phase 3: Rebuild pre-packed caches ONLY when safely far from the next VBlank (>= 7 ms headroom)!
		// Guarantees cache rebuilds can NEVER stall a VBlank blit during tab switches, scrolls, or blur updates.
		uint64_t afterUs = sceKernelGetProcessTime();
		uint64_t elNow = (afterUs >= s_lastVblankUs) ? (afterUs - s_lastVblankUs) : 0u;
		bool safeToBuild = flipsStalled || (elNow + 7000u < s_flipPeriodUs);
		if (safeToBuild && (!backReady || blittedNow)) {
			if (panelLive) {
				uint64_t ru = PreparePanelCache();
				if (ru > 0 && diagPtr) {
					s_panelDiagStats.rebuildUs += ru;
					s_panelDiagRebCnt++;
				}
			} else if (qgpsLive) {
				PrepareQuickGpsCache();
			}
			if (toastLive) PrepareToastCache();
			if (speedoLive) PrepareSpeedoCache(dispSpd, rawKmh, speedoMode);
		}
		return;
	}

	// Fallback path (if GetFlipStatus is unavailable): warm caches & poll front/back via multi-point sentinels
	if (panelLive) PreparePanelCache();
	else if (qgpsLive) PrepareQuickGpsCache();
	if (toastLive) PrepareToastCache();
	if (speedoLive) PrepareSpeedoCache(dispSpd, rawKmh, speedoMode);

	uint64_t fseq = VideoOut::FlipSeq();

	int32_t nextBuf = VideoOut::FlipBuffer();
	int first = (g_bufCount > 0 && nextBuf >= 0 && nextBuf < g_bufCount)
		? ((nextBuf + g_bufCount - 1) % g_bufCount) : 0;
	if (fseq != 0 && !s_dcbSynced && nextBuf >= 0 && nextBuf < g_bufCount) {
		s_dcbSynced = true;
		Log("overlay: flip-synced via DcbSetFlip (next=%d bufs=%d)", (int)nextBuf, g_bufCount);
	}

	bool allowBlur       = (!g_panelBlur.captured)  || (now - s_lastBlurMs >= 66);
	bool allowToastBlur  = (!g_toastBlur.captured)  || (now - s_lastToastBlurMs >= 66);
	bool allowSpeedoBlur = (!g_speedoBlur.captured) || (now - s_lastSpeedoBlurMs >= 66);
	for (int k = 0; k < g_bufCount; k++) {
		int idx = (first + k) % g_bufCount;
		if (!g_writable[idx] || !g_buffers[idx]) continue;
		bool isFront = (k == 0);
		if (panelLive) {
			if (DrawPanel(g_buffers[idx], idx, allowBlur, now, fseq + (uint64_t)k, isFront)) {
				s_lastBlurMs = now;
				allowBlur = false;
			}
		} else if (qgpsLive) {
			if (DrawQuickGps(g_buffers[idx], idx, allowBlur, now, fseq + (uint64_t)k, isFront)) {
				s_lastBlurMs = now;
				allowBlur = false;
			}
		}
		if (toastLive) {
			if (DrawToast(g_buffers[idx], idx, now, allowToastBlur, speedoLive, isFront)) {
				s_lastToastBlurMs = now;
				allowToastBlur = false;
			}
			g_toastDrawSeq[idx] = fseq;
			g_toastDrawRev[idx] = g_toast.rev;
		}
		if (speedoLive) {
			if (DrawSpeedo(g_buffers[idx], idx, now, (uint32_t)s_speedoAlpha, dispSpd, rawKmh, speedoMode,
				allowSpeedoBlur, isFront)) {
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
