#include "game/EngineInternal.h"
#include "core/PinStore.h"
#include "core/Log.h"
#include "menu/Menu.h"
#include <atomic>
#include <stdio.h>
#include <string.h>

using namespace Offsets;

namespace Engine {

namespace {
	typedef void (*SetWaypointFn_t)(void* wpMgr, const void* opts, __m128 xy, float z);
	typedef void (*ClearWaypointFn_t)(void* wpMgr, int slot0, int a2, int a3);
	typedef void* (*TextLookupSlotFn_t)(uint32_t slot, uint32_t gxtHash);

	struct CatMeta {
		uint8_t cat;
		uint8_t group;
		uint8_t icon;
		uint8_t r, g, b;
		const char* label;
	};

	const CatMeta kCatMeta[NAV_CAT_COUNT] = {
		{ NAV_CAT_MISSION,   NAV_GRP_STORY,    Menu::ICON_STAR,      230, 130, 164, "Mission"      },
		{ NAV_CAT_MODSHOP,   NAV_GRP_SERVICES, Menu::ICON_WRENCH,     88, 223, 200, "Mod Shop"     },
		{ NAV_CAT_SAFEHOUSE, NAV_GRP_STORY,    Menu::ICON_HOME,      242, 155, 184, "Safehouse"    },
		{ NAV_CAT_AMMU,      NAV_GRP_SERVICES, Menu::ICON_CROSSHAIR, 240, 196,  90, "Ammu-Nation"  },
		{ NAV_CAT_VEHICLE,   NAV_GRP_SERVICES, Menu::ICON_CAR,       125, 211, 252, "Personal Car" },
		{ NAV_CAT_GAS,       NAV_GRP_SERVICES, Menu::ICON_GAS,       253, 186, 116, "Gas Station"  },
		{ NAV_CAT_CLOTHING,  NAV_GRP_SHOPS,    Menu::ICON_SHIRT,     249, 168, 212, "Clothing"     },
		{ NAV_CAT_STORE,     NAV_GRP_SHOPS,    Menu::ICON_BAG,       196, 181, 253, "Pawn & Store" },
		{ NAV_CAT_BARBER,    NAV_GRP_SHOPS,    Menu::ICON_SCISSORS,  165, 243, 252, "Barber"       },
		{ NAV_CAT_CLUB,      NAV_GRP_SHOPS,    Menu::ICON_MUSIC,     244, 114, 182, "Nightclub"    },
		{ NAV_CAT_HOSPITAL,  NAV_GRP_SERVICES, Menu::ICON_HOSPITAL,  252, 165, 165, "Hospital"     },
		{ NAV_CAT_RACE,      NAV_GRP_STORY,    Menu::ICON_FLAG,      253, 224,  71, "Street Race"  },
		{ NAV_CAT_HELIPAD,   NAV_GRP_SERVICES, Menu::ICON_AIRCRAFT,  147, 197, 253, "Helipad"      },
		{ NAV_CAT_MARINA,    NAV_GRP_SERVICES, Menu::ICON_BOAT,      103, 232, 249, "Marina"       },
		{ NAV_CAT_SAVED,     NAV_GRP_SAVED,    Menu::ICON_PIN,       230, 130, 164, "Saved Spot"   },
	};

	const char* const kGroupNames[NAV_GRP_COUNT] = {
		"ALL", "STORY", "SERVICES", "SHOPS", "SAVED"
	};

	struct PendingWaypoint {
		float x, y, z;
		char name[40];
	};

	// Stack-local VMA cache per scan (never persists stale mappings across frames!)
	struct VmaRange {
		uint64_t start;
		uint64_t end;
	};

	struct LocalVmaCache {
		static constexpr int kCap = 32;
		VmaRange ranges[kCap];
		int count;

		LocalVmaCache() : count(0) {}

		bool Readable(uint64_t addr, uint64_t len)
		{
			if (addr < 0x100000ull || len == 0 || addr + len < addr) return false;
			for (int i = 0; i < count; i++) {
				if (addr >= ranges[i].start && addr + len <= ranges[i].end) return true;
			}
			SceKernelVirtualQueryInfo info;
			if (sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) < 0) return false;
			if (!(info.protection & SCE_KERNEL_PROT_CPU_READ)) return false;
			if (!info.isCommitted && !info.isDirectMemory && !info.isMapped) return false;
			uint64_t s = (uint64_t)info.start;
			uint64_t e = (uint64_t)info.end;
			if (s > addr || e < addr + len) return false;
			if (count < kCap) ranges[count++] = { s, e };
			else ranges[(int)((addr >> 16) % (uint64_t)kCap)] = { s, e };
			return true;
		}
	};

	// Double-buffered lock-free snapshot (game thread writes back, UI reads front)
	NavSnapshot s_navBuf[2] = {};
	std::atomic<int> s_navFront{0};
	std::atomic<bool> s_navActive{false};
	std::atomic<bool> s_forceScan{false};
	uint32_t s_navRev = 0;

	PendingWaypoint s_pendingWp = {};
	bool s_loggedNativeScan = false;

	inline void AcquireTextLock()
	{
		Detail::Fn<Detail::LockFn_t>(Offsets::PhysicsLock)((void*)(Detail::g_base + Offsets::TextStoreLock));
	}
	inline void ReleaseTextLock()
	{
		Detail::Fn<Detail::LockFn_t>(Offsets::PhysicsUnlock)((void*)(Detail::g_base + Offsets::TextStoreLock));
	}

	bool ContainsCI(const char* hay, const char* needle)
	{
		if (!hay || !needle || !needle[0]) return false;
		for (int i = 0; hay[i]; i++) {
			int j = 0;
			while (needle[j]) {
				char a = hay[i + j];
				if (!a) return false;
				char b = needle[j];
				if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
				if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
				if (a != b) break;
				j++;
			}
			if (!needle[j]) return true;
		}
		return false;
	}

	// Sanitize GXT2 UTF-8 text into clean printable ASCII (strips ~tags~ and smart punctuation)
	void SanitizeGxtText(const char* src, char* dst, int dstCap)
	{
		if (!dst || dstCap <= 0) return;
		dst[0] = 0;
		if (!src) return;
		int o = 0;
		bool inTag = false;
		bool lastSpace = true;
		for (int i = 0; i < 96 && src[i] && o < dstCap - 1; i++) {
			uint8_t c = (uint8_t)src[i];
			if (c == '~') { inTag = !inTag; continue; }
			if (inTag) continue;
			if (c == 0xE2 && (uint8_t)src[i + 1] == 0x80) {
				uint8_t b2 = (uint8_t)src[i + 2];
				char rep = 0;
				if (b2 == 0x98 || b2 == 0x99) rep = '\'';
				else if (b2 == 0x9C || b2 == 0x9D) rep = '"';
				else if (b2 == 0x93 || b2 == 0x94) rep = '-';
				if (rep) {
					dst[o++] = rep;
					lastSpace = false;
					i += 2;
					continue;
				}
				if (b2 == 0xA6) {
					for (int k = 0; k < 3 && o < dstCap - 1; k++) dst[o++] = '.';
					lastSpace = false;
					i += 2;
					continue;
				}
			}
			if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
				if (!lastSpace) { dst[o++] = ' '; lastSpace = true; }
				continue;
			}
			if (c >= 32 && c <= 126) {
				dst[o++] = (char)c;
				lastSpace = false;
			}
		}
		while (o > 0 && dst[o - 1] == ' ') o--;
		dst[o] = 0;
	}

	// Collect ONLY currently-mounted live GXT2 slot handles using GTA VI's own active language list
	// (mirrors 0x1839E80 & 0x1F6B572; MUST be called while holding TextStoreLock 0xE76B330!)
	int CollectActiveGxtSlotsLocked(uint32_t* outSlots, int maxSlots, LocalVmaCache& vma)
	{
		uint64_t base = Detail::g_base;
		uint32_t langCount = *(const volatile uint32_t*)(base + Offsets::TextLangCount);
		if (langCount == 0 || langCount > 128u) return 0;

		uint32_t bktCap = *(const volatile uint32_t*)(base + Offsets::TextLangBucketCap);
		if (bktCap == 0 || bktCap > 16384u) return 0;

		uint64_t langHandlesPtr = *(const volatile uint64_t*)(base + Offsets::TextLangHandles);
		uint64_t langBucketsPtr = *(const volatile uint64_t*)(base + Offsets::TextLangBuckets);
		if (!vma.Readable(langHandlesPtr, (uint64_t)langCount * 8ull)) return 0;
		if (langBucketsPtr < 0x100000ull) return 0;

		uint32_t baseIdx = *(const volatile uint32_t*)(base + Offsets::TextBaseIdx);
		uint32_t genBits = (*(const volatile uint32_t*)(base + Offsets::TextGenBits) & 0x3Fu) << 22;

		const uint64_t* langHandles = (const uint64_t*)langHandlesPtr;
		const uint64_t* langBuckets = (const uint64_t*)langBucketsPtr;

		int n = 0;
		// Walk reverse order matching 0x1F6B572 (most recently used language groups first, e.g. main English slot)
		for (int g = (int)langCount - 1; g >= 0 && n < maxSlots; g--) {
			uint32_t bktIdx = (uint32_t)(langHandles[g] >> 32);
			if (bktIdx >= bktCap) continue;
			if (!vma.Readable(langBucketsPtr + (uint64_t)bktIdx * 8ull, 8)) continue;
			uint64_t bktPtr = langBuckets[bktIdx];
			if (!vma.Readable(bktPtr, 16)) continue;

			uint32_t entCnt = *(const uint32_t*)(bktPtr + 4);
			uint64_t entArr = *(const uint64_t*)(bktPtr + 8);
			if (entCnt == 0 || entCnt > 256u || !vma.Readable(entArr, (uint64_t)entCnt * 8ull)) continue;

			const uint32_t* ents = (const uint32_t*)entArr;
			for (int k = (int)entCnt - 1; k >= 0 && n < maxSlots; k--) {
				uint32_t raw = ents[k * 2 + 1];
				if ((~raw & 0x0FFFFFFFu) == 0u) raw = 0x0FFFFFFFu;
				uint32_t slot = ((raw - baseIdx) & 0x3FFFFFu) | genBits;
				// Deduplicate
				bool dup = false;
				for (int j = 0; j < n; j++) {
					if (outSlots[j] == slot) { dup = true; break; }
				}
				if (!dup) outSlots[n++] = slot;
			}
		}
		return n;
	}

	// Pure read-only lookup via GTA VI's native AVX2 TextLookupSlot (0x8BE9B30), called under TextStoreLock!
	const char* LookupGxtStringLocked(const uint32_t* slots, int nSlots, uint32_t hash)
	{
		if (hash == 0 || nSlots <= 0) return nullptr;
		auto lookupFn = Detail::Fn<TextLookupSlotFn_t>(Offsets::TextLookupSlot);
		for (int i = 0; i < nSlots; i++) {
			void* eptr = lookupFn(slots[i], hash);
			if (eptr) {
				const char* s = *(const char* const*)((const uint8_t*)eptr + 8);
				if (s) return s;
			}
		}
		return nullptr;
	}

	// Classify a live GTA VI CBlip into a Quick GPS NavCat + role label
	bool ClassifyBlip(uint32_t stHash, uint32_t baseHash, uint32_t h110, uint32_t col,
		float distM, int activeProtag, const char* cleanName, uint8_t* outCat, const char** outDefaultPlace)
	{
		*outDefaultPlace = "Leonida";

		// 1. Personal Vehicles — filter out the OTHER protagonist's car!
		if (stHash == 0x682549AAu || h110 == 0x4F71C8A6u) {
			if (activeProtag == 1 && ContainsCI(cleanName, "Lucia")) return false;
			if (activeProtag == 2 && ContainsCI(cleanName, "Jason")) return false;
			*outCat = NAV_CAT_VEHICLE;
			*outDefaultPlace = "Personal Ride";
			return true;
		}

		// 2. Protagonist / Partner blip: never show your own white blip or partner standing next to you
		if (stHash == 0xD2CB22A7u || h110 == 0xAC7F7B9Fu) {
			if (col == 0xFFF9F9F9u || distM < 45.0f) return false;
			if (activeProtag == 1 && ContainsCI(cleanName, "Jason")) return false;
			if (activeProtag == 2 && ContainsCI(cleanName, "Lucia")) return false;
			*outCat = NAV_CAT_MISSION;
			*outDefaultPlace = "Partner";
			return true;
		}

		// 3. Mod Shops, Pay 'n' Spray, Auto Garages & Off-Road
		if (stHash == 0x40523E2Eu || stHash == 0x79B23F08u || stHash == 0x81D65F88u ||
			stHash == 0x483BBFABu || stHash == 0x4FDC4A20u || stHash == 0x0F7779E7u ||
			h110 == 0xA7BCE98Fu) {
			*outCat = NAV_CAT_MODSHOP;
			*outDefaultPlace = (stHash == 0x40523E2Eu) ? "Pay 'n' Spray" : "Auto Shop";
			return true;
		}

		// 4. Safehouses & Motels
		if (stHash == 0x9386A142u || stHash == 0x2ACF9578u || h110 == 0xFC265F46u) {
			*outCat = NAV_CAT_SAFEHOUSE;
			*outDefaultPlace = "Safehouse";
			return true;
		}

		// 5. Gun Shops & Shooting Ranges
		if (stHash == 0x66DB6F9Du || stHash == 0x018AF01Du) {
			*outCat = NAV_CAT_AMMU;
			*outDefaultPlace = (stHash == 0x018AF01Du) ? "Shooting Range" : "Gun Supply";
			return true;
		}

		// 6. Gas Stations & EV Chargers
		if (stHash == 0x6A226E4Eu || stHash == 0x9E25E68Du) {
			*outCat = NAV_CAT_GAS;
			*outDefaultPlace = (stHash == 0x9E25E68Du) ? "EV Charger" : "Gas Station";
			return true;
		}

		// 7. Barber & Tattoo Parlors
		if (stHash == 0x93B89D7Cu || stHash == 0xB634C66Cu) {
			*outCat = NAV_CAT_BARBER;
			*outDefaultPlace = (stHash == 0xB634C66Cu) ? "Tattoo Parlor" : "Barber Shop";
			return true;
		}

		// 8. Clothing, Thrift, Sport & Gift Shops
		if (stHash == 0xB6F0D362u || stHash == 0x65FAEDADu || stHash == 0x31E11456u ||
			stHash == 0x3B82B0C7u || stHash == 0xF33EC03Au) {
			*outCat = NAV_CAT_CLOTHING;
			*outDefaultPlace = "Apparel & Gear";
			return true;
		}

		// 9. Pawn, Jewelry, 24/7, Liquor, Electronics & ATM
		if (stHash == 0x6A1DF6ABu || stHash == 0x9AF6BE37u || stHash == 0xB3BC59B5u ||
			stHash == 0x48B01986u || stHash == 0xD78F60F5u || stHash == 0x51B0943Eu ||
			stHash == 0xB3A91E6Du || h110 == 0x1F5E72FDu) {
			*outCat = NAV_CAT_STORE;
			if (stHash == 0x6A1DF6ABu || stHash == 0x9AF6BE37u || stHash == 0xB3BC59B5u) *outDefaultPlace = "Pawn & Jewelry";
			else if (stHash == 0xD78F60F5u) *outDefaultPlace = "Liquor Store";
			else if (stHash == 0x51B0943Eu) *outDefaultPlace = "Electronics";
			else if (stHash == 0xB3A91E6Du) *outDefaultPlace = "Cash ATM";
			else *outDefaultPlace = "24/7 Market";
			return true;
		}

		// 10. Street Races, Trials & Activities
		if (stHash == 0x65AC0C8Eu || stHash == 0x306259FBu || stHash == 0x05EAE21Eu ||
			stHash == 0xEA1316FDu || stHash == 0xAE979184u || stHash == 0x9BC02FAAu ||
			stHash == 0x7FEC961Bu || stHash == 0x9FB3E473u || stHash == 0x7AE756E4u ||
			stHash == 0x2466D4D8u) {
			*outCat = NAV_CAT_RACE;
			*outDefaultPlace = "Track & Event";
			return true;
		}

		// 11. Nightclubs, Cabarets, Bars & Dining
		if (stHash == 0x202EDEDFu || stHash == 0xE23EAEDCu || stHash == 0x7602FCD1u ||
			stHash == 0xA0363997u || stHash == 0xFBE40359u || stHash == 0x944EC65Du ||
			stHash == 0x5EB74940u || stHash == 0x881D1193u || stHash == 0x849B1D6Fu ||
			stHash == 0xD64E1F39u) {
			*outCat = NAV_CAT_CLUB;
			if (stHash == 0x202EDEDFu || stHash == 0xE23EAEDCu) *outDefaultPlace = "Nightclub";
			else if (stHash == 0x7602FCD1u || stHash == 0xA0363997u || stHash == 0xFBE40359u) *outDefaultPlace = "Bar & Lounge";
			else *outDefaultPlace = "Food & Drink";
			return true;
		}

		// 12. Dynamic keyword matching for newly unlocked Hospitals, Helipads, Marinas, etc.
		if (cleanName && cleanName[0]) {
			if (ContainsCI(cleanName, "hospital") || ContainsCI(cleanName, "medical") || ContainsCI(cleanName, "clinic")) {
				*outCat = NAV_CAT_HOSPITAL; *outDefaultPlace = "Medical Center"; return true;
			}
			if (ContainsCI(cleanName, "helipad") || ContainsCI(cleanName, "airport") || ContainsCI(cleanName, "airfield") || ContainsCI(cleanName, "hangar")) {
				*outCat = NAV_CAT_HELIPAD; *outDefaultPlace = "Airfield"; return true;
			}
			if (ContainsCI(cleanName, "marina") || ContainsCI(cleanName, "harbor") || ContainsCI(cleanName, "yacht") || ContainsCI(cleanName, "dock")) {
				*outCat = NAV_CAT_MARINA; *outDefaultPlace = "Waterfront"; return true;
			}
			if ((ContainsCI(cleanName, "motel") || ContainsCI(cleanName, "safehouse") || ContainsCI(cleanName, "apartment") || ContainsCI(cleanName, "hideout"))
				&& !ContainsCI(cleanName, "construction")) {
				*outCat = NAV_CAT_SAFEHOUSE; *outDefaultPlace = "Safehouse"; return true;
			}
			if (ContainsCI(cleanName, "spray") || ContainsCI(cleanName, "garage") || ContainsCI(cleanName, "auto") || ContainsCI(cleanName, "customs")) {
				*outCat = NAV_CAT_MODSHOP; *outDefaultPlace = "Auto Shop"; return true;
			}
			if (ContainsCI(cleanName, "gun") || ContainsCI(cleanName, "ammu") || ContainsCI(cleanName, "weapon")) {
				*outCat = NAV_CAT_AMMU; *outDefaultPlace = "Gun Supply"; return true;
			}
			if (ContainsCI(cleanName, "gas") || ContainsCI(cleanName, "fuel")) {
				*outCat = NAV_CAT_GAS; *outDefaultPlace = "Gas Station"; return true;
			}
			if (ContainsCI(cleanName, "barber") || ContainsCI(cleanName, "tattoo") || ContainsCI(cleanName, "salon")) {
				*outCat = NAV_CAT_BARBER; *outDefaultPlace = "Style Shop"; return true;
			}
			if (ContainsCI(cleanName, "race") || ContainsCI(cleanName, "trial") || ContainsCI(cleanName, "stunt")) {
				*outCat = NAV_CAT_RACE; *outDefaultPlace = "Street Event"; return true;
			}
			if (ContainsCI(cleanName, "club") || ContainsCI(cleanName, "cabaret") || ContainsCI(cleanName, "bar")) {
				*outCat = NAV_CAT_CLUB; *outDefaultPlace = "Nightlife"; return true;
			}
			if (ContainsCI(cleanName, "pawn") || ContainsCI(cleanName, "jewelry") || ContainsCI(cleanName, "liquor")) {
				*outCat = NAV_CAT_STORE; *outDefaultPlace = "Local Shop"; return true;
			}
		}

		// 13. Missions, Strangers & Criminal Compounds
		if (baseHash == 0xF888671Cu || h110 == 0xD747071Fu || h110 == 0xB73EA7D6u || h110 == 0x59F93835u) {
			if ((!cleanName || !cleanName[0]) && col != 0xFFA674FFu) return false;
			*outCat = NAV_CAT_MISSION;
			*outDefaultPlace = (h110 == 0x59F93835u) ? "Criminal Compound" : "Story Mission";
			return true;
		}

		return false;
	}

	void AddSpotToCat(NavCatState& cs, const char* name, const char* place,
		float x, float y, float z, float dist, uint8_t prio = 0)
	{
		auto sortKey = [](const NavSpot& s) -> float {
			return s.distM + (s.cat == NAV_CAT_MISSION && strcmp(s.place, "Criminal Compound") == 0 ? 50000.0f : 0.0f);
		};
		float myKey = dist + (prio == 0 && cs.cat == NAV_CAT_MISSION && place && strcmp(place, "Criminal Compound") == 0 ? 50000.0f : 0.0f);

		NavSpot sp = {};
		snprintf(sp.name, sizeof(sp.name), "%s", name ? name : cs.label);
		snprintf(sp.place, sizeof(sp.place), "%s", place ? place : "");
		sp.x = x;
		sp.y = y;
		sp.z = z;
		sp.distM = dist;
		sp.cat = cs.cat;
		sp.valid = true;

		// Insertion sort ascending by priority + exact SSE Euclidean distance (closest first)
		int pos = cs.spotCount;
		if (pos >= kNavMaxSpotsPerCat) {
			if (myKey >= sortKey(cs.spots[kNavMaxSpotsPerCat - 1])) return;
			pos = kNavMaxSpotsPerCat - 1;
		} else {
			cs.spotCount++;
		}
		while (pos > 0 && sortKey(cs.spots[pos - 1]) > myKey) {
			cs.spots[pos] = cs.spots[pos - 1];
			pos--;
		}
		cs.spots[pos] = sp;
	}

	void InitCatSlots(NavCatState out[NAV_CAT_COUNT])
	{
		for (int i = 0; i < NAV_CAT_COUNT; i++) {
			memset(&out[i], 0, sizeof(out[i]));
			out[i].cat = kCatMeta[i].cat;
			out[i].group = kCatMeta[i].group;
			out[i].icon = kCatMeta[i].icon;
			out[i].accentRgb[0] = kCatMeta[i].r;
			out[i].accentRgb[1] = kCatMeta[i].g;
			out[i].accentRgb[2] = kCatMeta[i].b;
			snprintf(out[i].label, sizeof(out[i].label), "%s", kCatMeta[i].label);
		}
	}

	int ScanNativeMiniMapBlips(NavCatState cats[NAV_CAT_COUNT], float px, float py, LocalVmaCache& vma, int* outSlotCount)
	{
		if (outSlotCount) *outSlotCount = 0;
		if (Offsets::BlipPool == 0 || Offsets::BlipManager == 0) return 0;
		uint64_t base = Detail::g_base;

		uint64_t poolPtr = *(const volatile uint64_t*)(base + Offsets::BlipPool);
		uint64_t mgrPtr  = *(const volatile uint64_t*)(base + Offsets::BlipManager);
		if (!vma.Readable(poolPtr, 0x30) || !vma.Readable(mgrPtr, 0xDF0)) return 0;

		uint64_t arrPtr    = *(const uint64_t*)(poolPtr + 0x00);
		uint32_t stride    = *(const uint32_t*)(poolPtr + 0x08);
		uint32_t cap       = *(const uint32_t*)(poolPtr + 0x0C);
		uint64_t flagsPtr  = *(const uint64_t*)(poolPtr + 0x20);
		uint32_t activeMsk = *(const uint32_t*)(poolPtr + 0x28);
		if (stride < 0x150u || stride > 0x400u || cap == 0 || cap > 4096u) return 0;
		if (!vma.Readable(arrPtr, (uint64_t)cap * stride)) return 0;
		if (!vma.Readable(flagsPtr, (uint64_t)cap * 4ull)) return 0;

		const uint32_t* poolFlags = (const uint32_t*)flagsPtr;
		const uint32_t* visBits   = (const uint32_t*)(mgrPtr + 0xA98);

		// Hold GTA VI's recursive TextStoreLock while reading live mounted GXT2 tables — zero streaming race!
		AcquireTextLock();
		uint32_t gxtSlots[160];
		int nSlots = CollectActiveGxtSlotsLocked(gxtSlots, 160, vma);
		if (outSlotCount) *outSlotCount = nSlots;

		// Pass 1: Detect active protagonist (1=Jason, 2=Lucia) from the live white player blip
		int activeProtag = 0;
		float bestProtagDist = 120.0f;
		for (uint32_t i = 0; i < cap; i++) {
			if (!(visBits[i >> 5] & (1u << (i & 31)))) continue;
			if ((~poolFlags[i] & activeMsk) != 0) continue;
			const uint8_t* blip = (const uint8_t*)(arrPtr + (uint64_t)i * stride);
			if (blip[0x14A] != 0) continue;
			uint32_t stHash = *(const uint32_t*)(blip + 0x100);
			uint32_t h110   = *(const uint32_t*)(blip + 0x110);
			if (stHash != 0xD2CB22A7u && h110 != 0xAC7F7B9Fu) continue;
			float bx = *(const float*)(blip + 0xD0);
			float by = *(const float*)(blip + 0xD4);
			float d = Detail::FastSqrt((bx - px) * (bx - px) + (by - py) * (by - py));
			uint32_t col = *(const uint32_t*)(blip + 0xF0);
			if (col == 0xFFF9F9F9u || d < bestProtagDist) {
				uint32_t gxtHash = *(const uint32_t*)(blip + 0xC8);
				const char* nm = LookupGxtStringLocked(gxtSlots, nSlots, gxtHash);
				if (!nm) {
					uint64_t sp = *(const uint64_t*)(blip + 0xE0);
					if (sp >= 0x100000ull && vma.Readable(sp, 0x48)) {
						nm = LookupGxtStringLocked(gxtSlots, nSlots, *(const uint32_t*)(sp + 0x40));
					}
				}
				if (nm) {
					if (ContainsCI(nm, "Jason")) { activeProtag = 1; bestProtagDist = d; if (col == 0xFFF9F9F9u) break; }
					else if (ContainsCI(nm, "Lucia")) { activeProtag = 2; bestProtagDist = d; if (col == 0xFFF9F9F9u) break; }
				}
			}
		}

		// Pass 2: Classify all active visible world-map blips and copy localized names while locked
		int added = 0;
		for (uint32_t i = 0; i < cap; i++) {
			if (!(visBits[i >> 5] & (1u << (i & 31)))) continue;
			if ((~poolFlags[i] & activeMsk) != 0) continue;

			const uint8_t* blip = (const uint8_t*)(arrPtr + (uint64_t)i * stride);
			if (blip[0x14A] != 0) continue;

			float bx = *(const float*)(blip + 0xD0);
			float by = *(const float*)(blip + 0xD4);
			float bz = *(const float*)(blip + 0xD8);
			if (!(bx > -20000.0f && bx < 20000.0f && by > -20000.0f && by < 20000.0f)) continue;
			if (bx > -1.0f && bx < 1.0f && by > -1.0f && by < 1.0f) continue;

			uint32_t col = *(const uint32_t*)(blip + 0xF0);
			if (col == 0xFF404040u) continue;

			float dx = bx - px;
			float dy = by - py;
			float dist = Detail::FastSqrt(dx * dx + dy * dy);

			uint32_t stHash = *(const uint32_t*)(blip + 0x100);
			uint32_t h110   = *(const uint32_t*)(blip + 0x110);
			uint32_t baseHash = 0;
			uint32_t styleGxtHash = 0;
			uint64_t stylePtr = *(const uint64_t*)(blip + 0xE0);
			if (stylePtr >= 0x100000ull && vma.Readable(stylePtr, 0x60)) {
				styleGxtHash = *(const uint32_t*)(stylePtr + 0x40);
				baseHash     = *(const uint32_t*)(stylePtr + 0x54);
			}

			const char* rawName = nullptr;
			uint64_t customStr = *(const uint64_t*)(blip + 0xC0);
			if (customStr >= 0x100000ull && vma.Readable(customStr, 2)) {
				rawName = (const char*)customStr;
			} else {
				uint32_t gxtHash = *(const uint32_t*)(blip + 0xC8);
				if (gxtHash != 0) rawName = LookupGxtStringLocked(gxtSlots, nSlots, gxtHash);
				if (!rawName && styleGxtHash != 0) rawName = LookupGxtStringLocked(gxtSlots, nSlots, styleGxtHash);
			}

			char clean[64];
			SanitizeGxtText(rawName, clean, (int)sizeof(clean));
			const char* displayClean = clean;
			if (strstr(displayClean, "Mission Blip: ") == displayClean && displayClean[14] != 0) {
				displayClean += 14;
			}

			uint8_t cat = NAV_CAT_COUNT;
			const char* defaultPlace = "Leonida";
			if (!ClassifyBlip(stHash, baseHash, h110, col, dist, activeProtag, displayClean, &cat, &defaultPlace)) continue;
			if (cat >= NAV_CAT_COUNT) continue;

			char nameBuf[40];
			char placeBuf[32];
			if (displayClean[0]) {
				snprintf(nameBuf, sizeof(nameBuf), "%s", displayClean);
				snprintf(placeBuf, sizeof(placeBuf), "%s", defaultPlace);
			} else {
				snprintf(nameBuf, sizeof(nameBuf), "%s", defaultPlace);
				snprintf(placeBuf, sizeof(placeBuf), "Leonida");
			}

			uint8_t prio = (baseHash == 0xF888671Cu && col == 0xFFA674FFu) ? 1u : 0u;
			AddSpotToCat(cats[cat], nameBuf, placeBuf, bx, by, bz, dist, prio);
			added++;
		}
		ReleaseTextLock();
		return added;
	}

	bool NativeWaypointIsActive(LocalVmaCache& vma)
	{
		if (Offsets::WaypointMgr == 0) return false;
		uint64_t wpMgr = *(const volatile uint64_t*)(Detail::g_base + Offsets::WaypointMgr);
		if (!vma.Readable(wpMgr, 0x30)) return false;
		uint64_t blip = *(const volatile uint64_t*)(wpMgr + 0x08);
		uint8_t pending = *(const volatile uint8_t*)(wpMgr + 0x2E);
		return (blip != 0) || (pending != 0);
	}
}

const char* NavGroupName(uint8_t group)
{
	return (group < NAV_GRP_COUNT) ? kGroupNames[group] : "ALL";
}

void SetNavActive(bool active)
{
	bool prev = s_navActive.load();
	s_navActive.store(active);
	if (active && !prev) {
		s_forceScan.store(true);
	}
}

void QueueWaypoint(float x, float y, float z, uint8_t /*cat*/, uint8_t /*icon*/,
	const uint8_t /*accentRgb*/[3], const char* name, const char* /*place*/)
{
	s_pendingWp.x = x;
	s_pendingWp.y = y;
	s_pendingWp.z = z;
	snprintf(s_pendingWp.name, sizeof(s_pendingWp.name), "%s", name ? name : "Waypoint");
	Queue(Op::SetWaypoint);
}

void QueueClearWaypoint()
{
	Queue(Op::ClearWaypoint);
}

void GetNavSnapshot(NavSnapshot* out)
{
	if (!out) return;
	int idx = s_navFront.load();
	*out = s_navBuf[idx];
}

namespace Detail {

void ApplyQueuedWaypoint(uint8_t* ped, uint8_t* veh)
{
	float px = g_status.posXf, py = g_status.posYf;
	float dx = s_pendingWp.x - px;
	float dy = s_pendingWp.y - py;
	float dist = FastSqrt(dx * dx + dy * dy);
	bool nativeOk = false;

	if (Offsets::SetNewWaypoint != 0 && Offsets::WaypointMgr != 0) {
		void* wpMgr = *(void* volatile*)(g_base + Offsets::WaypointMgr);
		if (wpMgr && Readable((uint64_t)wpMgr, 0x40)) {
			PhysLock();
			if (Offsets::MapScriptFlag != 0) {
				*(volatile uint8_t*)(g_base + Offsets::MapScriptFlag) = 1;
			}
			__m128 xy = _mm_set_ps(0.0f, 0.0f, s_pendingWp.y, s_pendingWp.x);
			Fn<SetWaypointFn_t>(Offsets::SetNewWaypoint)(wpMgr, nullptr, xy, s_pendingWp.z);
			PhysUnlock();
			nativeOk = true;
		}
	}
	(void)ped; (void)veh;
	Log("qgps: route -> %s (%d, %d) dist=%dm native=%d",
		s_pendingWp.name, (int)s_pendingWp.x, (int)s_pendingWp.y, (int)dist, nativeOk ? 1 : 0);
}

void ApplyClearWaypoint()
{
	if (Offsets::ClearWaypoint != 0 && Offsets::WaypointMgr != 0) {
		void* wpMgr = *(void* volatile*)(g_base + Offsets::WaypointMgr);
		if (wpMgr && Readable((uint64_t)wpMgr, 0x40)) {
			PhysLock();
			if (Offsets::MapScriptFlag != 0) {
				*(volatile uint8_t*)(g_base + Offsets::MapScriptFlag) = 1;
			}
			Fn<ClearWaypointFn_t>(Offsets::ClearWaypoint)(wpMgr, 0, 0, 0);
			PhysUnlock();
		}
	}
	if (s_navActive.load()) s_forceScan.store(true);
	Log("qgps: route cleared");
}

void TickNav(uint8_t* ped, uint8_t* veh, uint64_t now)
{
	// Zero background overhead while closed AND zero periodic re-scanning while open:
	// Scans ONCE cleanly right when the player opens Quick GPS!
	(void)now;
	if (!s_navActive.load()) return;
	if (!s_forceScan.load()) return;
	s_forceScan.store(false);

	LocalVmaCache vma;
	g_status.vehDamaged = (g_status.inVeh && veh) ? IsVehicleDamaged(veh) : false;

	float px = g_status.posXf;
	float py = g_status.posYf;

	NavCatState tmpCats[NAV_CAT_COUNT];
	InitCatSlots(tmpCats);

	// 1. Live native CBlip pool + locked active GXT2 lookup (zero stale pointers!)
	int gxtSlots = 0;
	int nativeBlips = ScanNativeMiniMapBlips(tmpCats, px, py, vma, &gxtSlots);

	// 2. Personal / Spawned / Driven Vehicle (never route to partner's car or traffic while already driving!)
	{
		NavCatState& vCat = tmpCats[NAV_CAT_VEHICLE];
		uint8_t* spawned = g_lastSpawnHandle ? ResolveEntityHandle(g_lastSpawnHandle) : nullptr;
		if (spawned && spawned != veh) {
			float vx, vy, vz;
			GetEntityWorldPos(spawned, &vx, &vy, &vz);
			float d = FastSqrt((vx - px) * (vx - px) + (vy - py) * (vy - py));
			AddSpotToCat(vCat, "Last Spawned Ride", "Vice Suite Spawner", vx, vy, vz, d);
		}
		if (!g_status.inVeh && veh && vma.Readable((uint64_t)veh, 0xA0) && veh != spawned) {
			float vx, vy, vz;
			GetEntityWorldPos(veh, &vx, &vy, &vz);
			float d = FastSqrt((vx - px) * (vx - px) + (vy - py) * (vy - py));
			AddSpotToCat(vCat, "Last Driven Ride", "Recent Vehicle", vx, vy, vz, d);
		}
		if (!g_status.inVeh && vCat.spotCount == 0) {
			VehEntry nearby[12];
			int nVeh = CollectNearbyVehicles(ped, veh, 260.0f * 260.0f, nearby, 12);
			int best = -1;
			float bestD = 1e30f;
			for (int i = 0; i < nVeh; i++) {
				if (!nearby[i].ent || nearby[i].ent == spawned || nearby[i].ent == veh) continue;
				if (nearby[i].distSq < bestD) { bestD = nearby[i].distSq; best = i; }
			}
			if (best >= 0) {
				float vx, vy, vz;
				GetEntityWorldPos(nearby[best].ent, &vx, &vy, &vz);
				float d = FastSqrt((vx - px) * (vx - px) + (vy - py) * (vy - py));
				AddSpotToCat(vCat, "Nearest Vehicle", "Street Traffic", vx, vy, vz, d);
			}
		}
	}

	// 3. Persistent Saved Bookmarks (PinStore Slots 1..5)
	{
		NavCatState& sCat = tmpCats[NAV_CAT_SAVED];
		for (int i = 0; i < PinStore::kMaxSavedLocs; i++) {
			PinStore::SavedLocation loc;
			if (!PinStore::GetSavedLocation(i, &loc)) continue;
			char nm[32];
			snprintf(nm, sizeof(nm), "Saved Slot %d", i + 1);
			float d = FastSqrt((loc.x - px) * (loc.x - px) + (loc.y - py) * (loc.y - py));
			AddSpotToCat(sCat, nm, "Leonida Bookmark", loc.x, loc.y, loc.z, d);
		}
	}

	int front = s_navFront.load();
	int back = 1 - front;
	NavSnapshot& dst = s_navBuf[back];
	memset(&dst, 0, sizeof(dst));
	dst.nativeBlipsReady = (Offsets::BlipPool != 0 && nativeBlips > 0);
	dst.nativeWaypointReady = (Offsets::SetNewWaypoint != 0 && Offsets::WaypointMgr != 0);
	dst.nativeWaypointActive = NativeWaypointIsActive(vma);
	int outCnt = 0;
	for (int i = 0; i < NAV_CAT_COUNT; i++) {
		if (tmpCats[i].spotCount > 0) {
			dst.cats[outCnt++] = tmpCats[i];
		}
	}
	dst.catCount = outCnt;
	dst.rev = ++s_navRev;
	s_navFront.store(back);

	if (!s_loggedNativeScan && nativeBlips > 0) {
		s_loggedNativeScan = true;
		Log("qgps: native scan ready - %d blips across %d cats (gxt=%d live slots)",
			nativeBlips, outCnt, gxtSlots);
	}
}

} // namespace Detail
} // namespace Engine
