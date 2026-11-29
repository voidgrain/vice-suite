#pragma once
#include <stdint.h>
#include <user_service/user_service_api.h>

#ifdef __cplusplus
extern "C" {
#endif

enum SceNpState {
    SCE_NP_STATE_UNKNOWN = 0,
    SCE_NP_STATE_SIGNED_OUT = 1,
    SCE_NP_STATE_SIGNED_IN = 2,
};

enum SceNpReachabilityState {
    SCE_NP_REACHABILITY_STATE_UNAVAILABLE = 0,
    SCE_NP_REACHABILITY_STATE_AVAILABLE = 1,
    SCE_NP_REACHABILITY_STATE_REACHABLE = 2,
};

int sceNpGetState(SceUserServiceUserId userId, SceNpState* state);
int sceNpGetNpReachabilityState(SceUserServiceUserId userId, SceNpReachabilityState* state);

#ifdef __cplusplus
}
#endif
