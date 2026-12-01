#include "menu/QuickGps.h"
#include "menu/Menu.h"
#include "core/Input.h"
#include "core/PinStore.h"
#include "core/Sound.h"
#include "overlay/Overlay.h"
#include <pad.h>
#include <stdio.h>
#include <string.h>

namespace QuickGps {

namespace {
	const uint32_t kOpen = SCE_PAD_BUTTON_R3 | SCE_PAD_BUTTON_LEFT;
	const uint32_t kMainMenuOpen = SCE_PAD_BUTTON_R3 | SCE_PAD_BUTTON_RIGHT;
	const uint32_t kUsed = SCE_PAD_BUTTON_UP | SCE_PAD_BUTTON_DOWN | SCE_PAD_BUTTON_LEFT | SCE_PAD_BUTTON_RIGHT |
		SCE_PAD_BUTTON_CROSS | SCE_PAD_BUTTON_CIRCLE | SCE_PAD_BUTTON_SQUARE | SCE_PAD_BUTTON_TRIANGLE |
		SCE_PAD_BUTTON_L1 | SCE_PAD_BUTTON_R1 | SCE_PAD_BUTTON_R3;

	const char* const kGroupSubtitles[Engine::NAV_GRP_COUNT] = {
		"All Destinations",
		"Story & Missions",
		"Services & Rides",
		"Shops & Nightlife",
		"Saved Locations"
	};

	struct EntryRef {
		int catIdx;
		int spotIdx;
		bool isSavedDirect;
	};

	bool s_open = false;
	bool s_pendingPreFocus = false;
	bool s_publishedClosed = true;
	uint8_t s_activeGroup = Engine::NAV_GRP_ALL;
	int s_selRow = 0;
	int s_scroll = 0;
	int s_spotByCat[Engine::NAV_CAT_COUNT] = {};
	uint32_t s_lastNavRev = 0;
	uint32_t s_viewRev = 0;
	char s_ctxTag[20] = {};

	int BuildFilteredList(const Engine::NavSnapshot& nav, uint8_t group, EntryRef out[kMaxRows])
	{
		int n = 0;
		if (group == Engine::NAV_GRP_SAVED) {
			for (int i = 0; i < nav.catCount; i++) {
				if (nav.cats[i].cat != Engine::NAV_CAT_SAVED) continue;
				for (int s = 0; s < nav.cats[i].spotCount && n < kMaxRows; s++) {
					out[n++] = { i, s, true };
				}
			}
			return n;
		}
		for (int i = 0; i < nav.catCount && n < kMaxRows; i++) {
			if (nav.cats[i].spotCount <= 0) continue;
			if (group != Engine::NAV_GRP_ALL && nav.cats[i].group != group) continue;
			out[n++] = { i, -1, false };
		}
		return n;
	}

	int FindCatRow(const Engine::NavSnapshot& nav, const EntryRef* list, int count, uint8_t catId)
	{
		for (int i = 0; i < count; i++) {
			if (nav.cats[list[i].catIdx].cat == catId) return i;
		}
		return -1;
	}

	void ClampScroll(int count)
	{
		if (count <= 0) { s_selRow = 0; s_scroll = 0; return; }
		if (s_selRow < 0) s_selRow = 0;
		if (s_selRow >= count) s_selRow = count - 1;
		int maxScroll = (count > kMaxVis) ? (count - kMaxVis) : 0;
		if (s_selRow < s_scroll) s_scroll = s_selRow;
		if (s_selRow >= s_scroll + kMaxVis) s_scroll = s_selRow - kMaxVis + 1;
		if (s_scroll < 0) s_scroll = 0;
		if (s_scroll > maxScroll) s_scroll = maxScroll;
	}

	void ApplySmartPreFocus(const Engine::NavSnapshot& nav, const Engine::Status& st)
	{
		s_activeGroup = Engine::NAV_GRP_ALL;
		s_ctxTag[0] = 0;
		EntryRef list[kMaxRows];
		int count = BuildFilteredList(nav, s_activeGroup, list);
		if (count <= 0) { s_selRow = 0; s_scroll = 0; return; }

		auto tryFocus = [&](uint8_t catId, const char* tag) -> bool {
			int row = FindCatRow(nav, list, count, catId);
			if (row < 0) return false;
			s_selRow = row;
			s_spotByCat[catId] = 0;
			snprintf(s_ctxTag, sizeof(s_ctxTag), "%s", tag);
			ClampScroll(count);
			return true;
		};

		if (st.wanted > 0) {
			if (tryFocus(Engine::NAV_CAT_SAFEHOUSE, "Escape Wanted")) return;
			if (tryFocus(Engine::NAV_CAT_MODSHOP,   "Escape Wanted")) return;
		}
		if (st.inVeh && st.vehDamaged) {
			if (tryFocus(Engine::NAV_CAT_MODSHOP, "Vehicle Repair")) return;
		}
		if (!st.inVeh) {
			int vRow = FindCatRow(nav, list, count, Engine::NAV_CAT_VEHICLE);
			if (vRow >= 0 && nav.cats[list[vRow].catIdx].spots[0].distM >= 40.0f) {
				if (tryFocus(Engine::NAV_CAT_VEHICLE, "Your Ride")) return;
			}
		}

		s_selRow = 0;
		s_scroll = 0;
		ClampScroll(count);
	}

	void BuildAndPublish(const Engine::NavSnapshot& nav)
	{
		View v;
		memset(&v, 0, sizeof(v));
		v.open = s_open;
		v.nativeWaypointActive = nav.nativeWaypointActive;
		v.opacity = PinStore::GetOpacity();
		v.activeGroup = s_activeGroup;

		if (s_open) {
			const char* grpSub = (s_activeGroup < Engine::NAV_GRP_COUNT)
				? kGroupSubtitles[s_activeGroup] : "All Destinations";
			if (s_activeGroup == Engine::NAV_GRP_ALL && s_ctxTag[0]) {
				snprintf(v.subTitle, sizeof(v.subTitle), "%s", s_ctxTag);
			} else {
				snprintf(v.subTitle, sizeof(v.subTitle), "%s", grpSub);
			}

			EntryRef list[kMaxRows];
			int count = BuildFilteredList(nav, s_activeGroup, list);
			ClampScroll(count);
			v.rowCount = count;
			v.selRow = s_selRow;
			v.scroll = s_scroll;

			for (int i = 0; i < count; i++) {
				const Engine::NavCatState& cat = nav.cats[list[i].catIdx];
				int spIdx = list[i].isSavedDirect ? list[i].spotIdx : s_spotByCat[cat.cat];
				if (spIdx < 0 || spIdx >= cat.spotCount) {
					spIdx = 0;
					if (!list[i].isSavedDirect) s_spotByCat[cat.cat] = 0;
				}
				const Engine::NavSpot& sp = cat.spots[spIdx];
				RowView& r = v.rows[i];
				r.present = true;
				r.selected = (i == s_selRow);
				r.cat = cat.cat;
				r.icon = cat.icon;
				if (list[i].isSavedDirect) {
					snprintf(r.title, sizeof(r.title), "%s", sp.name);
					snprintf(r.subtitle, sizeof(r.subtitle), "%s", sp.place);
					snprintf(r.place, sizeof(r.place), "%s", sp.place);
					r.spotIdx = 0;
					r.spotCount = 1;
				} else {
					snprintf(r.title, sizeof(r.title), "%s", cat.label);
					snprintf(r.subtitle, sizeof(r.subtitle), "%s", sp.name);
					snprintf(r.place, sizeof(r.place), "%s", sp.place);
					r.spotIdx = spIdx;
					r.spotCount = cat.spotCount;
				}
				FormatDist(sp.distM, nav.useMetric, r.distStr, (int)sizeof(r.distStr));
			}

			if (count > 0) {
				const RowView& sr = v.rows[s_selRow];
				if (sr.spotCount > 1) {
					snprintf(v.desc, sizeof(v.desc), "%s - Left/Right cycles %d nearby spots.",
						sr.place[0] ? sr.place : sr.title, sr.spotCount);
				} else {
					snprintf(v.desc, sizeof(v.desc), "%s - Press Cross for GPS route or Triangle to warp.",
						sr.place[0] ? sr.place : sr.title);
				}
			} else if (s_activeGroup == Engine::NAV_GRP_SAVED) {
				snprintf(v.desc, sizeof(v.desc), "Save up to 5 spots in World -> Saved locations.");
			} else {
				snprintf(v.desc, sizeof(v.desc), "Scanning active Leonida map destinations...");
			}
		}

		v.rev = ++s_viewRev;
		Overlay::PublishQuickGps(v);
		s_publishedClosed = !s_open;
	}
}

void FormatDist(float distM, bool useMetric, char* out, int cap)
{
	if (!out || cap <= 0) return;
	if (distM < 0.0f) distM = 0.0f;
	if (useMetric) {
		// Exact Rockstar thresholds from 0x8BCC160: > 1.00 km -> "%.2f km", else "%d m"
		if (distM > 1000.0f) {
			int hundredths = (int)(distM * 0.1f + 0.5f);
			if (hundredths >= 10000) snprintf(out, (size_t)cap, "%d km", hundredths / 100);
			else if (hundredths >= 1000) snprintf(out, (size_t)cap, "%d.%d km", hundredths / 100, (hundredths % 100) / 10);
			else snprintf(out, (size_t)cap, "%d.%02d km", hundredths / 100, hundredths % 100);
		} else {
			snprintf(out, (size_t)cap, "%d m", (int)(distM + 0.5f));
		}
	} else {
		// Exact Rockstar thresholds from 0x8BCC160: > 0.10 mi -> "%.2f mi", else "%d ft"
		float mi = distM * 0.0006213712f;
		if (mi > 0.10f) {
			int hundredths = (int)(mi * 100.0f + 0.5f);
			if (hundredths >= 10000) snprintf(out, (size_t)cap, "%d mi", hundredths / 100);
			else if (hundredths >= 1000) snprintf(out, (size_t)cap, "%d.%d mi", hundredths / 100, (hundredths % 100) / 10);
			else snprintf(out, (size_t)cap, "%d.%02d mi", hundredths / 100, hundredths % 100);
		} else {
			int ft = (int)(distM * 3.28084f + 0.5f);
			snprintf(out, (size_t)cap, "%d ft", ft);
		}
	}
}

bool IsOpen() { return s_open; }

void Close(uint32_t releaseMask)
{
	if (!s_open) return;
	s_open = false;
	s_pendingPreFocus = false;
	Engine::SetNavActive(false);
	if (!Menu::IsOpen()) Input::Block(0);
	if (releaseMask) Input::BlockUntilReleased(releaseMask);
	Engine::NavSnapshot empty = {};
	BuildAndPublish(empty);
}

void Tick()
{
	uint32_t held = Input::Held();
	uint32_t pressed = Input::Pressed();

	// Fast idle path: ZERO memory copies, ZERO overlay publishes when Quick GPS is closed!
	if (!s_open) {
		if ((held & kOpen) == kOpen && (pressed & kOpen)) {
			if (Menu::IsOpen()) {
				Menu::Close(0);
				Overlay::Publish(false);
			}
			s_open = true;
			s_pendingPreFocus = true;
			s_activeGroup = Engine::NAV_GRP_ALL;
			s_selRow = 0;
			s_scroll = 0;
			s_ctxTag[0] = 0;
			Input::Block(kUsed);
			Engine::SetNavActive(true);
			Sound::Play(Sound::SELECT);

			Engine::NavSnapshot nav;
			Engine::GetNavSnapshot(&nav);
			s_lastNavRev = nav.rev;
			if (nav.catCount > 0) {
				ApplySmartPreFocus(nav, Engine::GetStatus());
				s_pendingPreFocus = false;
			}
			BuildAndPublish(nav);
		} else if (!s_publishedClosed) {
			Engine::NavSnapshot empty = {};
			BuildAndPublish(empty);
		}
		return;
	}

	// Seamless switch straight to Main Menu on R3 + D-Pad Right
	if ((held & kMainMenuOpen) == kMainMenuOpen && (pressed & kMainMenuOpen)) {
		Close(0);
		return;
	}

	// Close on R3 + D-Pad Left or Circle
	if (((held & kOpen) == kOpen && (pressed & kOpen)) || (pressed & SCE_PAD_BUTTON_CIRCLE)) {
		Close((pressed & SCE_PAD_BUTTON_CIRCLE) ? SCE_PAD_BUTTON_CIRCLE : kOpen);
		Sound::Play(Sound::BACK);
		return;
	}

	Engine::NavSnapshot nav;
	Engine::GetNavSnapshot(&nav);

	if (nav.rev != s_lastNavRev) {
		s_lastNavRev = nav.rev;
		if (s_pendingPreFocus && nav.catCount > 0) {
			ApplySmartPreFocus(nav, Engine::GetStatus());
			s_pendingPreFocus = false;
		}
	}

	EntryRef list[kMaxRows];
	int count = BuildFilteredList(nav, s_activeGroup, list);
	ClampScroll(count);

	bool stepU = Input::Repeat(SCE_PAD_BUTTON_UP);
	bool stepD = Input::Repeat(SCE_PAD_BUTTON_DOWN);
	bool stepL = Input::Repeat(SCE_PAD_BUTTON_LEFT)  && !(held & SCE_PAD_BUTTON_R3);
	bool stepR = Input::Repeat(SCE_PAD_BUTTON_RIGHT) && !(held & SCE_PAD_BUTTON_R3);
	bool tabL  = Input::Repeat(SCE_PAD_BUTTON_L1);
	bool tabR  = Input::Repeat(SCE_PAD_BUTTON_R1);

	if (tabL || tabR) {
		int dir = tabR ? +1 : -1;
		s_activeGroup = (uint8_t)(((int)s_activeGroup + dir + Engine::NAV_GRP_COUNT) % Engine::NAV_GRP_COUNT);
		s_selRow = 0;
		s_scroll = 0;
		s_ctxTag[0] = 0;
		count = BuildFilteredList(nav, s_activeGroup, list);
		ClampScroll(count);
		Sound::Play(Sound::TAB);
	} else if ((stepU || stepD) && count > 1) {
		int dir = stepD ? +1 : -1;
		s_selRow = (s_selRow + dir + count) % count;
		s_ctxTag[0] = 0;
		ClampScroll(count);
		Sound::Play(Sound::MOVE);
	} else if ((stepL || stepR) && count > 0) {
		const EntryRef& er = list[s_selRow];
		const Engine::NavCatState& cat = nav.cats[er.catIdx];
		if (!er.isSavedDirect && cat.spotCount > 1) {
			int dir = stepR ? +1 : -1;
			int sp = s_spotByCat[cat.cat];
			sp = (sp + dir + cat.spotCount) % cat.spotCount;
			s_spotByCat[cat.cat] = sp;
			s_ctxTag[0] = 0;
			Sound::Play(Sound::MOVE);
		}
	}

	if (count > 0) {
		const EntryRef& er = list[s_selRow];
		const Engine::NavCatState& cat = nav.cats[er.catIdx];
		int spIdx = er.isSavedDirect ? er.spotIdx : s_spotByCat[cat.cat];
		if (spIdx < 0 || spIdx >= cat.spotCount) spIdx = 0;
		const Engine::NavSpot& sp = cat.spots[spIdx];

		if (pressed & SCE_PAD_BUTTON_CROSS) {
			Engine::QueueWaypoint(sp.x, sp.y, sp.z, cat.cat, cat.icon, cat.accentRgb, sp.name, sp.place);
			Sound::Play(Sound::ACTIVATE);
			char sub[56];
			char dStr[16];
			FormatDist(sp.distM, nav.useMetric, dStr, (int)sizeof(dStr));
			snprintf(sub, sizeof(sub), "%s - %s", sp.name, dStr);
			Overlay::ShowToast("GPS Route Set", sub, cat.icon);
			Close(SCE_PAD_BUTTON_CROSS);
			return;
		}
		if (pressed & SCE_PAD_BUTTON_TRIANGLE) {
			Engine::QueueTeleport(sp.x, sp.y, sp.z);
			Sound::Play(Sound::ACTIVATE);
			Overlay::ShowToast("Warped", sp.name, cat.icon);
			Close(SCE_PAD_BUTTON_TRIANGLE);
			return;
		}
	} else if (pressed & (SCE_PAD_BUTTON_CROSS | SCE_PAD_BUTTON_TRIANGLE)) {
		Sound::Play(Sound::DENIED);
	}

	if (pressed & SCE_PAD_BUTTON_SQUARE) {
		if (nav.nativeWaypointActive) {
			Engine::QueueClearWaypoint();
			Sound::Play(Sound::DEACTIVATE);
			Overlay::ShowToast("Quick GPS", "GPS waypoint cleared", Menu::ICON_COMPASS);
			Close(SCE_PAD_BUTTON_SQUARE);
			return;
		} else {
			Sound::Play(Sound::DENIED);
		}
	}

	// Publish while open so selection glide & tab underline animate smoothly;
	// PublishQuickGps() compares full view + anim positions and is a no-op once settled!
	BuildAndPublish(nav);
}

} // namespace QuickGps
