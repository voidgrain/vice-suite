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

	bool s_open = false;
	uint8_t s_selCatId = Engine::NAV_CAT_MISSION;
	int s_spotByCat[Engine::NAV_CAT_COUNT] = {};
	int8_t s_lastSlideDir = 0;
	uint32_t s_slideSeq = 0;
	uint32_t s_viewRev = 0;

	char s_ctxTag[16] = {};
	uint8_t s_ctxRgb[3] = { 230, 130, 164 };
	uint8_t s_ctxCatId = 0xFF;

	int FindCatIndex(const Engine::NavSnapshot& nav, uint8_t catId)
	{
		for (int i = 0; i < nav.catCount; i++) {
			if (nav.cats[i].cat == catId) return i;
		}
		return -1;
	}

	void ApplySmartPreFocus(const Engine::NavSnapshot& nav, const Engine::Status& st)
	{
		s_ctxTag[0] = 0;
		s_ctxCatId = 0xFF;
		if (nav.catCount <= 0) return;

		auto tryFocus = [&](uint8_t catId, const char* tag, uint8_t r, uint8_t g, uint8_t b) -> bool {
			int idx = FindCatIndex(nav, catId);
			if (idx < 0) return false;
			s_selCatId = catId;
			s_spotByCat[catId] = 0;
			snprintf(s_ctxTag, sizeof(s_ctxTag), "%s", tag);
			s_ctxRgb[0] = r; s_ctxRgb[1] = g; s_ctxRgb[2] = b;
			s_ctxCatId = catId;
			return true;
		};

		if (st.wanted > 0) {
			if (tryFocus(Engine::NAV_CAT_SAFEHOUSE, "ESCAPE", 230, 130, 164)) return;
			if (tryFocus(Engine::NAV_CAT_MODSHOP,   "ESCAPE", 230, 130, 164)) return;
		}
		if (st.inVeh && st.vehDamaged) {
			if (tryFocus(Engine::NAV_CAT_MODSHOP, "REPAIR", 240, 196, 90)) return;
		}
		if (!st.inVeh) {
			int vIdx = FindCatIndex(nav, Engine::NAV_CAT_VEHICLE);
			if (vIdx >= 0 && nav.cats[vIdx].spotCount > 0 && nav.cats[vIdx].spots[0].distM >= 40.0f) {
				if (tryFocus(Engine::NAV_CAT_VEHICLE, "YOUR RIDE", 125, 211, 252)) return;
			}
		}
		if (tryFocus(Engine::NAV_CAT_MISSION, "CLOSEST", 230, 130, 164)) return;

		// Keep current selection if still available, otherwise default to first populated category
		if (FindCatIndex(nav, s_selCatId) < 0) {
			s_selCatId = nav.cats[0].cat;
		}
		s_spotByCat[s_selCatId] = 0;
		snprintf(s_ctxTag, sizeof(s_ctxTag), "CLOSEST");
		s_ctxRgb[0] = 230; s_ctxRgb[1] = 130; s_ctxRgb[2] = 164;
		s_ctxCatId = s_selCatId;
	}

	void PopulateSlot(SlotView& dst, const Engine::NavCatState& cat, int sIdx, bool center, bool farSlot,
		const Engine::ActiveRoute& route)
	{
		memset(&dst, 0, sizeof(dst));
		if (cat.spotCount <= 0) return;
		if (sIdx < 0 || sIdx >= cat.spotCount) sIdx = 0;
		const Engine::NavSpot& sp = cat.spots[sIdx];

		dst.present = true;
		dst.isCenter = center;
		dst.isFar = farSlot;
		dst.hasActiveRoute = route.active && route.cat == cat.cat;
		dst.cat = cat.cat;
		dst.group = cat.group;
		dst.icon = cat.icon;
		dst.accentRgb[0] = cat.accentRgb[0];
		dst.accentRgb[1] = cat.accentRgb[1];
		dst.accentRgb[2] = cat.accentRgb[2];
		snprintf(dst.label, sizeof(dst.label), "%s", cat.label);
		snprintf(dst.name, sizeof(dst.name), "%s", sp.name);
		snprintf(dst.place, sizeof(dst.place), "%s", sp.place);
		FormatDist(sp.distM, dst.distStr, (int)sizeof(dst.distStr), false);
		FormatDist(sp.distM, dst.shortDist, (int)sizeof(dst.shortDist), true);
		FormatEta(sp.etaSec, dst.etaStr, (int)sizeof(dst.etaStr));
		dst.spotIdx = sIdx;
		dst.spotCount = cat.spotCount;
		dst.relDeg = sp.relDeg;
	}

	void BuildView(const Engine::NavSnapshot& nav, View& v)
	{
		memset(&v, 0, sizeof(v));
		v.open = s_open;
		v.routeActive = nav.route.active;
		v.showCap = (!s_open) && (!Menu::IsOpen()) && nav.route.active && PinStore::GetQuickGpsCap() && Engine::InGame();
		v.nativeBlipsReady = nav.nativeBlipsReady;
		v.nativeWaypointReady = nav.nativeWaypointReady;
		v.opacity = PinStore::GetOpacity();
		v.headingDeg = nav.headingDeg;
		v.catCount = nav.catCount;
		v.lastSlideDir = s_lastSlideDir;
		v.slideSeq = s_slideSeq;
		v.route = nav.route;

		if (nav.route.active) {
			FormatDist(nav.route.curDistM, v.routeDistStr, (int)sizeof(v.routeDistStr), false);
			FormatEta(nav.route.etaSec, v.routeEtaStr, (int)sizeof(v.routeEtaStr));
			float startD = nav.route.startDistM > 30.0f ? nav.route.startDistM : 30.0f;
			float ratio = 1.0f - (nav.route.curDistM / startD);
			if (ratio < 0.04f) ratio = 0.04f;
			if (ratio > 1.0f) ratio = 1.0f;
			v.routeProg255 = (uint8_t)(ratio * 255.0f);
		}

		if (nav.catCount > 0) {
			int selIdx = FindCatIndex(nav, s_selCatId);
			if (selIdx < 0) {
				selIdx = 0;
				s_selCatId = nav.cats[0].cat;
			}
			v.selCat = selIdx;
			v.selGroup = nav.cats[selIdx].group;

			int curSpot = s_spotByCat[s_selCatId];
			if (curSpot < 0 || curSpot >= nav.cats[selIdx].spotCount) {
				curSpot = 0;
				s_spotByCat[s_selCatId] = 0;
			}

			if (s_selCatId == s_ctxCatId && curSpot == 0 && s_ctxTag[0]) {
				snprintf(v.contextTag, sizeof(v.contextTag), "%s", s_ctxTag);
				v.contextRgb[0] = s_ctxRgb[0];
				v.contextRgb[1] = s_ctxRgb[1];
				v.contextRgb[2] = s_ctxRgb[2];
			}

			// Center lens (slot 2)
			PopulateSlot(v.slots[2], nav.cats[selIdx], curSpot, true, false, nav.route);
			v.lockRelDeg = v.slots[2].relDeg;

			// Populate flanking slots without duplicating categories when catCount < 5
			int n = nav.catCount;
			if (n >= 5) {
				static const int kOff[4] = { -2, -1, +1, +2 };
				static const int kSlot[4] = { 0, 1, 3, 4 };
				for (int k = 0; k < 4; k++) {
					int ci = (selIdx + kOff[k] + n) % n;
					int si = s_spotByCat[nav.cats[ci].cat];
					PopulateSlot(v.slots[kSlot[k]], nav.cats[ci], si, false, (k == 0 || k == 3), nav.route);
				}
			} else if (n == 4) {
				int iL = (selIdx + n - 1) % n;
				int iR = (selIdx + 1) % n;
				int iFR = (selIdx + 2) % n;
				PopulateSlot(v.slots[1], nav.cats[iL],  s_spotByCat[nav.cats[iL].cat],  false, false, nav.route);
				PopulateSlot(v.slots[3], nav.cats[iR],  s_spotByCat[nav.cats[iR].cat],  false, false, nav.route);
				PopulateSlot(v.slots[4], nav.cats[iFR], s_spotByCat[nav.cats[iFR].cat], false, true,  nav.route);
			} else if (n == 3) {
				int iL = (selIdx + n - 1) % n;
				int iR = (selIdx + 1) % n;
				PopulateSlot(v.slots[1], nav.cats[iL], s_spotByCat[nav.cats[iL].cat], false, false, nav.route);
				PopulateSlot(v.slots[3], nav.cats[iR], s_spotByCat[nav.cats[iR].cat], false, false, nav.route);
			} else if (n == 2) {
				int iR = (selIdx + 1) % n;
				PopulateSlot(v.slots[3], nav.cats[iR], s_spotByCat[nav.cats[iR].cat], false, false, nav.route);
			}

			// Compass POI pips for all populated categories
			int dc = 0;
			for (int i = 0; i < n && dc < Engine::NAV_CAT_COUNT; i++) {
				int si = (i == selIdx) ? curSpot : s_spotByCat[nav.cats[i].cat];
				if (si < 0 || si >= nav.cats[i].spotCount) si = 0;
				v.dots[dc].relDeg = nav.cats[i].spots[si].relDeg;
				v.dots[dc].rgb[0] = nav.cats[i].accentRgb[0];
				v.dots[dc].rgb[1] = nav.cats[i].accentRgb[1];
				v.dots[dc].rgb[2] = nav.cats[i].accentRgb[2];
				v.dots[dc].selected = (i == selIdx);
				dc++;
			}
			v.dotCount = dc;
		} else if (nav.route.active) {
			v.lockRelDeg = nav.route.relDeg;
		}

		v.rev = ++s_viewRev;
	}
}

void FormatDist(float distM, char* out, int cap, bool compact)
{
	if (!out || cap <= 0) return;
	if (distM < 0.0f) distM = 0.0f;
	if (distM >= 1000.0f) {
		int tenths = (int)(distM / 100.0f + 0.5f);
		if (tenths >= 100) {
			snprintf(out, (size_t)cap, compact ? "%dk" : "%d km", tenths / 10);
		} else {
			snprintf(out, (size_t)cap, compact ? "%d.%dk" : "%d.%d km", tenths / 10, tenths % 10);
		}
	} else {
		int m = (int)(distM + 0.5f);
		snprintf(out, (size_t)cap, compact ? "%dm" : "%d m", m);
	}
}

void FormatEta(uint16_t etaSec, char* out, int cap)
{
	if (!out || cap <= 0) return;
	if (etaSec >= 60u) {
		unsigned mins = etaSec / 60u;
		unsigned rem = etaSec % 60u;
		if (rem >= 5u) snprintf(out, (size_t)cap, "~%um%02us", mins, rem);
		else snprintf(out, (size_t)cap, "~%um", mins);
	} else {
		snprintf(out, (size_t)cap, "~%us", (unsigned)etaSec);
	}
}

bool IsOpen() { return s_open; }

void Close(uint32_t releaseMask)
{
	if (!s_open) return;
	s_open = false;
	if (!Menu::IsOpen()) Input::Block(0);
	if (releaseMask) Input::BlockUntilReleased(releaseMask);
}

void Tick()
{
	// Arrival toast check runs regardless of open/closed state
	char arrivedName[40];
	if (Engine::PollArrivalEvent(arrivedName, (int)sizeof(arrivedName))) {
		Sound::Play(Sound::ACTIVATE);
		Overlay::ShowToast("Arrived", arrivedName, Menu::ICON_COMPASS);
	}

	uint32_t held = Input::Held();
	uint32_t pressed = Input::Pressed();

	Engine::NavSnapshot nav;
	Engine::GetNavSnapshot(&nav);
	Engine::Status st = Engine::GetStatus();

	if (!s_open) {
		if ((held & kOpen) == kOpen && (pressed & kOpen)) {
			if (Menu::IsOpen()) {
				Menu::Close(0);
				Overlay::Publish(false);
			}
			s_open = true;
			Input::Block(kUsed);
			ApplySmartPreFocus(nav, st);
			Sound::Play(Sound::SELECT);
		}
	} else {
		// Seamless switch straight to Main Menu if player presses R3 + D-Pad Right
		if ((held & kMainMenuOpen) == kMainMenuOpen && (pressed & kMainMenuOpen)) {
			Close(0);
			View v;
			BuildView(nav, v);
			Overlay::PublishQuickGps(v);
			return;
		}

		// Close on R3 + D-Pad Left or Circle
		if (((held & kOpen) == kOpen && (pressed & kOpen)) || (pressed & SCE_PAD_BUTTON_CIRCLE)) {
			Close((pressed & SCE_PAD_BUTTON_CIRCLE) ? SCE_PAD_BUTTON_CIRCLE : kOpen);
			Sound::Play(Sound::BACK);
		} else {
			bool stepL = Input::Repeat(SCE_PAD_BUTTON_LEFT)  && !(held & SCE_PAD_BUTTON_R3);
			bool stepR = Input::Repeat(SCE_PAD_BUTTON_RIGHT) && !(held & SCE_PAD_BUTTON_R3);
			bool stepU = Input::Repeat(SCE_PAD_BUTTON_UP);
			bool stepD = Input::Repeat(SCE_PAD_BUTTON_DOWN);
			bool grpL  = Input::Repeat(SCE_PAD_BUTTON_L1);
			bool grpR  = Input::Repeat(SCE_PAD_BUTTON_R1);

			if (nav.catCount > 0) {
				int selIdx = FindCatIndex(nav, s_selCatId);
				if (selIdx < 0) { selIdx = 0; s_selCatId = nav.cats[0].cat; }

				if ((stepL || stepR) && nav.catCount > 1) {
					int dir = stepR ? +1 : -1;
					selIdx = (selIdx + dir + nav.catCount) % nav.catCount;
					s_selCatId = nav.cats[selIdx].cat;
					s_lastSlideDir = (int8_t)dir;
					s_slideSeq++;
					Sound::Play(Sound::MOVE);
				} else if ((grpL || grpR) && nav.catCount > 1) {
					int dir = grpR ? +1 : -1;
					uint8_t curGrp = nav.cats[selIdx].group;
					int found = -1;
					for (int step = 1; step < nav.catCount; step++) {
						int cand = (selIdx + dir * step + nav.catCount * 2) % nav.catCount;
						if (nav.cats[cand].group != curGrp) { found = cand; break; }
					}
					if (found >= 0) {
						s_selCatId = nav.cats[found].cat;
						s_lastSlideDir = (int8_t)dir;
						s_slideSeq++;
						Sound::Play(Sound::TAB);
					}
				}

				const Engine::NavCatState& curCat = nav.cats[FindCatIndex(nav, s_selCatId) >= 0 ? FindCatIndex(nav, s_selCatId) : 0];
				if ((stepU || stepD) && curCat.spotCount > 1) {
					int curSp = s_spotByCat[curCat.cat];
					int dir = stepD ? +1 : -1;
					curSp = (curSp + dir + curCat.spotCount) % curCat.spotCount;
					s_spotByCat[curCat.cat] = curSp;
					Sound::Play(Sound::MOVE);
				}

				int spIdx = s_spotByCat[curCat.cat];
				if (spIdx < 0 || spIdx >= curCat.spotCount) spIdx = 0;
				const Engine::NavSpot& sp = curCat.spots[spIdx];

				if (pressed & SCE_PAD_BUTTON_CROSS) {
					Engine::QueueWaypoint(sp.x, sp.y, sp.z, curCat.cat, curCat.icon, curCat.accentRgb, sp.name, sp.place);
					Sound::Play(Sound::ACTIVATE);
					char sub[48];
					char dStr[16];
					FormatDist(sp.distM, dStr, (int)sizeof(dStr), false);
					snprintf(sub, sizeof(sub), "%s - %s", sp.name, dStr);
					Overlay::ShowToast(nav.nativeWaypointReady ? "GPS Route Set" : "Compass Locked", sub, curCat.icon);
					Close(SCE_PAD_BUTTON_CROSS);
				} else if (pressed & SCE_PAD_BUTTON_TRIANGLE) {
					Engine::QueueTeleport(sp.x, sp.y, sp.z);
					Sound::Play(Sound::ACTIVATE);
					Overlay::ShowToast("Warped", sp.name, curCat.icon);
					Close(SCE_PAD_BUTTON_TRIANGLE);
				} else if (pressed & SCE_PAD_BUTTON_SQUARE) {
					if (nav.route.active) {
						Engine::QueueClearWaypoint();
						Sound::Play(Sound::DEACTIVATE);
						Overlay::ShowToast("Quick GPS", "Route cleared", Menu::ICON_COMPASS);
					} else {
						Sound::Play(Sound::DENIED);
					}
				}
			} else if (pressed & SCE_PAD_BUTTON_SQUARE) {
				if (nav.route.active) {
					Engine::QueueClearWaypoint();
					Sound::Play(Sound::DEACTIVATE);
					Overlay::ShowToast("Quick GPS", "Route cleared", Menu::ICON_COMPASS);
				} else {
					Sound::Play(Sound::DENIED);
				}
			} else if (pressed & (SCE_PAD_BUTTON_CROSS | SCE_PAD_BUTTON_TRIANGLE)) {
				Sound::Play(Sound::DENIED);
			}
		}
	}

	// Re-fetch snapshot if route state just queued, then publish to overlay
	View v;
	BuildView(nav, v);
	Overlay::PublishQuickGps(v);
}

} // namespace QuickGps
