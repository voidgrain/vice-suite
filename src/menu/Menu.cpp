#include "Menu.h"
#include "core/Input.h"
#include "overlay/Overlay.h"
#include "core/PinStore.h"
#include "core/Sound.h"
#include <kernel.h>
#include <pad.h>
#include <stdio.h>
#include <string.h>

namespace Menu {

namespace {
	const uint32_t kOpen = SCE_PAD_BUTTON_R3 | SCE_PAD_BUTTON_RIGHT;
	const uint32_t kUsed = SCE_PAD_BUTTON_UP | SCE_PAD_BUTTON_DOWN | SCE_PAD_BUTTON_LEFT | SCE_PAD_BUTTON_RIGHT |
		SCE_PAD_BUTTON_CROSS | SCE_PAD_BUTTON_CIRCLE | SCE_PAD_BUTTON_SQUARE | SCE_PAD_BUTTON_TRIANGLE |
		SCE_PAD_BUTTON_L1 | SCE_PAD_BUTTON_R1 | SCE_PAD_BUTTON_L2 | SCE_PAD_BUTTON_R2 | SCE_PAD_BUTTON_R3;
	const int kMaxTabs = 8, kMaxDepth = 8, kMaxItems = 300;

	struct TabDef {
		Page page;
		ActiveCheck hasActive;
		char title[40];
		char subtitle[48];
		uint8_t icon;
		bool autoHideEmpty;
		int savedSel;
		int savedScroll;
	};

	struct Level { Page page; char title[48]; int selected; int scrollFirst; };

	TabDef s_tabs[kMaxTabs];
	int s_tabCount = 0;
	int s_curTab = 0;
	bool s_initedTab = false;

	Level s_stack[kMaxDepth];
	int s_depth = 0;
	bool s_open = false;

	Item s_items[kMaxItems];
	int s_count = 0;

	bool s_select = false, s_left = false, s_right = false, s_pinToggle = false, s_triPress = false;
	bool s_letterNav = false;
	Page s_next = nullptr;
	const char* s_nextTitle = nullptr;

	int s_confirmTab = -1, s_confirmDepth = -1, s_confirmRow = -1;
	uint64_t s_confirmUntilMs = 0;

	int s_shakeTab = -1, s_shakeDepth = -1, s_shakeRow = -1;
	uint64_t s_shakeStartMs = 0;

	inline uint64_t NowMs() { return sceKernelGetProcessTime() / 1000; }

	void ClearConfirm()
	{
		s_confirmTab = -1;
		s_confirmDepth = -1;
		s_confirmRow = -1;
		s_confirmUntilMs = 0;
	}

	void TriggerDeniedShake()
	{
		s_shakeTab = s_curTab;
		s_shakeDepth = s_depth;
		s_shakeRow = s_stack[s_depth].selected;
		s_shakeStartMs = NowMs();
	}

	inline char UpperCh(char c)
	{
		return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
	}

	bool IsTabVisible(int idx)
	{
		if (idx < 0 || idx >= s_tabCount) return false;
		if (s_tabs[idx].autoHideEmpty) return PinStore::PinCount() > 0;
		return true;
	}

	int FirstVisibleTab()
	{
		for (int i = 0; i < s_tabCount; i++) {
			if (IsTabVisible(i)) return i;
		}
		return 0;
	}

	int StepVisibleTab(int from, int dir)
	{
		if (s_tabCount <= 0) return 0;
		int idx = from;
		for (int i = 0; i < s_tabCount; i++) {
			idx = (idx + dir + s_tabCount) % s_tabCount;
			if (IsTabVisible(idx)) return idx;
		}
		return from;
	}

	void ActivateTab(int tabIdx)
	{
		if (s_tabCount <= 0) return;
		if (!IsTabVisible(tabIdx)) tabIdx = FirstVisibleTab();
		if (s_initedTab && s_curTab >= 0 && s_curTab < s_tabCount && s_depth == 0) {
			s_tabs[s_curTab].savedSel = s_stack[0].selected;
			s_tabs[s_curTab].savedScroll = s_stack[0].scrollFirst;
		}
		s_curTab = tabIdx;
		s_initedTab = true;
		s_depth = 0;
		s_stack[0].page = s_tabs[tabIdx].page;
		snprintf(s_stack[0].title, sizeof(s_stack[0].title), "%s", s_tabs[tabIdx].title);
		s_stack[0].selected = s_tabs[tabIdx].savedSel;
		s_stack[0].scrollFirst = s_tabs[tabIdx].savedScroll;
	}

	Item* Add(const char* text, bool disabled, uint8_t icon, bool isSection, const char* desc)
	{
		if (s_count >= kMaxItems) return nullptr;
		Item* it = &s_items[s_count++];
		snprintf(it->text, sizeof(it->text), "%s", text ? text : "");
		it->value[0] = 0;
		snprintf(it->desc, sizeof(it->desc), "%s", desc ? desc : "");
		it->pinKey[0] = 0;
		it->crossLabel[0] = 0;
		it->icon = icon;
		it->keyBtn = BTN_NONE;
		it->intStyle = INT_PLAIN;
		it->intVal = 0;
		it->intMin = 0;
		it->intMax = 0;
		it->disabled = disabled;
		it->pinned = false;
		it->isSection = isSection;
		it->activeVal = false;
		it->hasChevron = false;
		it->isToggle = false;
		it->isInt = false;
		it->isSpawn = false;
		it->hasTriSave = false;
		it->hasSqClear = false;
		it->confirming = false;
		return it;
	}

	bool Current() { return s_count - 1 == s_stack[s_depth].selected; }

	int StepSelectable(int from, int dir)
	{
		if (s_count <= 0) return 0;
		int idx = from;
		for (int i = 0; i < s_count; i++) {
			idx = (idx + dir + s_count) % s_count;
			if (!s_items[idx].isSection) return idx;
		}
		return from >= 0 && from < s_count ? from : 0;
	}

	int StepLetterGroup(int from, int dir)
	{
		if (s_count <= 0) return 0;
		char cur = UpperCh(s_items[from].text[0]);
		if (dir > 0) {
			int idx = from;
			for (int i = 0; i < s_count; i++) {
				idx = (idx + 1) % s_count;
				if (!s_items[idx].isSection && UpperCh(s_items[idx].text[0]) != cur) return idx;
			}
			return from;
		}

		int gStart = from;
		for (int i = 0; i < s_count; i++) {
			int prev = StepSelectable(gStart, -1);
			if (prev == gStart || UpperCh(s_items[prev].text[0]) != cur) break;
			if (prev > gStart) break;
			gStart = prev;
		}
		int tgt = StepSelectable(gStart, -1);
		char tgtCh = UpperCh(s_items[tgt].text[0]);
		if (tgtCh == cur) return tgt;
		for (int i = 0; i < s_count; i++) {
			int prev = StepSelectable(tgt, -1);
			if (prev == tgt || UpperCh(s_items[prev].text[0]) != tgtCh) break;
			if (prev > tgt) break;
			tgt = prev;
		}
		return tgt;
	}

	int StepSectionOrPage(int from, int dir)
	{
		if (s_count <= 0) return 0;
		int secStarts[16];
		int secCount = 0;
		for (int i = 0; i < s_count; i++) {
			if (s_items[i].isSection && i + 1 < s_count && !s_items[i + 1].isSection) {
				if (secCount < 16) secStarts[secCount++] = i + 1;
			}
		}
		if (secCount >= 2) {
			if (dir > 0) {
				for (int s = 0; s < secCount; s++) {
					if (secStarts[s] > from) return secStarts[s];
				}
				return secStarts[0];
			} else {
				for (int s = secCount - 1; s >= 0; s--) {
					if (secStarts[s] < from) return secStarts[s];
				}
				return secStarts[secCount - 1];
			}
		}
		int idx = from;
		for (int step = 0; step < 6; step++) {
			int nxt = idx + dir;
			while (nxt >= 0 && nxt < s_count && s_items[nxt].isSection) nxt += dir;
			if (nxt < 0 || nxt >= s_count) break;
			idx = nxt;
		}
		return idx;
	}

	void BuildPage()
	{
		if (!s_initedTab || !IsTabVisible(s_curTab)) {
			ActivateTab(FirstVisibleTab());
		}
		Level& level = s_stack[s_depth];
		s_count = 0;
		s_next = nullptr;
		s_letterNav = false;
		if (level.page) level.page();
		if (s_count == 0) {
			level.selected = 0;
			level.scrollFirst = 0;
		} else {
			if (level.selected >= s_count) level.selected = s_count - 1;
			if (level.selected < 0) level.selected = 0;
			if (s_items[level.selected].isSection) {
				level.selected = StepSelectable(level.selected - 1, +1);
			}
		}
	}

	void BuildPageWithoutInput()
	{
		s_select = s_left = s_right = s_pinToggle = s_triPress = false;
		BuildPage();
	}

	void HandlePin(Item* it, const char* pinKey)
	{
		if (!it || !pinKey || !pinKey[0]) return;
		snprintf(it->pinKey, sizeof(it->pinKey), "%s", pinKey);
		if (Current() && s_pinToggle) {
			bool pinnedNow = PinStore::TogglePin(pinKey);
			Sound::Play(pinnedNow ? Sound::ACTIVATE : Sound::DEACTIVATE);
			Overlay::ShowToast(it->text,
				pinnedNow ? "Pinned to Quick Access" : "Removed from Pinned",
				ICON_PIN, pinnedNow);
		}
		it->pinned = PinStore::IsPinned(pinKey);
	}
}

void ClearTabs()
{
	s_tabCount = 0;
	s_curTab = 0;
	s_initedTab = false;
	s_depth = 0;
}

void AddTab(const char* title, const char* subtitle, Page page, uint8_t icon,
	ActiveCheck hasActive, bool autoHideEmpty)
{
	if (s_tabCount >= kMaxTabs) return;
	TabDef& t = s_tabs[s_tabCount++];
	t.page = page;
	t.hasActive = hasActive;
	snprintf(t.title, sizeof(t.title), "%s", title ? title : "");
	snprintf(t.subtitle, sizeof(t.subtitle), "%s", subtitle ? subtitle : "");
	t.icon = icon;
	t.autoHideEmpty = autoHideEmpty;
	t.savedSel = 0;
	t.savedScroll = 0;
}

bool IsOpen() { return s_open; }

void Close(uint32_t releaseMask)
{
	if (!s_open) return;
	if (s_curTab >= 0 && s_curTab < s_tabCount) {
		s_tabs[s_curTab].savedSel = s_stack[0].selected;
		s_tabs[s_curTab].savedScroll = s_stack[0].scrollFirst;
	}
	s_open = false;
	ClearConfirm();
	s_shakeStartMs = 0;
	Input::Block(0);
	if (releaseMask) Input::BlockUntilReleased(releaseMask);
}

void Tick()
{
	Input::Poll();
	uint32_t held = Input::Held();

	if (!s_open) {
		if ((held & kOpen) == kOpen && (Input::Pressed() & kOpen)) {
			s_open = true;
			Input::Block(kUsed);
			if (!s_initedTab) ActivateTab(FirstVisibleTab());
			else if (!IsTabVisible(s_curTab)) ActivateTab(FirstVisibleTab());
			BuildPageWithoutInput();
			Sound::Play(Sound::SELECT);
		}
		Overlay::Publish(s_open);
		return;
	}

	uint32_t pressed = Input::Pressed();

	// Instant close from any submenu depth using the same R3 + D-Pad Right combo
	if ((held & kOpen) == kOpen && (pressed & kOpen)) {
		Close(kOpen);
		Sound::Play(Sound::BACK);
		Overlay::Publish(s_open);
		return;
	}

	if (pressed & SCE_PAD_BUTTON_CIRCLE) {
		ClearConfirm();
		if (s_depth > 0) {
			s_depth--;
			BuildPageWithoutInput();
		} else {
			Close(SCE_PAD_BUTTON_CIRCLE);
		}
		Sound::Play(Sound::BACK);
		Overlay::Publish(s_open);
		return;
	}

	// L1 / R1 switch tabs directly from any level
	bool tabPrev = Input::Repeat(SCE_PAD_BUTTON_L1);
	bool tabNext = Input::Repeat(SCE_PAD_BUTTON_R1);
	if (tabPrev || tabNext) {
		ClearConfirm();
		int nxtTab = StepVisibleTab(s_curTab, tabNext ? +1 : -1);
		if (nxtTab != s_curTab || s_depth > 0) {
			ActivateTab(nxtTab);
			BuildPageWithoutInput();
			Sound::Play(Sound::TAB);
		}
		Overlay::Publish(s_open);
		return;
	}

	s_select = (pressed & SCE_PAD_BUTTON_CROSS) != 0;
	s_pinToggle = (pressed & SCE_PAD_BUTTON_SQUARE) != 0;
	s_triPress = (pressed & SCE_PAD_BUTTON_TRIANGLE) != 0;
	s_left = Input::Repeat(SCE_PAD_BUTTON_LEFT);
	s_right = Input::Repeat(SCE_PAD_BUTTON_RIGHT) && !(held & SCE_PAD_BUTTON_R3);
	bool up = Input::Repeat(SCE_PAD_BUTTON_UP);
	bool down = Input::Repeat(SCE_PAD_BUTTON_DOWN);
	bool pagePrev = Input::Repeat(SCE_PAD_BUTTON_L2);
	bool pageNext = Input::Repeat(SCE_PAD_BUTTON_R2);
	BuildPage();
	if (!s_open) {
		Overlay::Publish(false);
		return;
	}

	// If pin/unpin or direct slot action modified state, rebuild cleanly
	if (s_pinToggle || s_triPress) {
		if (!IsTabVisible(s_curTab)) ActivateTab(FirstVisibleTab());
		BuildPageWithoutInput();
	}

	if (s_count > 0) {
		Level& curLvl = s_stack[s_depth];
		int prevSel = curLvl.selected;
		bool curIsInt = s_items[curLvl.selected].isInt;
		if (up)   curLvl.selected = StepSelectable(curLvl.selected, -1);
		if (down) curLvl.selected = StepSelectable(curLvl.selected, +1);
		if (pagePrev) curLvl.selected = StepSectionOrPage(curLvl.selected, -1);
		if (pageNext) curLvl.selected = StepSectionOrPage(curLvl.selected, +1);
		if (s_letterNav && !curIsInt && (s_left || s_right)) {
			int nxt = StepLetterGroup(curLvl.selected, s_right ? +1 : -1);
			if (nxt != curLvl.selected) curLvl.selected = nxt;
		}
		if (curLvl.selected != prevSel) {
			ClearConfirm();
			s_shakeStartMs = 0;
			Sound::Play(Sound::MOVE);
		}
	}

	if (s_next && s_depth < kMaxDepth - 1) {
		ClearConfirm();
		Level& n = s_stack[++s_depth];
		n.page = s_next;
		snprintf(n.title, sizeof(n.title), "%s", s_nextTitle);
		n.selected = 0;
		n.scrollFirst = 0;
		BuildPageWithoutInput();
	}

	Overlay::Publish(s_open);
}

bool Action(const char* text, bool disabled, uint8_t icon, const char* pinKey, const char* desc, bool isSpawn, uint8_t keyBtn, const char* badge)
{
	Item* it = Add(text, disabled, icon, false, desc);
	if (!it) return false;
	it->keyBtn = keyBtn;
	it->isSpawn = isSpawn;
	it->hasChevron = !isSpawn && !disabled;
	if (badge && badge[0]) snprintf(it->value, sizeof(it->value), "%s", badge);
	HandlePin(it, pinKey);
	if (Current() && s_select) {
		if (disabled) {
			TriggerDeniedShake();
			Sound::Play(Sound::DENIED);
			return false;
		}
		Sound::Play(Sound::ACTIVATE);
		return true;
	}
	return false;
}

bool ConfirmAction(const char* text, const char* confirmText, bool disabled, uint8_t icon, const char* pinKey, const char* desc)
{
	int rowIdx = s_count;
	uint64_t now = NowMs();
	if (s_confirmUntilMs > 0 && now >= s_confirmUntilMs) ClearConfirm();
	bool armed = !disabled && (s_confirmTab == s_curTab && s_confirmDepth == s_depth && s_confirmRow == rowIdx && now < s_confirmUntilMs);

	Item* it = Add(armed ? confirmText : text, disabled, icon, false,
		armed ? "Press Cross again to confirm, or move away to cancel." : desc);
	if (!it) return false;
	it->hasChevron = !disabled && !armed;
	it->confirming = armed;
	if (armed) {
		snprintf(it->value, sizeof(it->value), "CONFIRM");
		snprintf(it->crossLabel, sizeof(it->crossLabel), "CONFIRM");
	}
	HandlePin(it, pinKey);

	if (Current() && s_select) {
		if (disabled) {
			TriggerDeniedShake();
			Sound::Play(Sound::DENIED);
			return false;
		}
		if (!armed) {
			s_confirmTab = s_curTab;
			s_confirmDepth = s_depth;
			s_confirmRow = rowIdx;
			s_confirmUntilMs = now + 3000u;
			snprintf(it->text, sizeof(it->text), "%s", confirmText ? confirmText : text);
			snprintf(it->desc, sizeof(it->desc), "Press Cross again to confirm, or move away to cancel.");
			snprintf(it->value, sizeof(it->value), "CONFIRM");
			snprintf(it->crossLabel, sizeof(it->crossLabel), "CONFIRM");
			it->hasChevron = false;
			it->confirming = true;
			Sound::Play(Sound::SELECT);
			return false;
		}
		ClearConfirm();
		Sound::Play(Sound::ACTIVATE);
		return true;
	}
	return false;
}

SlotResult SlotAction(const char* text, bool occupied, bool disabled, uint8_t icon, const char* badge, const char* desc)
{
	Item* it = Add(text, disabled, icon, false, desc);
	if (!it) return SLOT_NONE;
	it->hasChevron = !disabled;
	it->hasTriSave = !disabled && occupied;
	it->hasSqClear = !disabled && occupied;
	if (!disabled) snprintf(it->crossLabel, sizeof(it->crossLabel), "%s", occupied ? "WARP" : "SAVE");
	if (badge && badge[0]) snprintf(it->value, sizeof(it->value), "%s", badge);

	if (Current()) {
		if (s_select) {
			if (disabled) {
				TriggerDeniedShake();
				Sound::Play(Sound::DENIED);
				return SLOT_NONE;
			}
			Sound::Play(Sound::ACTIVATE);
			return SLOT_CROSS;
		}
		if (s_triPress) {
			if (disabled) {
				TriggerDeniedShake();
				Sound::Play(Sound::DENIED);
				return SLOT_NONE;
			}
			Sound::Play(Sound::ACTIVATE);
			return SLOT_TRIANGLE;
		}
		if (s_pinToggle && occupied) {
			if (disabled) {
				TriggerDeniedShake();
				Sound::Play(Sound::DENIED);
				return SLOT_NONE;
			}
			Sound::Play(Sound::DEACTIVATE);
			return SLOT_SQUARE;
		}
	}
	return SLOT_NONE;
}

bool Toggle(const char* text, bool* value, bool disabled, uint8_t icon, const char* pinKey, const char* desc, uint8_t keyBtn)
{
	Item* it = Add(text, disabled, icon, false, desc);
	if (!it) return false;
	it->keyBtn = keyBtn;
	it->isToggle = true;
	HandlePin(it, pinKey);
	bool changed = false;
	if (Current() && s_select) {
		if (disabled) {
			TriggerDeniedShake();
			Sound::Play(Sound::DENIED);
		} else {
			*value = !*value;
			Sound::Play(*value ? Sound::ACTIVATE : Sound::DEACTIVATE);
			changed = true;
		}
	}
	it->activeVal = *value;
	snprintf(it->value, sizeof(it->value), "%s", *value ? "On" : "Off");
	return changed;
}

bool Int(const char* text, int* value, int min, int max, int step, bool disabled, uint8_t icon,
	const char* fmt, const char* zeroLabel, uint8_t style, const char* desc)
{
	Item* it = Add(text, disabled, icon, false, desc);
	if (!it) return false;
	it->isInt = true;
	it->intStyle = style;
	it->intMin = (int16_t)min;
	it->intMax = (int16_t)max;
	bool changed = false;
	if (Current()) {
		if (disabled && (s_select || s_left || s_right)) {
			TriggerDeniedShake();
			Sound::Play(Sound::DENIED);
		} else if (!disabled) {
			if (s_left)  { *value = *value - step < min ? max : *value - step; changed = true; Sound::Play(Sound::MOVE); }
			if (s_right) { *value = *value + step > max ? min : *value + step; changed = true; Sound::Play(Sound::MOVE); }
			if (s_select) { changed = true; Sound::Play(Sound::ACTIVATE); }
		}
	}
	it->intVal = (int16_t)*value;
	if (zeroLabel && *value == 0) {
		snprintf(it->value, sizeof(it->value), "%s", zeroLabel);
	} else if (fmt) {
		snprintf(it->value, sizeof(it->value), fmt, *value);
	} else {
		snprintf(it->value, sizeof(it->value), "%d", *value);
	}
	return changed;
}

bool Choice(const char* text, int* value, const char* const* labels, int count, bool disabled,
	uint8_t icon, const char* desc)
{
	Item* it = Add(text, disabled, icon, false, desc);
	if (!it || count <= 0) return false;
	it->isInt = true;
	it->intStyle = INT_PLAIN;
	if (*value < 0) *value = 0;
	if (*value >= count) *value = count - 1;
	bool changed = false;
	if (Current()) {
		if (disabled && (s_select || s_left || s_right)) {
			TriggerDeniedShake();
			Sound::Play(Sound::DENIED);
		} else if (!disabled) {
			if (s_left)  { *value = (*value - 1 < 0) ? (count - 1) : (*value - 1); changed = true; Sound::Play(Sound::MOVE); }
			if (s_right) { *value = (*value + 1 >= count) ? 0 : (*value + 1); changed = true; Sound::Play(Sound::MOVE); }
			if (s_select) { changed = true; Sound::Play(Sound::ACTIVATE); }
		}
	}
	const char* lbl = (labels && labels[*value]) ? labels[*value] : "";
	snprintf(it->value, sizeof(it->value), "%s", lbl);
	return changed;
}

void Sub(const char* text, Page page, uint8_t icon, const char* badge, const char* desc)
{
	Item* it = Add(text, false, icon, false, desc);
	if (!it) return;
	it->hasChevron = true;
	if (badge && badge[0]) snprintf(it->value, sizeof(it->value), "%s", badge);
	if (Current() && s_select) { Sound::Play(Sound::SELECT); s_next = page; s_nextTitle = it->text; }
}

void Section(const char* text)
{
	Add(text, true, ICON_NONE, true, nullptr);
}

void Label(const char* text, const char* value, uint8_t icon, const char* desc)
{
	Item* it = Add(text, true, icon, false, desc);
	if (it && value) snprintf(it->value, sizeof(it->value), "%s", value);
}

void SetLetterNav(bool on) { s_letterNav = on; }
bool LetterNav() { return s_letterNav; }

int VisibleTabCount()
{
	int n = 0;
	for (int i = 0; i < s_tabCount; i++) {
		if (IsTabVisible(i)) n++;
	}
	return n;
}

void GetVisibleTab(int visIdx, TabInfo* out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	int n = 0;
	for (int i = 0; i < s_tabCount; i++) {
		if (!IsTabVisible(i)) continue;
		if (n == visIdx) {
			snprintf(out->title, sizeof(out->title), "%s", s_tabs[i].title);
			out->icon = s_tabs[i].icon;
			out->active = (i == s_curTab);
			out->hasActiveCheats = s_tabs[i].hasActive ? s_tabs[i].hasActive() : false;
			return;
		}
		n++;
	}
}

int Depth() { return s_depth; }
const char* CurrentTitle() { return s_stack[s_depth].title; }
const char* SubTitle()
{
	if (s_depth > 0) return s_stack[0].title;
	if (s_curTab >= 0 && s_curTab < s_tabCount) return s_tabs[s_curTab].subtitle;
	return "";
}
int ItemCount() { return s_count; }
const Item& GetItem(int i) { return s_items[i]; }
int Selected() { return s_stack[s_depth].selected; }
int ScrollFirst() { return s_stack[s_depth].scrollFirst; }
void SetScrollFirst(int first) { s_stack[s_depth].scrollFirst = first; }

int8_t DeniedShakeOffset()
{
	if (!s_shakeStartMs) return 0;
	if (s_shakeTab != s_curTab || s_shakeDepth != s_depth || s_shakeRow != s_stack[s_depth].selected) {
		s_shakeStartMs = 0;
		return 0;
	}
	uint64_t el = NowMs() - s_shakeStartMs;
	if (el >= 210u) {
		s_shakeStartMs = 0;
		return 0;
	}
	static const int8_t kWave[7] = { -10, 10, -8, 7, -5, 3, 0 };
	uint32_t idx = (uint32_t)(el / 30u);
	return (idx < 7u) ? kWave[idx] : 0;
}

}
