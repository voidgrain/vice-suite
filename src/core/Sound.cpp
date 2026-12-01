#include "Sound.h"
#include "game/Offsets.h"
#include "core/PinStore.h"
#include "core/Log.h"
#include <kernel.h>
#include <user_service/user_service_api.h>
#include <atomic>
#include <string.h>

namespace Sound {

namespace {
	typedef int32_t (*AudioOpen_t)(int32_t userId, int32_t type, int32_t index, uint32_t len, uint32_t freq, uint32_t param);
	typedef int32_t (*AudioOutput_t)(int32_t handle, const void* ptr);

	const uint32_t kGrain = 256; // stereo S16 frames (~5.33 ms at 48 kHz)
	const uint32_t kSampleRate = 48000;

	AudioOutput_t s_outputFn = nullptr;
	int32_t s_port = -1;
	uint64_t s_ebootBase = 0;
	uint64_t s_ebootEnd = 0;
	std::atomic<uint32_t> s_req{0}; // (Effect << 28) | seq

	bool ReadablePtr(uint64_t addr, uint64_t len)
	{
		SceKernelVirtualQueryInfo info;
		memset(&info, 0, sizeof(info));
		if (sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) < 0) return false;
		return (info.isCommitted || info.isDirectMemory || info.isMapped) &&
			(info.protection & SCE_KERNEL_PROT_CPU_READ) &&
			(uint64_t)info.start <= addr && (uint64_t)info.end >= addr + len;
	}

	bool IsExternalImport(uint64_t fn)
	{
		if (fn < 0x100000ull) return false;
		if (s_ebootBase && fn >= s_ebootBase && fn < s_ebootEnd) return false;
		return true;
	}

	bool TryOpenPort()
	{
		if (s_port >= 0 && s_outputFn) return true;
		if (!s_ebootBase || s_ebootEnd <= s_ebootBase) return false;

		uint64_t openSlot = s_ebootBase + Offsets::GOT_sceAudioOutOpen;
		uint64_t outSlot  = s_ebootBase + Offsets::GOT_sceAudioOutOutput;
		if (!ReadablePtr(openSlot, 8) || !ReadablePtr(outSlot, 8)) return false;

		uint64_t openRaw = *(const volatile uint64_t*)openSlot;
		uint64_t outRaw  = *(const volatile uint64_t*)outSlot;
		if (!IsExternalImport(openRaw) || !IsExternalImport(outRaw)) return false;

		auto openFn = (AudioOpen_t)openRaw;
		s_outputFn  = (AudioOutput_t)outRaw;

		SceUserServiceUserId uid = 0xFF;
		sceUserServiceGetInitialUser(&uid);

		const int32_t types[2] = { 0 /*MAIN*/, 1 /*BGM*/ };
		int32_t port = -1;
		for (int t = 0; t < 2 && port < 0; t++) {
			port = openFn(uid, types[t], 0, kGrain, kSampleRate, 1 /*S16_STEREO*/);
			if (port < 0 && uid != 0xFF) {
				port = openFn(0xFF, types[t], 0, kGrain, kSampleRate, 1 /*S16_STEREO*/);
			}
		}
		if (port < 0) return false;

		s_port = port;
		Log("sound: AudioOut port %d ready", s_port);
		return true;
	}

	// Fast integer sine approximation: phase [0..65535] -> [-32767..32767]
	inline int32_t FastSin16(uint32_t phase)
	{
		uint32_t p = phase & 0xFFFFu;
		uint32_t neg = p >> 15;
		uint32_t t = p & 0x7FFFu;
		int32_t y = (int32_t)(((uint64_t)t * (32768u - t)) >> 13);
		y = (int32_t)(((int64_t)y * (26214 + ((y * 6554) >> 15))) >> 15);
		return neg ? -y : y;
	}

	void RenderAndPlay(Effect fx)
	{
		if (s_port < 0 || !s_outputFn) return;
		int vol = PinStore::GetSoundVol();
		if (vol <= 0) return;

		// Soft, warm Rockstar-style UI cues (rounded transients, musical fifths, subtle percussive clicks)
		uint32_t total = 0;
		uint32_t fA = 440, fB = 300;
		uint32_t f2A = 0; // optional second note / harmonic layer
		uint32_t splitN = 0;       // sample where dual-note switches
		uint32_t gapN = 0;         // silent breath between dual notes
		int32_t peak = 1900;
		int mode = 0; // 0=soft click/pop, 1=dual harmonic chime, 2=tab flick, 3=muted double thud

		switch (fx) {
		case MOVE:
			// Crisp low-transient velvet tick (~16 ms)
			total = kGrain * 3u; fA = 430; fB = 260; f2A = 860; peak = 1650; mode = 0; break;
		case TAB:
			// Airy dual-tick flick for L1/R1 tab switches (~27 ms)
			total = kGrain * 5u; fA = 520; fB = 780; f2A = 1040; peak = 1950; mode = 2; break;
		case SELECT:
			// Warm PlayStation confirm pop (~32 ms)
			total = kGrain * 6u; fA = 560; fB = 840; f2A = 1120; peak = 2350; mode = 0; break;
		case BACK:
			// Gentle cushioned back settle (~27 ms)
			total = kGrain * 5u; fA = 460; fB = 285; f2A = 690; peak = 1900; mode = 0; break;
		case ACTIVATE:
			// Warm musical fifth chime D5 (587 Hz) -> A5 (880 Hz) (~85 ms)
			total = kGrain * 16u; fA = 587; f2A = 880; splitN = 1280u; gapN = 220u; peak = 2650; mode = 1; break;
		case DEACTIVATE:
			// Soft descending minor third D5 (587 Hz) -> B4 (494 Hz) (~64 ms)
			total = kGrain * 12u; fA = 587; f2A = 494; splitN = 1100u; gapN = 160u; peak = 2050; mode = 1; break;
		case DENIED:
			// Subtle muted double low thud (~53 ms) for disabled/locked rows
			total = kGrain * 10u; fA = 185; fB = 155; splitN = 1152u; gapN = 280u; peak = 2150; mode = 3; break;
		default:
			return;
		}
		peak = (peak * vol) / 100;
		if (peak <= 0) return;

		int16_t buf[kGrain * 2u];
		uint32_t p1 = 0, p2 = 0, p3 = 0;

		for (uint32_t base = 0; base < total; base += kGrain) {
			for (uint32_t i = 0; i < kGrain; i++) {
				uint32_t n = base + i;
				int32_t val = 0;

				if (mode == 1) {
					// Musical dual-chime with soft 2nd + 3rd harmonic warmth
					uint32_t freq = 0;
					int32_t env = 0;
					if (n < splitN) {
						freq = fA;
						if (n < 110u) env = (int32_t)((n * 256u) / 110u);
						else {
							uint32_t d = ((splitN - n) * 256u) / (splitN - 110u);
							env = (int32_t)((d * d) >> 8);
						}
					} else if (n >= splitN + gapN) {
						freq = f2A;
						uint32_t k = n - (splitN + gapN);
						uint32_t len = total - (splitN + gapN);
						if (k < 110u) env = (int32_t)((k * 256u) / 110u);
						else if (len > 110u) {
							uint32_t d = ((len - k) * 256u) / (len - 110u);
							env = (int32_t)((d * d) >> 8);
						}
					}
					if (freq && env > 0) {
						p1 += (freq * 65536u) / kSampleRate;
						p2 += ((freq * 2u) * 65536u) / kSampleRate;
						p3 += ((freq * 3u) * 65536u) / kSampleRate;
						int32_t s = (FastSin16(p1) * 10 + FastSin16(p2) * 3 + FastSin16(p3)) / 14;
						val = (((s * peak) >> 15) * env) >> 8;
					} else {
						p1 = p2 = p3 = 0;
					}
				} else if (mode == 3) {
					// Muted low double thud (denied)
					uint32_t freq = 0;
					int32_t env = 0;
					if (n < splitN) {
						freq = fA;
						uint32_t d = ((splitN - n) * 256u) / splitN;
						env = (n < 72u) ? (int32_t)((n * 256u) / 72u) : (int32_t)((d * d) >> 8);
					} else if (n >= splitN + gapN) {
						freq = fB;
						uint32_t k = n - (splitN + gapN);
						uint32_t len = total - (splitN + gapN);
						uint32_t d = ((len - k) * 256u) / len;
						env = (k < 72u) ? (int32_t)((k * 256u) / 72u) : (int32_t)((d * d) >> 8);
					}
					if (freq && env > 0) {
						p1 += (freq * 65536u) / kSampleRate;
						p2 += ((freq * 2u) * 65536u) / kSampleRate;
						int32_t s = (FastSin16(p1) * 6 + FastSin16(p2)) / 7;
						val = (((s * peak) >> 15) * env) >> 8;
					} else {
						p1 = p2 = 0;
					}
				} else {
					// Soft percussive click / pop / tab flick
					uint32_t freq = fA + (uint32_t)(((int64_t)((int32_t)fB - (int32_t)fA) * (int64_t)n) / (int64_t)total);
					int32_t env = 0;
					uint32_t atk = (mode == 2) ? 64u : 56u;
					if (n < atk) {
						env = (int32_t)((n * 256u) / atk);
					} else {
						uint32_t d = ((total - n) * 256u) / (total - atk);
						// Cubic-ish soft decay feels crisp and zero-ring
						uint32_t d2 = (d * d) >> 8;
						env = (int32_t)((d2 * (mode == 0 && fx == MOVE ? d : 256u)) >> 8);
					}
					p1 += (freq * 65536u) / kSampleRate;
					p2 += (f2A * 65536u) / kSampleRate;
					int32_t s = (mode == 2)
						? ((FastSin16(p1) * 5 + FastSin16(p2) * 2) / 7)
						: ((FastSin16(p1) * 7 + FastSin16(p2)) >> 3);
					val = (((s * peak) >> 15) * env) >> 8;
				}

				if (val > 32767) val = 32767;
				if (val < -32767) val = -32767;
				buf[i * 2u + 0u] = (int16_t)val;
				buf[i * 2u + 1u] = (int16_t)val;
			}
			s_outputFn(s_port, buf);
		}

		memset(buf, 0, sizeof(buf));
		s_outputFn(s_port, buf);
	}

	void* AudioThread(void*)
	{
		uint32_t last = s_req.load();
		int initRetries = 0;
		for (;;) {
			if (s_port < 0) {
				if (TryOpenPort()) {
					last = s_req.load();
					continue;
				}
				initRetries++;
				if (initRetries >= 60) {
					Log("sound: AudioOut unavailable after 30s");
					return nullptr;
				}
				sceKernelUsleep(500000);
				continue;
			}
			uint32_t cur = s_req.load();
			if (cur != last) {
				last = cur;
				Effect fx = (Effect)(cur >> 28);
				RenderAndPlay(fx);
				continue;
			}
			sceKernelUsleep(2000);
		}
		return nullptr;
	}
}

void Start(uint64_t ebootBase, uint64_t ebootEnd)
{
	if (!ebootBase || ebootEnd <= ebootBase || (ebootEnd - ebootBase) < Offsets::MinImageSize) return;
	s_ebootBase = ebootBase;
	s_ebootEnd  = ebootEnd;

	TryOpenPort();

	ScePthreadAttr attr;
	scePthreadAttrInit(&attr);
	scePthreadAttrSetstacksize(&attr, 32 * 1024);
	ScePthread th;
	if (scePthreadCreate(&th, &attr, AudioThread, nullptr, "ViceSuiteAudio") == 0) {
		scePthreadDetach(th);
	}
	scePthreadAttrDestroy(&attr);
}

void Play(Effect fx)
{
	if (s_port < 0 || fx == NONE) return;
	uint32_t prev = s_req.load();
	uint32_t nextSeq = ((prev + 1u) & 0x0FFFFFFFu) | (((uint32_t)fx & 0xFu) << 28);
	s_req.store(nextSeq);
}

}
