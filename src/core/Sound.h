#pragma once
#include <stdint.h>

namespace Sound {

enum Effect : uint32_t {
	NONE       = 0,
	MOVE       = 1,
	SELECT     = 2,
	BACK       = 3,
	ACTIVATE   = 4,
	DEACTIVATE = 5,
	TAB        = 6,
	DENIED     = 7,
};

void Start(uint64_t ebootBase, uint64_t ebootEnd);
void Play(Effect fx);

}
