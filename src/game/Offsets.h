#pragma once
#include <stdint.h>

// PPSA38500 01.002.001. All values are relative to the eboot.bin image base.

namespace Offsets {

// import slots (eboot.bin GOT — firmware-independent for PPSA38500 01.002.001)
const uint64_t GOT_sceKernelOpen               = 0xA3EA198;
const uint64_t GOT_sceKernelClose              = 0xA3EA1A0;
const uint64_t GOT_sceKernelWrite              = 0xA3EA378;
const uint64_t GOT_sceAudioOutOpen             = 0xA3EA508;
const uint64_t GOT_sceAudioOutOutput           = 0xA3EA510;
const uint64_t GOT_sceKernelUsleep             = 0xA3EA628;
const uint64_t GOT_sceKernelRead               = 0xA3EA638;
const uint64_t GOT_sceKernelMkdir              = 0xA3EA668;
const uint64_t GOT_scePadReadState             = 0xA3EA780;
const uint64_t GOT_scePthreadMutexInit         = 0xA3EA890;
const uint64_t GOT_scePthreadMutexLock         = 0xA3EA8D0;
const uint64_t GOT_scePthreadMutexUnlock       = 0xA3EA8E0;
const uint64_t GOT_scePthreadAttrInit          = 0xA3EA8E8;
const uint64_t GOT_scePthreadAttrDestroy       = 0xA3EA910;
const uint64_t GOT_scePthreadAttrSetstacksize  = 0xA3EA940;
const uint64_t GOT_scePthreadCreate            = 0xA3EA958;
const uint64_t GOT_sceKernelMprotect           = 0xA3EA9A8;
const uint64_t GOT_sceKernelVirtualQuery       = 0xA3EA9C0;
const uint64_t GOT_sceVideoOutRegisterBuffers2 = 0xA3EAA28;
const uint64_t GOT_sceVideoOutSubmitFlip       = 0xA3EAA70;
const uint64_t GOT_sceVideoOutGetFlipStatus    = 0xA3EAA78;
const uint64_t GOT_sceAgcDcbSetFlip            = 0xA3EB6C0;

const uint64_t ImageSize    = 0xE7C8000;
const uint64_t MinImageSize = 0xE700000;

// cheat effect table, 16 function pointers
const uint64_t CheatTable      = 0x9ECE1D0;
const uint64_t CheatHealRepair = 0x53775C0;
const uint64_t CheatWantedUp   = 0x5377AC0;
const uint64_t CheatWantedDown = 0x5377D50;
const uint64_t CheatWeather    = 0x53780C0;

// functions
const uint64_t PhysicsUnlock        = 0x1000;     // (void* physicsSingleton)
const uint64_t PhysicsLock          = 0x1050;     // (void* physicsSingleton)
const uint64_t GetVehPartsComp      = 0x28BDB0;   // (u32 vehHandle) -> vehPartsComp*
const uint64_t GetPhysicsCollider   = 0x497140;   // (u32 entityHandle) -> collider*
const uint64_t GetPedDamage         = 0x5F3320;   // (u32 pedHandle) -> vital/life comp*
const uint64_t GetVehCustomItemComp = 0x69CB50;   // (u32 vehHandle) -> customItemComp*
const uint64_t StreamReadyA         = 0x693730;   // (u16* req) -> bool
const uint64_t StreamReadyB         = 0x685DF0;   // (u16* req) -> bool
const uint64_t StreamRelease        = 0x6B9DA0;   // (u16* req)
const uint64_t SyncEntLookup        = 0xDFB600;   // (u32 entityHandle) -> syncObj*
const uint64_t GetPlayerComp        = 0x1637050;  // (u32 handle) -> comp*
const uint64_t GetCrimObj           = 0x1642400;  // () -> crimObj*
const uint64_t GetCrimState         = 0x1642630;  // () -> int (7 = ready)
const uint64_t ExplodeRelease       = 0x1832910;  // (void* ptr, void** slot)
const uint64_t StreamRequest        = 0x1908520;  // (u16* req, u32* model, ctx, 0, 9, 1, 0, aux)
const uint64_t SetStatValue         = 0x1A4AA80;  // (void* statObj, int value)
const uint64_t GetInvItemCount      = 0x1ADDB30;  // (void* inv, u32 itemHash, u32 groupHash) -> i64
const uint64_t GetPedInventoryComp  = 0x1ADFF60;  // (u32 pedHandle) -> invComp*
const uint64_t SetColliderVelocity  = 0x1E7C8A0;  // (void* sub, __m128 vel)
const uint64_t SetEntityFlag        = 0x1FD29E0;  // (u8* ent, u32 flag, int value)
const uint64_t UpdateInventoryStack = 0x26A0E40;  // (invInner*, inv*, u32* evId, stack*, desc*) -> bool
const uint64_t SetVehicleEngineOn   = 0x27FB7C0;  // (u8* veh, bool on, bool instant, bool disableAuto, float)
const uint64_t RemoveVehCustomItem  = 0x2D44E80;  // (void* customItemComp, u32 itemHash, int flag)
const uint64_t SyncEntApply         = 0x3761070;  // (void* syncObj)
const uint64_t GetCrimMaxFloat      = 0x3A66910;  // (u32 arg, float baseF) -> float
const uint64_t HealthRestore        = 0x4F0C3B0;  // (u32 handle)
const uint64_t SpawnVehicle         = 0x5378380;  // (u64 modelHash)
const uint64_t ClockSetTime         = 0x537AFD0;  // (h, m, s)
const uint64_t SpawnPedClone        = 0x53A8D20;  // (ped*, 1, 0, 0, 0, 0x21, descA, descB) -> handle
const uint64_t SetPlayerWanted      = 0x53ACD60;  // (ped*, level, 1, 1, 1)
const uint64_t SetCrimProfile       = 0x6CADD50;  // (CrimCallArg*)
const uint64_t SetRelationship      = 0x6CAFBC0;  // (RelCallArg*)
const uint64_t VehicleFix           = 0x80FEF80;  // (vehicle*)
const uint64_t ExplodeCall          = 0x82538D0;  // (desc*, 1, 6)

// sentinel / clone descriptor vtables inside 01.002.001 eboot
const uint64_t CloneVtblA           = 0x12D0;
const uint64_t CloneVtblB           = 0x47CB90;

// data
const uint64_t LastCheatVeh         = 0xA753E4C;  // u32 handle
const uint64_t GameStateFlags       = 0xAD94BA0;  // u32 == 0x30003 in free roam
const uint64_t StatMgrGlobal        = 0xB143D30;  // StatMgr* (Jason & Lucia stats)
const uint64_t RelCrimMgrGlobal     = 0xC31F340;  // Relationship & Criminal Profile mgr*
const uint64_t MotionBlurLive       = 0xC62C3EC;  // u8 live MotionBlur toggle
const uint64_t StreamCtx            = 0xCC64B30;
const uint64_t WeatherDayOffset     = 0xD796CC0;  // 8 bytes zeroed on season switch
const uint64_t WeatherTarget        = 0xD796D30;  // i32 scripted transition target (-1 = none)
const uint64_t WeatherForced        = 0xD796D48;  // i32 forced weather (0 = none)
const uint64_t WeatherPinned        = 0xD796D4C;  // i32 script-pinned weather (-1 = none)
const uint64_t WeatherPatternCount  = 0xD7970B0;  // u16
const uint64_t WeatherSets          = 0xD7970B8;  // SetEntry* (4 entries)
const uint64_t WeatherSetCount      = 0xD7970C0;  // u16 (4)
const uint64_t WeatherActive        = 0xD7970C8;  // u32[2] = { setIndex, cycleIndex }
const uint64_t LocalPlayerPed       = 0xDCDBCB0;  // ped*, handle at +0x9C
const uint64_t LocalPlayerVeh       = 0xDCEBCE0;  // vehicle*
const uint64_t GameClock            = 0xDCEC6D0;  // int[8]: wday,day,month(0-11),year,hour,min,sec,ms
const uint64_t CrimAuxGlobal        = 0xDCECE80;  // ptr (+0x40 u32)
const uint64_t ArchetypeMap         = 0xE561800;
const uint64_t EntityPools          = 0xE799500;
const uint64_t VehiclePoolPtr       = 0xE799518;  // EntityPools[3]
const uint64_t PhysicsLockSingleton = 0xE6B6F10;

// SceVideoOut live display globals (01.002.001, firmware-independent)
const uint64_t VideoOutHandle       = 0xE3BD530;  // i32 main SceVideoOut handle
const uint64_t VideoOutBuffers      = 0xE3BEE20;  // SceVideoOutBuffers[6] (stride 0x20, data* at +0x00)
const uint64_t VideoOutWidth        = 0xE7BBA84;  // u32 display width (3840)
const uint64_t VideoOutHeight       = 0xE7BBA88;  // u32 display height (2160)
const uint64_t VideoOutFmt          = 0xE7BBA94;  // u8 format enum (10=HDR PQ, 28/29=SDR)
const uint64_t VideoOutBufCount     = 0xE7BBAC4;  // i32 registered swapchain buffer count

// Quick GPS native minimap, localization & waypoint hooks (01.002.001)
const uint64_t BlipPool             = 0xE769488;  // fwPool<CBlip>*
const uint64_t BlipManager          = 0xE76F508;  // CBlipManager* (map visibility bitmask at +0xA98)
const uint64_t TextBaseIdx          = 0xE76B208;  // u32 base slot index offset
const uint64_t TextGenBits          = 0xE76B20C;  // u32 generation bits (& 0x3F << 22)
const uint64_t TextLangBucketCap    = 0xE76B2F0;  // u32 allocated capacity of language bucket table
const uint64_t TextLangBuckets      = 0xE76B2F8;  // void** active language bucket table
const uint64_t TextLangCount        = 0xE76B314;  // u32 active mounted language group count
const uint64_t TextLangHandles      = 0xE76B318;  // u64* active mounted language handles
const uint64_t TextStoreLock        = 0xE76B330;  // recursive mutex protecting TextStore streaming (0x1050 / 0x1000)
const uint64_t TextLookupSlot       = 0x8BE9B30;  // void*(uint32_t slot, uint32_t gxtHash) pure read-only AVX2 lookup
const uint64_t WaypointMgr          = 0xAFAB588;  // CWaypointMgr* (active CBlip* +0x8, pending +0x2E)
const uint64_t MapScriptFlag        = 0xAF08870;  // u8 dirty flag set by map/waypoint ops
const uint64_t SetNewWaypoint       = 0x528F9E0;  // void(void* wpMgr, const void* opts, __m128 xy, float z)
const uint64_t ClearWaypoint        = 0x524D6E0;  // void(void* wpMgr, int slot0, int a2, int a3)

// verified .text patch & cave RVAs (01.002.001)
const uint64_t PatchVignette1       = 0xA722AF;
const uint64_t PatchVignette2       = 0xA724CD;
const uint64_t PatchLensFlare3      = 0xA727E9;
const uint64_t PatchLensFlare1      = 0xA72FF4;
const uint64_t PatchLensFlare2      = 0xA7300E;
const uint64_t PatchInfAmmoClip     = 0x2427C53;
const uint64_t PatchInfAmmoReserve  = 0x2427CD6;
const uint64_t PatchNoMoneyHook1    = 0x26A1507;
const uint64_t PatchNoMoneyHook2    = 0x26A2317;
const uint64_t PatchNoConfiscHook   = 0x26A231E;
const uint64_t PatchStaminaHook     = 0x2E5D930;
const uint64_t PatchDof             = 0x40252BB;
const uint64_t PatchMotionBlur1     = 0x4067792;
const uint64_t PatchMotionBlur2     = 0x64BBF36;
const uint64_t PatchCloseFix        = 0x65743B2;

// non-overlapping zero caves inside .text padding
const uint64_t CaveStamina          = 0x8F69600;  // 100 bytes (ends 0x8F69664)
const uint64_t CaveNoMoney1         = 0x8F6BE40;  // 54 bytes  (ends 0x8F6BE76)
const uint64_t CaveNoConfisc        = 0x8F6BE80;  // 34 bytes  (ends 0x8F6BEA2)
const uint64_t CaveNoMoney2         = 0x8F6BEC0;  // 45 bytes  (ends 0x8F6BEED)

// inventory & season hashes
const uint32_t WantedLevel          = 0x5EFC;     // in the player component
const uint32_t ItemCurrencyCash     = 0x7C407083u; // joaat("currency_cash")
const uint32_t ItemCharacter        = 0x4F31C2D3u; // joaat("character")
const uint32_t ItemWalletGroup      = 0x7B78A969u; // joaat("currency_container_wallet")
const uint32_t ItemWalletBox        = 0xED7F9A66u; // joaat("currency_container_wallet_001")
const uint32_t ItemBankChecking     = 0x33D93B8Cu; // joaat("bank_checking")
const uint32_t ItemBankSavings      = 0x3CC125DEu; // joaat("bank_savings")
const uint32_t ItemPropertyStorage  = 0xBAD2E902u; // joaat("property_storage")
const uint32_t GroupCurrencyCash    = 0x96F2DE61u;
const uint32_t LocChar0             = 0xDEA71BFAu; // joaat("slotid_character_0")
const uint32_t LocChar1             = 0xD07C7F8Du; // joaat("slotid_character_1")
const uint32_t LocCashContainer     = 0x58DD14DAu; // joaat("slotid_currency_cash_container")
const uint32_t LocWallet            = 0xF8248DC6u; // joaat("slotid_currency_cash_20000")
const uint32_t LocNone              = 0xA1212100u;
const uint32_t SeasonWinterHash     = 0x3EAC282Au;
const uint32_t SeasonSpringHash     = 0x6A4FDBC9u;
const uint32_t SeasonSummerHash     = 0x91F6D955u;
const uint32_t SeasonAutumnHash     = 0x6C51F409u;
const uint32_t SlotTracker          = 0x8C570222u; // joaat("tracker")
const uint32_t TrackerBasic         = 0x8BC8BE8Du; // joaat("basic_tracker")
const uint32_t TrackerAdvanced      = 0xBCD8A25Fu; // joaat("advanced_tracker")
const uint32_t TrackerAlarm         = 0x2147F71Cu; // joaat("advanced_tracker_alarm")
const uint32_t TrackerMilitary      = 0x6CFDDD3Eu; // joaat("military_tracker")
const uint32_t TrackerAircraft      = 0x499DEBECu; // joaat("aircraft_tracker")

}
