#pragma once
#include <stdint.h>

namespace Loader {

int InjectIntoGame(int sock, int32_t gamePid, uint64_t ebootBase,
    uint64_t lkBase, uint64_t lkEnd,
    uint64_t origPad, bool enableMailboxDaemon, uint64_t* outMailboxAddr = nullptr);

} // namespace Loader
