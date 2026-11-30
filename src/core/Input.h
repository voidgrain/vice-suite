#pragma once
#include <stdint.h>

namespace Input {
	bool Install(uint64_t base, uint64_t end);

	void Poll();                       // once per menu tick
	uint32_t Held();
	uint32_t Pressed();                // went down since the last Poll
	bool Repeat(uint32_t button);      // pressed, then auto-repeat while held

	uint8_t LeftStickX();              // 0..255 (128 = center)
	uint8_t LeftStickY();              // 0..255 (128 = center)
	uint8_t RightStickX();             // 0..255 (128 = center)
	uint8_t L2();                      // 0..255
	uint8_t R2();                      // 0..255

	void Block(uint32_t mask);              // hide these buttons from the game (0 = none)
	void BlockPrompt(uint32_t mask);        // hide a single contextual prompt button from the game
	void BlockUntilReleased(uint32_t mask); // keep hiding these buttons until physically released
	void BlockNoClip(bool on);              // hide left stick + L2/R2/L3 while flying
}
