#pragma once
#include <stdint.h>

namespace QuickGps { struct View; }

// Draws the menu, Quick GPS Optical Lens Carousel, and native HUD toasts straight into the display buffer.

namespace Overlay {
	void Start();
	void Poll();                      // call every ~0.15-0.5 ms
	bool NearVblank();                // true within ~4 ms of predicted VBlank (defer non-urgent work)
	void Publish(bool open);          // called by Menu::Tick
	void PublishQuickGps(const QuickGps::View& view); // called by QuickGps::Tick
	void ShowToast(const char* title, const char* subtitle, uint8_t menuIcon = 16, bool amberDot = false);
	void ShowWelcomeToast(const char* name, const char* credit, uint32_t durationMs = 6000);
	void ShowTrackerPromptToast(const char* title, uint32_t durationMs = 5000);
	void DismissTrackerPromptToast();
	bool ToastActive();
	void SetVideoHandle(int32_t handle);
}
