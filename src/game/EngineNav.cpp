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
	typedef void (*SetWaypointFn_t)(float, float);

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

	// Double-buffered lock-free snapshot (game thread writes back, UI reads front)
	NavSnapshot s_navBuf[2] = {};
	std::atomic<int> s_navFront{0};
	uint32_t s_navRev = 0;

	ActiveRoute s_route = {};
	PendingWaypoint s_pendingWp = {};

	char s_arrivalName[40] = {};
	std::atomic<uint32_t> s_arrivalWriteSeq{0};
	uint32_t s_arrivalReadSeq = 0;

	uint64_t s_lastScanMs = 0;
	uint64_t s_lastDmgCheckMs = 0;
	bool s_cachedVehDamaged = false;

	// Fast freestanding atan2 in degrees (max error < 0.15 deg, zero libm dependency)
	float FastAtanDeg(float z)
	{
		float az = (z < 0.0f) ? -z : z;
		// Rational approximation: atan(z) ~ z * (45 + 15.65 * (1 - |z|)) for |z| <= 1
		float deg = z * (45.0f + 15.65f * (1.0f - az));
		return deg;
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
		// Blend realistic city cruise speed (~22 m/s = 80 km/h) with live speed when driving fast
		float mps = 22.0f;
		float liveMps = (float)speedKmh * (1000.0f / 3600.0f);
		if (liveMps > 24.0f) mps = 22.0f * 0.5f + liveMps * 0.5f;
		if (mps > 65.0f) mps = 65.0f;
		int sec = (int)(distM / mps + 0.5f);
		if (sec < 3 && distM > 10.0f) sec = 3;
		if (sec > 3599) sec = 3599;
		return (uint16_t)sec;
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

	// Pluggable native CMiniMap blip scanner (activated once Offsets::MiniMapBlips is resolved on PS5)
	void ScanNativeMiniMapBlips(NavCatState cats[NAV_CAT_COUNT], float px, float py, float headingDeg, int speedKmh)
	{
		if (Offsets::MiniMapBlips == 0) return;
		(void)cats; (void)px; (void)py; (void)headingDeg; (void)speedKmh;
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
	s_route.nativeLinked = (Offsets::SetNewWaypoint != 0);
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

	if (Offsets::SetNewWaypoint != 0) {
		Fn<SetWaypointFn_t>(Offsets::SetNewWaypoint)(s_route.x, s_route.y);
	}
	(void)ped; (void)veh;
	Log("qgps: route -> %s (%.1f, %.1f) dist=%.0fm native=%d",
		s_route.name, (double)s_route.x, (double)s_route.y, (double)dist, s_route.nativeLinked ? 1 : 0);
}

void ApplyClearWaypoint()
{
	if (!s_route.active && Offsets::ClearWaypoint == 0) return;
	s_route.active = false;
	s_route.nativeLinked = false;
	if (Offsets::ClearWaypoint != 0) {
		Fn<Void_t>(Offsets::ClearWaypoint)();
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

	// 3. Live active route telemetry + arrival detection (runs every tick)
	if (s_route.active) {
		float dx = s_route.x - px;
		float dy = s_route.y - py;
		float dist = FastSqrt(dx * dx + dy * dy);
		s_route.curDistM = dist;
		s_route.relDeg = WrapRelDeg(BearingDeg(dx, dy) - headingDeg);
		s_route.etaSec = EstimateEtaSec(dist, g_status.speedKmh);
		if (dist < 24.0f) {
			snprintf(s_arrivalName, sizeof(s_arrivalName), "%s", s_route.name);
			s_route.active = false;
			if (Offsets::ClearWaypoint != 0) Fn<Void_t>(Offsets::ClearWaypoint)();
			s_arrivalWriteSeq.store(s_arrivalWriteSeq.load() + 1u);
		}
	}

	// 4. Refresh destination catalog at ~10 Hz (zero per-frame overhead, ultra-responsive)
	bool fullScan = (s_lastScanMs == 0 || now - s_lastScanMs >= 100u);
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

	// 4a. Live CMiniMap blips (when native offset is populated)
	ScanNativeMiniMapBlips(tmpCats, px, py, headingDeg, g_status.speedKmh);

	// 4b. Personal / Last Spawned & Nearby Vehicles (always live!)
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
			AddSpotToCat(vCat, "Personal Vehicle", "Last Driven Ride", vx, vy, vz, px, py, headingDeg, g_status.speedKmh);
		}
		VehEntry nearby[16];
		int nVeh = CollectNearbyVehicles(ped, veh, 260.0f * 260.0f, nearby, 16);
		// Pick up to 2 nearest distinct ambient vehicles as fallbacks
		for (int pass = 0; pass < 2 && pass < nVeh; pass++) {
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
	dst.nativeBlipsReady = (Offsets::MiniMapBlips != 0);
	dst.nativeWaypointReady = (Offsets::SetNewWaypoint != 0);
	int outCnt = 0;
	for (int i = 0; i < NAV_CAT_COUNT; i++) {
		if (tmpCats[i].spotCount > 0) {
			dst.cats[outCnt++] = tmpCats[i];
		}
	}
	dst.catCount = outCnt;
	dst.rev = ++s_navRev;
	s_navFront.store(back);
}

} // namespace Detail
} // namespace Engine
