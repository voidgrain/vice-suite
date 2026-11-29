#pragma once
#include <stdint.h>

// Draws the menu and native HUD toasts with the CPU straight into the game's display buffer.

namespace Overlay {
	void Start();
	void Poll();                      // call every ~0.5 ms
	void Publish(bool open);          // called by Menu::Tick
	void ShowToast(const char* title, const char* subtitle, uint8_t menuIcon = 16, bool amberDot = false);
	void ShowWelcomeToast(const char* name, const char* credit, uint32_t durationMs = 6000);
	bool ToastActive();
	void SetVideoHandle(int32_t handle);
}
