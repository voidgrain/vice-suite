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
		{ NAV_CAT_STORE,     NAV_GRP_SHOPS,    Menu::ICON_BAG,       196, 181, 253, "Pawn & Store" },
		{ NAV_CAT_VEHICLE,   NAV_GRP_TRANSIT,  Menu::ICON_CAR,       125, 211, 252, "Personal Car" },
		{ NAV_CAT_CLOTHING,  NAV_GRP_SHOPS,    Menu::ICON_SHIRT,     249, 168, 212, "Clothing"     },
		{ NAV_CAT_GAS,       NAV_GRP_SERVICES, Menu::ICON_GAS,       253, 186, 116, "Gas Station"  },
		{ NAV_CAT_BARBER,    NAV_GRP_SHOPS,    Menu::ICON_SCISSORS,  165, 243, 252, "Barber"       },
		{ NAV_CAT_HOSPITAL,  NAV_GRP_SERVICES, Menu::ICON_HOSPITAL,  252, 165, 165, "Hospital"     },
		{ NAV_CAT_CLUB,      NAV_GRP_SHOPS,    Menu::ICON_MUSIC,     244, 114, 182, "Nightclub"    },
		{ NAV_CAT_RACE,      NAV_GRP_STORY,    Menu::ICON_FLAG,      253, 224,  71, "Street Race"  },
		{ NAV_CAT_HELIPAD,   NAV_GRP_TRANSIT,  Menu::ICON_AIRCRAFT,  147, 197, 253, "Helipad"      },
		{ NAV_CAT_MARINA,    NAV_GRP_TRANSIT,  Menu::ICON_BOAT,      103, 232, 249, "Marina"       },
		{ NAV_CAT_SAVED,     NAV_GRP_SAVED,    Menu::ICON_PIN,       230, 130, 164, "Saved Spot"   },
	};

	const char* const kGroupNames[NAV_GRP_COUNT] = {
		"STORY", "SERVICES", "SHOPS", "TRANSIT", "SAVED"
	};

	struct PendingWaypoint {
		float x, y, z;
		uint8_t cat;
		uint8_t icon;
		uint8_t accentRgb[3];
		char name[40];
		char place[32];
	};

	// Fast stack-local VMA cache so scanning ~230 blips + GXT2 tables makes < 10 syscalls total
	struct VmaRange {
		uint64_t start;
		uint64_t end;
	};

	struct VmaCache {
		VmaRange ranges[24];
		int count;

		VmaCache() : count(0) {}

		bool Readable(uint64_t addr, uint64_t len)
		{
			if (addr < 0x100000ull || len == 0 || addr + len < addr) return false;
			for (int i = 0; i < count; i++) {
				if (addr >= ranges[i].start && addr + len <= ranges[i].end) return true;
			}
			SceKernelVirtualQueryInfo info;
			if (sceKernelVirtualQuery((void*)addr, 0, &info, sizeof(info)) < 0) return false;
			if (!info.isCommitted || !(info.protection & SCE_KERNEL_PROT_CPU_READ)) return false;
			uint64_t s = (uint64_t)info.start;
			uint64_t e = (uint64_t)info.end;
			if (s > addr || e < addr + len) return false;
			if (count < 24) {
				ranges[count++] = { s, e };
			} else {
				ranges[(int)((addr >> 16) % 24u)] = { s, e };
			}
			return true;
		}
	};

	struct GxtTable {
		uint32_t nbuckets;
		uint64_t buckets;
	};

	// Double-buffered lock-free snapshot (game thread writes back, UI reads front)
	NavSnapshot s_navBuf[2] = {};
	std::atomic<int> s_navFront{0};
	uint32_t s_navRev = 0;

	ActiveRoute s_route = {};
	PendingWaypoint s_pendingWp = {};
	uint64_t s_routeSetMs = 0;

	char s_arrivalName[40] = {};
	std::atomic<uint32_t> s_arrivalWriteSeq{0};
	uint32_t s_arrivalReadSeq = 0;

	uint64_t s_lastScanMs = 0;
	uint64_t s_lastDmgCheckMs = 0;
	bool s_cachedVehDamaged = false;
	bool s_loggedNativeScan = false;

	// Fast freestanding atan2 in degrees (max error < 0.15 deg, zero libm dependency)
	float FastAtanDeg(float z)
	{
		float az = (z < 0.0f) ? -z : z;
		return z * (45.0f + 15.65f * (1.0f - az));
	}

	// Returns clockwise compass bearing in [0, 360): +Y = 0 (North), +X = 90 (East)
	float BearingDeg(float dx, float dy)
	{
		float ax = (dx < 0.0f) ? -dx : dx;
		float ay = (dy < 0.0f) ? -dy : dy;
		if (ax < 1e-5f && ay < 1e-5f) return 0.0f;

		float deg;
		if (ay >= ax) {
			deg = FastAtanDeg(dx / dy);
			if (dy < 0.0f) deg += 180.0f;
		} else {
			deg = 90.0f - FastAtanDeg(dy / dx);
			if (dx < 0.0f) deg += 180.0f;
		}
		while (deg < 0.0f) deg += 360.0f;
		while (deg >= 360.0f) deg -= 360.0f;
		return deg;
	}

	int16_t WrapRelDeg(float delta)
	{
		while (delta > 180.0f) delta -= 360.0f;
		while (delta < -180.0f) delta += 360.0f;
		int d = (int)(delta >= 0.0f ? (delta + 0.5f) : (delta - 0.5f));
		if (d > 180) d = 180;
		if (d < -180) d = -180;
		return (int16_t)d;
	}

	uint16_t EstimateEtaSec(float distM, int speedKmh)
	{
		float mps = 22.0f;
		float liveMps = (float)speedKmh * (1000.0f / 3600.0f);
		if (liveMps > 24.0f) mps = 22.0f * 0.5f + liveMps * 0.5f;
		if (mps > 65.0f) mps = 65.0f;
		int sec = (int)(distM / mps + 0.5f);
		if (sec < 3 && distM > 10.0f) sec = 3;
		if (sec > 3599) sec = 3599;
		return (uint16_t)sec;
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
	int CollectGxtTables(GxtTable* out, int maxTables, VmaCache& vma)
	{
		if (Offsets::TextStoreArr == 0) return 0;
		uint64_t base = Detail::g_base;
		uint64_t arrPtr = *(const volatile uint64_t*)(base + Offsets::TextStoreArr);
		uint32_t stride = *(const volatile uint32_t*)(base + Offsets::TextStoreArr + 0x08);
		uint32_t cap    = *(const volatile uint32_t*)(base + Offsets::TextStoreArr + 0x0C);
		uint64_t bmpPtr = *(const volatile uint64_t*)(base + Offsets::TextStoreArr + 0x20);
		if (stride < 8 || stride > 64 || cap == 0 || cap > 8192) return 0;
		if (!vma.Readable(arrPtr, (uint64_t)cap * stride)) return 0;
		if (!vma.Readable(bmpPtr, (cap + 7u) / 8u)) return 0;

		const uint8_t* bmp = (const uint8_t*)bmpPtr;
		int n = 0;
		for (uint32_t i = 0; i < cap && n < maxTables; i++) {
			if (!(bmp[i >> 3] & (1u << (i & 7)))) continue;
			uint64_t p0 = *(const uint64_t*)(arrPtr + (uint64_t)i * stride);
			if (!vma.Readable(p0, 8)) continue;
			uint64_t p1 = *(const uint64_t*)p0;
			if (!vma.Readable(p1, 16)) continue;
			uint32_t nb = *(const uint32_t*)p1;
			uint64_t bptr = *(const uint64_t*)(p1 + 8);
			// Swiss-table bucket count must be a non-zero power of two
			if (nb == 0 || nb > 65536u || (nb & (nb - 1u)) != 0) continue;
			if (!vma.Readable(bptr, (uint64_t)nb * 0x110ull)) continue;
			out[n++] = { nb, bptr };
		}
		// Insertion sort descending by nbuckets (largest tables probed first)
		for (int i = 1; i < n; i++) {
			GxtTable key = out[i];
			int j = i - 1;
			while (j >= 0 && out[j].nbuckets < key.nbuckets) {
				out[j + 1] = out[j];
				j--;
			}
			out[j + 1] = key;
		}
		return n;
	}

	const char* LookupGxtString(const GxtTable* tables, int nTables, uint32_t hash, VmaCache& vma)
	{
		if (hash == 0 || nTables <= 0) return nullptr;
		uint8_t h2 = (uint8_t)(hash & 0x7Fu);
		for (int t = 0; t < nTables; t++) {
			uint32_t nb = tables[t].nbuckets;
			uint32_t mask = nb - 1u;
			uint64_t base = tables[t].buckets;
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
							if (!vma.Readable(eptr, 16)) return nullptr;
							uint64_t sptr = *(const uint64_t*)(eptr + 8);
							if (!vma.Readable(sptr, 2)) return nullptr;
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

	// Classify a live GTA VI CBlip into a Quick GPS NavCat + default subtitle
	bool ClassifyBlip(uint32_t stHash, uint32_t baseHash, uint32_t h110, uint32_t col,
		const char* cleanName, uint8_t* outCat, const char** outDefaultPlace)
	{
		*outDefaultPlace = "Leonida";

		// 1. Personal Vehicles (Jason's Vehicle / Lucia's Vehicle)
		if (stHash == 0x682549AAu || h110 == 0x4F71C8A6u) {
			*outCat = NAV_CAT_VEHICLE;
			*outDefaultPlace = "Personal Ride";
			return true;
		}

		// 2. Partner protagonist (Jason / Lucia)
		if (stHash == 0xD2CB22A7u || h110 == 0xAC7F7B9Fu) {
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

		// 12. Dynamic keyword matching for newly unlocked Hospitals, Helipads, Marinas, Safehouses, etc.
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
			// Skip unlocalized internal mission markers unless actively highlighted
			if ((!cleanName || !cleanName[0]) && col != 0xFFA674FFu) return false;
			*outCat = NAV_CAT_MISSION;
			*outDefaultPlace = (h110 == 0x59F93835u) ? "Criminal Compound" : "Story Mission";
			return true;
		}

		return false;
	}

	void AddSpotToCat(NavCatState& cs, const char* name, const char* place,
		float x, float y, float z, float px, float py, float headingDeg, int speedKmh)
	{
		float dx = x - px;
		float dy = y - py;
		float dist = Detail::FastSqrt(dx * dx + dy * dy);
		float brg = BearingDeg(dx, dy);

		NavSpot sp = {};
		snprintf(sp.name, sizeof(sp.name), "%s", name ? name : cs.label);
		snprintf(sp.place, sizeof(sp.place), "%s", place ? place : "");
		sp.x = x;
		sp.y = y;
		sp.z = z;
		sp.distM = dist;
		sp.relDeg = WrapRelDeg(brg - headingDeg);
		sp.etaSec = EstimateEtaSec(dist, speedKmh);
		sp.cat = cs.cat;
		sp.valid = true;

		// Insertion sort ascending by distance (always keeps #1 closest at index 0)
		int pos = cs.spotCount;
		if (pos >= kNavMaxSpotsPerCat) {
			if (dist >= cs.spots[kNavMaxSpotsPerCat - 1].distM) return;
			pos = kNavMaxSpotsPerCat - 1;
		} else {
			cs.spotCount++;
		}
		while (pos > 0 && cs.spots[pos - 1].distM > dist) {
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

	int ScanNativeMiniMapBlips(NavCatState cats[NAV_CAT_COUNT], float px, float py, float headingDeg, int speedKmh, int* outGxtTables)
	{
		if (Offsets::BlipPool == 0 || Offsets::BlipManager == 0) return 0;
		uint64_t base = Detail::g_base;
		VmaCache vma;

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

		GxtTable gxtTables[64];
		int nGxt = CollectGxtTables(gxtTables, 64, vma);
		if (outGxtTables) *outGxtTables = nGxt;

		const uint32_t* poolFlags = (const uint32_t*)flagsPtr;
		const uint32_t* visBits   = (const uint32_t*)(mgrPtr + 0xA98); // Layer L2: active visible world map blips

		int added = 0;
		for (uint32_t i = 0; i < cap; i++) {
			// Check map visibility bitmask (excludes compass N/S/E/W, dead (0,0), hidden & internal overlays)
			if (!(visBits[i >> 5] & (1u << (i & 31)))) continue;
			// Exact fwPool<CBlip> occupancy check: (~flags[i] & activeMask) == 0
			if ((~poolFlags[i] & activeMsk) != 0) continue;

			const uint8_t* blip = (const uint8_t*)(arrPtr + (uint64_t)i * stride);
			if (blip[0x14A] != 0) continue; // deleted / pending removal

			float bx = *(const float*)(blip + 0xD0);
			float by = *(const float*)(blip + 0xD4);
			float bz = *(const float*)(blip + 0xD8);
			// Reject compass poles (±50000), NaN, and unplaced (0,0) blips
			if (!(bx > -20000.0f && bx < 20000.0f && by > -20000.0f && by < 20000.0f)) continue;
			if (bx > -1.0f && bx < 1.0f && by > -1.0f && by < 1.0f) continue;

			uint32_t col = *(const uint32_t*)(blip + 0xF0);
			if (col == 0xFF404040u) continue; // dimmed / locked / unavailable

			uint32_t stHash = *(const uint32_t*)(blip + 0x100);
			uint32_t h110   = *(const uint32_t*)(blip + 0x110);
			uint32_t baseHash = 0;
			uint64_t stylePtr = *(const uint64_t*)(blip + 0xE0);
			if (vma.Readable(stylePtr, 0x60)) {
				baseHash = *(const uint32_t*)(stylePtr + 0x54);
			}

			// Resolve blip label: custom char* (+0xC0) or live GXT2 hash (+0xC8)
			const char* rawName = nullptr;
			uint64_t customStr = *(const uint64_t*)(blip + 0xC0);
			if (customStr && vma.Readable(customStr, 2)) {
				rawName = (const char*)customStr;
			} else {
				uint32_t gxtHash = *(const uint32_t*)(blip + 0xC8);
				if (gxtHash != 0) {
					rawName = LookupGxtString(gxtTables, nGxt, gxtHash, vma);
				}
			}

			char clean[64];
			SanitizeGxtText(rawName, clean, (int)sizeof(clean));

			uint8_t cat = NAV_CAT_COUNT;
			const char* defaultPlace = "Leonida";
			if (!ClassifyBlip(stHash, baseHash, h110, col, clean, &cat, &defaultPlace)) continue;
			if (cat >= NAV_CAT_COUNT) continue;

			// Split "Shop Name - District" into crisp name + place subtitle
			char nameBuf[40];
			char placeBuf[32];
			if (clean[0]) {
				const char* sep = strstr(clean, " - ");
				if (sep && sep > clean && sep[3] != 0) {
					int nLen = (int)(sep - clean);
					if (nLen >= (int)sizeof(nameBuf)) nLen = (int)sizeof(nameBuf) - 1;
					memcpy(nameBuf, clean, (size_t)nLen);
					nameBuf[nLen] = 0;
					snprintf(placeBuf, sizeof(placeBuf), "%s", sep + 3);
				} else {
					snprintf(nameBuf, sizeof(nameBuf), "%s", clean);
					snprintf(placeBuf, sizeof(placeBuf), "%s", defaultPlace);
				}
			} else {
				snprintf(nameBuf, sizeof(nameBuf), "%s", defaultPlace);
				snprintf(placeBuf, sizeof(placeBuf), "Active Objective");
			}

			AddSpotToCat(cats[cat], nameBuf, placeBuf, bx, by, bz, px, py, headingDeg, speedKmh);
			added++;
		}
		return added;
	}

	bool NativeWaypointIsActive()
	{
		if (Offsets::WaypointMgr == 0) return false;
		uint64_t wpMgr = *(const volatile uint64_t*)(Detail::g_base + Offsets::WaypointMgr);
		if (!Detail::Readable(wpMgr, 0x30)) return false;
		uint64_t blip = *(const volatile uint64_t*)(wpMgr + 0x08);
		uint8_t pending = *(const volatile uint8_t*)(wpMgr + 0x2E);
		return (blip != 0) || (pending != 0);
	}
}

const char* NavGroupName(uint8_t group)
{
	return (group < NAV_GRP_COUNT) ? kGroupNames[group] : "ALL";
}

void QueueWaypoint(float x, float y, float z, uint8_t cat, uint8_t icon,
	const uint8_t accentRgb[3], const char* name, const char* place)
{
	s_pendingWp.x = x;
	s_pendingWp.y = y;
	s_pendingWp.z = z;
	s_pendingWp.cat = cat;
	s_pendingWp.icon = icon;
	if (accentRgb) {
		s_pendingWp.accentRgb[0] = accentRgb[0];
		s_pendingWp.accentRgb[1] = accentRgb[1];
		s_pendingWp.accentRgb[2] = accentRgb[2];
	} else {
		s_pendingWp.accentRgb[0] = 230;
		s_pendingWp.accentRgb[1] = 130;
		s_pendingWp.accentRgb[2] = 164;
	}
	snprintf(s_pendingWp.name, sizeof(s_pendingWp.name), "%s", name ? name : "Waypoint");
	snprintf(s_pendingWp.place, sizeof(s_pendingWp.place), "%s", place ? place : "");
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

bool PollArrivalEvent(char* outName, int outCap)
{
	uint32_t w = s_arrivalWriteSeq.load();
	if (w == s_arrivalReadSeq) return false;
	s_arrivalReadSeq = w;
	if (outName && outCap > 0) snprintf(outName, (size_t)outCap, "%s", s_arrivalName);
	return true;
}

namespace Detail {

void ApplyQueuedWaypoint(uint8_t* ped, uint8_t* veh)
{
	float px = g_status.posXf, py = g_status.posYf;
	float dx = s_pendingWp.x - px;
	float dy = s_pendingWp.y - py;
	float dist = FastSqrt(dx * dx + dy * dy);

	s_route.active = true;
	s_route.nativeLinked = false;
	s_route.cat = s_pendingWp.cat;
	s_route.icon = s_pendingWp.icon;
	s_route.accentRgb[0] = s_pendingWp.accentRgb[0];
	s_route.accentRgb[1] = s_pendingWp.accentRgb[1];
	s_route.accentRgb[2] = s_pendingWp.accentRgb[2];
	snprintf(s_route.name, sizeof(s_route.name), "%s", s_pendingWp.name);
	snprintf(s_route.place, sizeof(s_route.place), "%s", s_pendingWp.place);
	s_route.x = s_pendingWp.x;
	s_route.y = s_pendingWp.y;
	s_route.z = s_pendingWp.z;
	s_route.startDistM = (dist > 30.0f) ? dist : 30.0f;
	s_route.curDistM = dist;
	s_route.relDeg = WrapRelDeg(BearingDeg(dx, dy) - g_status.headingDeg);
	s_route.etaSec = EstimateEtaSec(dist, g_status.speedKmh);
	s_routeSetMs = NowMs();

	if (Offsets::SetNewWaypoint != 0 && Offsets::WaypointMgr != 0) {
		void* wpMgr = *(void* volatile*)(g_base + Offsets::WaypointMgr);
		if (wpMgr && Readable((uint64_t)wpMgr, 0x40)) {
			PhysLock();
			if (Offsets::MapScriptFlag != 0) {
				*(volatile uint8_t*)(g_base + Offsets::MapScriptFlag) = 1;
			}
			__m128 xy = _mm_set_ps(0.0f, 0.0f, s_route.y, s_route.x);
			Fn<SetWaypointFn_t>(Offsets::SetNewWaypoint)(wpMgr, nullptr, xy, s_route.z);
			PhysUnlock();
			s_route.nativeLinked = true;
		}
	}
	(void)ped; (void)veh;
	Log("qgps: route -> %s (%.1f, %.1f) dist=%.0fm native=%d",
		s_route.name, (double)s_route.x, (double)s_route.y, (double)dist, s_route.nativeLinked ? 1 : 0);
}

void ApplyClearWaypoint()
{
	if (!s_route.active && !NativeWaypointIsActive()) return;
	s_route.active = false;
	s_route.nativeLinked = false;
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
	Log("qgps: route cleared");
}

void TickNav(uint8_t* ped, uint8_t* veh, uint64_t now)
{
	// 1. Live heading from active vehicle or ped forward vector (+0x50, +0x54)
	uint8_t* ref = (g_status.inVeh && veh) ? veh : ped;
	float headingDeg = g_status.headingDeg;
	if (ref && Readable((uint64_t)ref, 0x60)) {
		float fx = *(const float*)(ref + 0x50);
		float fy = *(const float*)(ref + 0x54);
		if (fx * fx + fy * fy > 0.0001f) {
			headingDeg = BearingDeg(fx, fy);
		}
	}
	g_status.headingDeg = headingDeg;

	// 2. Throttled vehicle damage check for Smart Context Pre-Focus
	if (!g_status.inVeh || !veh) {
		s_cachedVehDamaged = false;
		s_lastDmgCheckMs = 0;
	} else if (s_lastDmgCheckMs == 0 || now - s_lastDmgCheckMs >= 500u) {
		s_lastDmgCheckMs = now;
		s_cachedVehDamaged = IsVehicleDamaged(veh);
	}
	g_status.vehDamaged = s_cachedVehDamaged;

	float px = g_status.posXf;
	float py = g_status.posYf;

	// 3. Live active route telemetry + arrival detection + pause-map clear sync
	if (s_route.active) {
		float dx = s_route.x - px;
		float dy = s_route.y - py;
		float dist = FastSqrt(dx * dx + dy * dy);
		s_route.curDistM = dist;
		s_route.relDeg = WrapRelDeg(BearingDeg(dx, dy) - headingDeg);
		s_route.etaSec = EstimateEtaSec(dist, g_status.speedKmh);
		if (dist < 24.0f) {
			snprintf(s_arrivalName, sizeof(s_arrivalName), "%s", s_route.name);
			ApplyClearWaypoint();
			s_arrivalWriteSeq.store(s_arrivalWriteSeq.load() + 1u);
		} else if (s_route.nativeLinked && now - s_routeSetMs > 700u && !NativeWaypointIsActive()) {
			// Player manually cleared the waypoint on GTA's Pause Map — dismiss Ambient Cap in sync
			s_route.active = false;
			s_route.nativeLinked = false;
		}
	}

	// 4. Refresh destination catalog at ~4 Hz (full blip pool + GXT2 lookup)
	bool fullScan = (s_lastScanMs == 0 || now - s_lastScanMs >= 250u);
	int front = s_navFront.load();
	int back = 1 - front;

	if (!fullScan) {
		// Fast heading + active route publish every tick for silky 60 Hz compass tape & nose arrow
		NavSnapshot& dst = s_navBuf[back];
		dst = s_navBuf[front];
		dst.headingDeg = headingDeg;
		dst.route = s_route;
		for (int c = 0; c < dst.catCount; c++) {
			for (int s = 0; s < dst.cats[c].spotCount; s++) {
				NavSpot& sp = dst.cats[c].spots[s];
				float dx = sp.x - px;
				float dy = sp.y - py;
				sp.relDeg = WrapRelDeg(BearingDeg(dx, dy) - headingDeg);
			}
		}
		dst.rev = ++s_navRev;
		s_navFront.store(back);
		return;
	}
	s_lastScanMs = now;

	NavCatState tmpCats[NAV_CAT_COUNT];
	InitCatSlots(tmpCats);

	// 4a. Live native CBlip pool + live GXT2 English localization
	int gxtTables = 0;
	int nativeBlips = ScanNativeMiniMapBlips(tmpCats, px, py, headingDeg, g_status.speedKmh, &gxtTables);

	// 4b. Personal / Last Spawned & Nearby Vehicles (supplements native Jason/Lucia vehicle blips)
	{
		NavCatState& vCat = tmpCats[NAV_CAT_VEHICLE];
		uint8_t* spawned = g_lastSpawnHandle ? ResolveEntityHandle(g_lastSpawnHandle) : nullptr;
		if (spawned && spawned != veh) {
			float vx, vy, vz;
			GetEntityWorldPos(spawned, &vx, &vy, &vz);
			AddSpotToCat(vCat, "Last Spawned Ride", "Vice Suite Spawner", vx, vy, vz, px, py, headingDeg, g_status.speedKmh);
		}
		if (veh && !g_status.inVeh && Readable((uint64_t)veh, 0xA0) && veh != spawned) {
			float vx, vy, vz;
			GetEntityWorldPos(veh, &vx, &vy, &vz);
			AddSpotToCat(vCat, "Last Driven Ride", "Recent Vehicle", vx, vy, vz, px, py, headingDeg, g_status.speedKmh);
		}
		if (vCat.spotCount < 2) {
			VehEntry nearby[16];
			int nVeh = CollectNearbyVehicles(ped, veh, 260.0f * 260.0f, nearby, 16);
			for (int pass = 0; pass < 2 && pass < nVeh && vCat.spotCount < 3; pass++) {
				int best = -1;
				float bestD = 1e30f;
				for (int i = 0; i < nVeh; i++) {
					if (!nearby[i].ent || nearby[i].ent == spawned || nearby[i].ent == veh) continue;
					if (nearby[i].distSq < bestD) { bestD = nearby[i].distSq; best = i; }
				}
				if (best < 0) break;
				float vx, vy, vz;
				GetEntityWorldPos(nearby[best].ent, &vx, &vy, &vz);
				AddSpotToCat(vCat, (pass == 0) ? "Nearest Vehicle" : "Nearby Vehicle",
					"Street Traffic", vx, vy, vz, px, py, headingDeg, g_status.speedKmh);
				nearby[best].ent = nullptr;
			}
		}
	}

	// 4c. Persistent Saved Bookmarks (PinStore Slots 1..5 — always live!)
	{
		NavCatState& sCat = tmpCats[NAV_CAT_SAVED];
		for (int i = 0; i < PinStore::kMaxSavedLocs; i++) {
			PinStore::SavedLocation loc;
			if (!PinStore::GetSavedLocation(i, &loc)) continue;
			char nm[32];
			snprintf(nm, sizeof(nm), "Saved Slot %d", i + 1);
			AddSpotToCat(sCat, nm, "Leonida Bookmark", loc.x, loc.y, loc.z, px, py, headingDeg, g_status.speedKmh);
		}
	}

	// Compact only populated categories into snapshot (order preserves canonical carousel flow)
	NavSnapshot& dst = s_navBuf[back];
	memset(&dst, 0, sizeof(dst));
	dst.headingDeg = headingDeg;
	dst.route = s_route;
	dst.nativeBlipsReady = (Offsets::BlipPool != 0 && nativeBlips > 0);
	dst.nativeWaypointReady = (Offsets::SetNewWaypoint != 0 && Offsets::WaypointMgr != 0);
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
		Log("qgps: native scan ready - %d blips across %d cats (gxt=%d tables)", nativeBlips, outCnt, gxtTables);
	}
}

} // namespace Detail
} // namespace Engine
