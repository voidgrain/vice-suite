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

	// Persistent VMA cache that handles both committed flexible heap and PS5 direct/aux streaming memory
	// (0x804..0x806 where isDirectMemory/isMapped is set instead of isCommitted). Keeps syscalls near zero.
	struct VmaRange {
		uint64_t start;
		uint64_t end;
	};

	struct VmaCache {
		static constexpr int kCap = 64;
		VmaRange ranges[kCap];
		int count;

		void Reset() { count = 0; }

		// PS5 maps GTA VI's GXT2 (aux) direct streaming memory at 0x80000000000..0x8FFFFFFFFFF,
		// which is CPU-readable RW memory (used directly by 0x8BE9B30) but rejected by sceKernelVirtualQuery.
		static bool IsAuxDirect(uint64_t addr, uint64_t len)
		{
			return addr >= 0x80000000000ull && addr + len > addr && addr + len <= 0x90000000000ull;
		}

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
			if (count < kCap) {
				ranges[count++] = { s, e };
			} else {
				ranges[(int)((addr >> 16) % (uint64_t)kCap)] = { s, e };
			}
			return true;
		}

		bool ReadableOrAux(uint64_t addr, uint64_t len)
		{
			if (IsAuxDirect(addr, len)) return true;
			return Readable(addr, len);
		}
	};

	struct GxtTable {
		uint32_t nbuckets;
		uint64_t buckets;
	};

	// Double-buffered lock-free snapshot (game thread writes back, UI reads front)
	NavSnapshot s_navBuf[2] = {};
	std::atomic<int> s_navFront{0};
	std::atomic<bool> s_navActive{false};
	std::atomic<bool> s_forceScan{false};
	uint32_t s_navRev = 0;

	PendingWaypoint s_pendingWp = {};

	VmaCache s_vma = {};
	GxtTable s_gxtTables[64] = {};
	int s_gxtTableCount = 0;
	uint64_t s_cachedGxtArrPtr = 0;
	uint64_t s_cachedBlipArrPtr = 0;
	uint64_t s_lastGxtRefreshMs = 0;
	uint64_t s_lastScanMs = 0;
	bool s_loggedNativeScan = false;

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

	// Sanitize GXT2 UTF-8 text into clean printable ASCII (strips ~tags~ and converts smart punctuation)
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

	// Collect loaded GXT2 Swiss-tables (sorted largest first so main English table hits on probe #1)
	void RefreshGxtTables(uint64_t now)
	{
		if (Offsets::TextStoreArr == 0) { s_gxtTableCount = 0; return; }
		uint64_t base = Detail::g_base;
		uint64_t arrPtr = *(const volatile uint64_t*)(base + Offsets::TextStoreArr);
		uint32_t stride = *(const volatile uint32_t*)(base + Offsets::TextStoreArr + 0x08);
		uint32_t cap    = *(const volatile uint32_t*)(base + Offsets::TextStoreArr + 0x0C);
		uint64_t bmpPtr = *(const volatile uint64_t*)(base + Offsets::TextStoreArr + 0x20);
		if (stride < 8 || stride > 64 || cap == 0 || cap > 8192) return;

		// Reuse cached table list for 30s if the store backing array hasn't moved
		if (s_gxtTableCount > 0 && arrPtr == s_cachedGxtArrPtr && (now - s_lastGxtRefreshMs) < 30000u) {
			return;
		}
		if (arrPtr != s_cachedGxtArrPtr) {
			s_vma.Reset();
			s_cachedGxtArrPtr = arrPtr;
		}
		if (!s_vma.Readable(arrPtr, (uint64_t)cap * stride)) return;
		if (!s_vma.Readable(bmpPtr, (cap + 7u) / 8u)) return;

		const uint8_t* bmp = (const uint8_t*)bmpPtr;
		int n = 0;
		for (uint32_t i = 0; i < cap && n < 64; i++) {
			if (!(bmp[i >> 3] & (1u << (i & 7)))) continue;
			uint64_t p0 = *(const uint64_t*)(arrPtr + (uint64_t)i * stride);
			if (p0 < 0x100000ull || !s_vma.Readable(p0, 8)) continue;
			uint64_t p1 = *(const uint64_t*)p0;
			if ((p1 & 7ull) != 0 || !s_vma.ReadableOrAux(p1, 16)) continue;
			uint32_t nb = *(const uint32_t*)p1;
			uint64_t bptr = *(const uint64_t*)(p1 + 8);
			if (nb == 0 || nb > 65536u || (nb & (nb - 1u)) != 0) continue;
			if ((bptr & 7ull) != 0 || !s_vma.ReadableOrAux(bptr, (uint64_t)nb * 0x110ull)) continue;
			s_gxtTables[n++] = { nb, bptr };
		}
		// Insertion sort descending by nbuckets (largest tables probed first)
		for (int i = 1; i < n; i++) {
			GxtTable key = s_gxtTables[i];
			int j = i - 1;
			while (j >= 0 && s_gxtTables[j].nbuckets < key.nbuckets) {
				s_gxtTables[j + 1] = s_gxtTables[j];
				j--;
			}
			s_gxtTables[j + 1] = key;
		}
		s_gxtTableCount = n;
		s_lastGxtRefreshMs = now;
	}

	const char* LookupGxtString(uint32_t hash)
	{
		if (hash == 0 || s_gxtTableCount <= 0) return nullptr;
		uint8_t h2 = (uint8_t)(hash & 0x7Fu);
		for (int t = 0; t < s_gxtTableCount; t++) {
			uint32_t nb = s_gxtTables[t].nbuckets;
			uint32_t mask = nb - 1u;
			uint64_t base = s_gxtTables[t].buckets;
			uint32_t b = (hash >> 7) & mask;
			for (uint32_t step = 0; step < nb; step++) {
				const uint8_t* bucket = (const uint8_t*)(base + (uint64_t)b * 0x110ull);
				bool hasEmpty = false;
				for (int s = 0; s < 16; s++) {
					uint8_t ctrl = bucket[s];
					if (ctrl == h2) {
						const uint8_t* ent = bucket + 16 + s * 16;
						if (*(const uint32_t*)ent == hash) {
							uint64_t eptr = *(const uint64_t*)(ent + 8);
							if (!s_vma.ReadableOrAux(eptr, 16)) return nullptr;
							uint64_t sptr = *(const uint64_t*)(eptr + 8);
							if (!s_vma.ReadableOrAux(sptr, 2)) return nullptr;
							return (const char*)sptr;
						}
					} else if (ctrl == 0x80u) {
						hasEmpty = true;
					}
				}
				if (hasEmpty) break;
				b = (b + 1u) & mask;
			}
		}
		return nullptr;
	}

	// Classify a live GTA VI CBlip into a Quick GPS NavCat + fallback name
	bool ClassifyBlip(uint32_t stHash, uint32_t baseHash, uint32_t h110, uint32_t col,
		float distM, const char* cleanName, uint8_t* outCat, const char** outDefaultPlace)
	{
		*outDefaultPlace = "Leonida";

		// 1. Personal Vehicles (Jason's Vehicle / Lucia's Vehicle)
		if (stHash == 0x682549AAu || h110 == 0x4F71C8A6u) {
			*outCat = NAV_CAT_VEHICLE;
			*outDefaultPlace = "Personal Ride";
			return true;
		}

		// 2. Partner protagonist (skip if standing/riding right next to the player!)
		if (stHash == 0xD2CB22A7u || h110 == 0xAC7F7B9Fu) {
			if (distM < 35.0f) return false;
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
		// Pack priority into sort key via effective distance (priority spots sort before lower-priority spots)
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

		// Insertion sort ascending by priority + distance (keeps closest real Story Missions at #1)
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

	int ScanNativeMiniMapBlips(NavCatState cats[NAV_CAT_COUNT], float px, float py, uint64_t now)
	{
		if (Offsets::BlipPool == 0 || Offsets::BlipManager == 0) return 0;
		uint64_t base = Detail::g_base;

		uint64_t poolPtr = *(const volatile uint64_t*)(base + Offsets::BlipPool);
		uint64_t mgrPtr  = *(const volatile uint64_t*)(base + Offsets::BlipManager);
		if (!s_vma.Readable(poolPtr, 0x30) || !s_vma.Readable(mgrPtr, 0xDF0)) return 0;

		uint64_t arrPtr    = *(const uint64_t*)(poolPtr + 0x00);
		uint32_t stride    = *(const uint32_t*)(poolPtr + 0x08);
		uint32_t cap       = *(const uint32_t*)(poolPtr + 0x0C);
		uint64_t flagsPtr  = *(const uint64_t*)(poolPtr + 0x20);
		uint32_t activeMsk = *(const uint32_t*)(poolPtr + 0x28);
		if (stride < 0x150u || stride > 0x400u || cap == 0 || cap > 4096u) return 0;
		if (arrPtr != s_cachedBlipArrPtr) {
			s_vma.Reset();
			s_cachedBlipArrPtr = arrPtr;
			s_gxtTableCount = 0;
		}
		if (!s_vma.Readable(arrPtr, (uint64_t)cap * stride)) return 0;
		if (!s_vma.Readable(flagsPtr, (uint64_t)cap * 4ull)) return 0;

		RefreshGxtTables(now);

		const uint32_t* poolFlags = (const uint32_t*)flagsPtr;
		const uint32_t* visBits   = (const uint32_t*)(mgrPtr + 0xA98); // Layer L2: active visible world map blips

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
			if (stylePtr >= 0x100000ull && s_vma.Readable(stylePtr, 0x60)) {
				styleGxtHash = *(const uint32_t*)(stylePtr + 0x40);
				baseHash     = *(const uint32_t*)(stylePtr + 0x54);
			}

			// Resolve blip label: custom char* (+0xC0), live GXT2 hash (+0xC8), or style GXT2 fallback (+0x40)
			const char* rawName = nullptr;
			uint64_t customStr = *(const uint64_t*)(blip + 0xC0);
			if (customStr >= 0x100000ull && s_vma.Readable(customStr, 2)) {
				rawName = (const char*)customStr;
			} else {
				uint32_t gxtHash = *(const uint32_t*)(blip + 0xC8);
				if (gxtHash != 0) rawName = LookupGxtString(gxtHash);
				if (!rawName && styleGxtHash != 0) rawName = LookupGxtString(styleGxtHash);
			}

			char clean[64];
			SanitizeGxtText(rawName, clean, (int)sizeof(clean));
			const char* displayClean = clean;
			if (strstr(displayClean, "Mission Blip: ") == displayClean && displayClean[14] != 0) {
				displayClean += 14;
			}

			uint8_t cat = NAV_CAT_COUNT;
			const char* defaultPlace = "Leonida";
			if (!ClassifyBlip(stHash, baseHash, h110, col, dist, displayClean, &cat, &defaultPlace)) continue;
			if (cat >= NAV_CAT_COUNT) continue;

			// Keep full clean name ("Twist Wrist, Smash, Grab", "Mitchel Auto Center", "Guns Aplenty!")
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
		return added;
	}

	bool NativeWaypointIsActive()
	{
		if (Offsets::WaypointMgr == 0) return false;
		uint64_t wpMgr = *(const volatile uint64_t*)(Detail::g_base + Offsets::WaypointMgr);
		if (!s_vma.Readable(wpMgr, 0x30)) return false;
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
		if (wpMgr && s_vma.Readable((uint64_t)wpMgr, 0x40)) {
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
		if (wpMgr && s_vma.Readable((uint64_t)wpMgr, 0x40)) {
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
	// Zero background overhead while Quick GPS is closed (no syscalls, no pool scans, no copies)
	if (!s_navActive.load()) return;

	bool forced = s_forceScan.load();
	if (forced) s_forceScan.store(false);
	if (!forced && s_lastScanMs != 0 && (now - s_lastScanMs) < 1000u) return;
	s_lastScanMs = now;

	g_status.vehDamaged = (g_status.inVeh && veh) ? IsVehicleDamaged(veh) : false;

	float px = g_status.posXf;
	float py = g_status.posYf;

	NavCatState tmpCats[NAV_CAT_COUNT];
	InitCatSlots(tmpCats);

	// 1. Live native CBlip pool + cached GXT2 English localization
	int nativeBlips = ScanNativeMiniMapBlips(tmpCats, px, py, now);

	// 2. Personal / Last Spawned / Last Driven vehicle (only scan traffic pool if no personal car exists)
	{
		NavCatState& vCat = tmpCats[NAV_CAT_VEHICLE];
		uint8_t* spawned = g_lastSpawnHandle ? ResolveEntityHandle(g_lastSpawnHandle) : nullptr;
		if (spawned && spawned != veh) {
			float vx, vy, vz;
			GetEntityWorldPos(spawned, &vx, &vy, &vz);
			float d = FastSqrt((vx - px) * (vx - px) + (vy - py) * (vy - py));
			AddSpotToCat(vCat, "Last Spawned Ride", "Vice Suite Spawner", vx, vy, vz, d);
		}
		if (veh && !g_status.inVeh && s_vma.Readable((uint64_t)veh, 0xA0) && veh != spawned) {
			float vx, vy, vz;
			GetEntityWorldPos(veh, &vx, &vy, &vz);
			float d = FastSqrt((vx - px) * (vx - px) + (vy - py) * (vy - py));
			AddSpotToCat(vCat, "Last Driven Ride", "Recent Vehicle", vx, vy, vz, d);
		}
		if (vCat.spotCount == 0) {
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
	dst.nativeWaypointActive = NativeWaypointIsActive();
	dst.useMetric = (Offsets::MeasurementSystem != 0) &&
		(*(const volatile uint32_t*)(Detail::g_base + Offsets::MeasurementSystem) == 1u);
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
		Log("qgps: native scan ready - %d blips across %d cats (gxt=%d tables)",
			nativeBlips, outCnt, s_gxtTableCount);
	}
}

} // namespace Detail
} // namespace Engine
