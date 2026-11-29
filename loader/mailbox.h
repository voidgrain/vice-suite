#pragma once
#include <stdint.h>

namespace Loader {

void ReplacePreviousDaemon();
int  ServiceMailboxOnce(int sock, int32_t pid, uint64_t mailboxAddr);

} // namespace Loader
