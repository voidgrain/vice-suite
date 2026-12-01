#pragma once
#include <stdint.h>

namespace VideoOut {
	bool Install(uint64_t base, uint64_t end);

	int BufferCount();
	uint32_t BufferGen();
	uint64_t BufferAddress(int index);
	uint64_t FlipSeq();
	int32_t FlipBuffer();
}
