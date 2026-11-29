#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int32_t SceUserServiceUserId;
int sceUserServiceGetInitialUser(SceUserServiceUserId* userId);

#ifdef __cplusplus
}
#endif
