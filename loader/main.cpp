#include "loader_api.h"
#include "ps5debug.h"
#include "injector.h"
#include "mailbox.h"
#include "version_gen.h"

namespace Loader {

Syscalls g_sys = {};

const char* LogPath() {
#ifdef AUTOLOAD_DAEMON
    return "/data/ViceSuite/autoloader.log";
#else
    return "/data/ViceSuite/loader.log";
#endif
}

void LogLine(const char* msg) {
    if (!g_sys.open || !g_sys.write || !g_sys.close) return;
    int fd = g_sys.open(LogPath(), 0x0201 | 0x0008, 0666);
    if (fd < 0) return;
    g_sys.write(fd, msg, z_strlen(msg));
    g_sys.write(fd, "\n", 1);
    g_sys.close(fd);
}

void LogHex(const char* prefix, uint64_t val) {
    char buf[112];
    size_t i = 0;
    while (prefix[i] && i < 80) { buf[i] = prefix[i]; i++; }
    buf[i++] = '0'; buf[i++] = 'x';
    const char* hex = "0123456789abcdef";
    bool started = false;
    for (int sh = 60; sh >= 0; sh -= 4) {
        uint8_t d = (uint8_t)((val >> sh) & 0xF);
        if (d || started || sh == 0) {
            started = true;
            buf[i++] = hex[d];
        }
    }
    buf[i] = 0;
    LogLine(buf);
}

void Notify(const char* msg) {
    if (!g_sys.open || !g_sys.write || !g_sys.close) return;
    struct NotifyReq {
        int type, reqId, priority, msgId, targetId, userId, pad0[2], appId, errorNum, pad1;
        char useIconUri;
        char message[1024];
        char iconUri[1024];
        char pad2[1024];
    } req;
    z_memset(&req, 0, sizeof(req));
    req.targetId = -1;
    req.useIconUri = 1;
    const char* icon = "cxml://psnotification/tex_icon_system";
    z_memcpy(req.iconUri, icon, z_strlen(icon) + 1);
    size_t mlen = z_strlen(msg);
    if (mlen >= sizeof(req.message)) mlen = sizeof(req.message) - 1;
    z_memcpy(req.message, msg, mlen);
    int fd = g_sys.open("/dev/notification0", 1, 0);
    if (fd < 0) fd = g_sys.open("/dev/notification1", 1, 0);
    if (fd >= 0) {
        g_sys.write(fd, &req, sizeof(req));
        g_sys.close(fd);
    }
}

namespace {
    void* ResolveAny(payload_args_t* args, const char* name) {
        if (!args || !args->dlsym) return nullptr;
        void* fn = nullptr;
        if (args->dlsym(0x2001, name, &fn) == 0 && fn) return fn;
        if (args->dlsym(0x1, name, &fn) == 0 && fn) return fn;
        if (args->dlsym(0x2, name, &fn) == 0 && fn) return fn;
        if (args->dlsym(0x2000, name, &fn) == 0 && fn) return fn;
        return nullptr;
    }

    inline bool IsResolvedGotImport(uint64_t val, uint64_t ebootStart, uint64_t ebootEnd) {
        if (val < 0x100000ull) return false;
        if (ebootStart && val >= ebootStart && val < ebootEnd) return false;
        return true;
    }

#ifdef AUTOLOAD_DAEMON
    void DaemonSleepSec(unsigned int sec) {
        if (g_sys.sleep) g_sys.sleep(sec);
        else if (g_sys.usleep) g_sys.usleep(sec * 1000000u);
    }

    struct TrackedPid {
        int32_t pid;
        uint8_t state;      // 0=probing, 1=injected, 2=skipped_other_game
        uint8_t misses;
        uint8_t loggedMaps;
        uint8_t pad0;
        uint64_t mailboxAddr;
    };

    int AutoLoaderLoop() {
        int lfd = g_sys.open(LogPath(), 0x0601, 0666);
        if (lfd >= 0) g_sys.close(lfd);

        LogLine("ViceSuiteAutoLoader " VICE_SUITE_VERSION " daemon started");
        if (!g_sys.sleep && !g_sys.usleep) {
            LogLine("no sleep/usleep resolved, aborting");
            return -2;
        }

        ReplacePreviousDaemon();
        Notify("Vice Suite Auto-Loader active\nby voidgrain - Waiting for GTA VI...");

        TrackedPid tracked[16];
        int trackedCount = 0;
        bool loggedNoDbg = false, loggedDbgOk = false;
        uint32_t pollTick = 0;
        int sock = -1;

        for (;;) {
            int activeIdx = -1;
            for (int i = 0; i < trackedCount; i++) {
                if (tracked[i].state == 1 && tracked[i].mailboxAddr) { activeIdx = i; break; }
            }

            if (sock < 0) {
                sock = ConnectPs5Debug();
                if (sock < 0) {
                    if (!loggedNoDbg) {
                        LogLine("waiting for ps5debug on 127.0.0.1:744...");
                        loggedNoDbg = true;
                        loggedDbgOk = false;
                    }
                    DaemonSleepSec(2);
                    continue;
                }
                if (!loggedDbgOk) {
                    LogLine("connected to ps5debug on 127.0.0.1:744");
                    loggedDbgOk = true;
                    loggedNoDbg = false;
                }
            }

            bool sockBroken = false;
            if (activeIdx >= 0) {
                for (int burst = 0; burst < 16; burst++) {
                    int sr = ServiceMailboxOnce(sock, tracked[activeIdx].pid, tracked[activeIdx].mailboxAddr);
                    if (sr < 0) { sockBroken = true; break; }
                    if (sr == 0) break;
                    if (g_sys.usleep) g_sys.usleep(2000u);
                }
            }

            if (sockBroken) {
                g_sys.close(sock);
                sock = -1;
                pollTick = 0;
                if (g_sys.usleep) g_sys.usleep(100000u);
                continue;
            }

            bool doProcScan = (activeIdx < 0) || ((pollTick % 50u) == 0u);
            pollTick++;

            if (doProcScan) {
                int32_t curEboots[16];
                int curCount = 0;

                if (DbgCmd(sock, CMD_PROC_LIST, nullptr, 0)) {
                    uint32_t procCount = 0;
                    if (RecvAll(sock, &procCount, 4)) {
                        for (uint32_t i = 0; i < procCount; i++) {
                            struct { char name[32]; int32_t pid; } __attribute__((packed)) pe;
                            if (!RecvAll(sock, &pe, sizeof(pe))) { sockBroken = true; break; }
                            pe.name[31] = 0;
                            if (z_strcmp(pe.name, "eboot.bin") == 0 && curCount < 16) {
                                curEboots[curCount++] = pe.pid;
                            }
                        }
                    } else {
                        sockBroken = true;
                    }
                } else {
                    sockBroken = true;
                }

                if (sockBroken) {
                    g_sys.close(sock);
                    sock = -1;
                    pollTick = 0;
                    DaemonSleepSec(1);
                    continue;
                }

                int keep = 0;
                for (int i = 0; i < trackedCount; i++) {
                    bool alive = false;
                    for (int j = 0; j < curCount; j++) {
                        if (curEboots[j] == tracked[i].pid) { alive = true; break; }
                    }
                    if (alive) tracked[keep++] = tracked[i];
                }
                trackedCount = keep;

                activeIdx = -1;
                for (int i = 0; i < trackedCount; i++) {
                    if (tracked[i].state == 1 && tracked[i].mailboxAddr) { activeIdx = i; break; }
                }

                for (int i = 0; i < curCount; i++) {
                    int32_t pid = curEboots[i];
                    int idx = -1;
                    for (int j = 0; j < trackedCount; j++) {
                        if (tracked[j].pid == pid) { idx = j; break; }
                    }
                    if (idx >= 0 && tracked[idx].state != 0) continue;
                    if (idx < 0 && trackedCount < 16) {
                        idx = trackedCount++;
                        tracked[idx] = { pid, 0, 0, 0, 0, 0 };
                        LogHex("detected eboot.bin pid=", (uint64_t)(uint32_t)pid);
                    }
                    if (idx < 0) continue;

                    ProcMapsInfo maps;
                    if (!QueryProcMaps(sock, pid, &maps)) continue;
                    if (!maps.lkBase || !maps.ebootStart) continue;

                    uint64_t imgSz = maps.ebootEnd - maps.ebootStart;
                    if (!tracked[idx].loggedMaps) {
                        tracked[idx].loggedMaps = 1;
                        LogHex("eboot start=", maps.ebootStart);
                        LogHex("eboot size=", imgSz);
                        LogHex("libkernel base=", maps.lkBase);
                    }
                    if (imgSz < kGameMinImageSize || imgSz > kGameMaxImageSize) {
                        tracked[idx].misses++;
                        if (tracked[idx].misses >= 10) {
                            LogHex("skipping non-GTAVI eboot size=", imgSz);
                            tracked[idx].state = 2;
                        }
                        continue;
                    }

                    uint64_t cheat2 = 0, cheat3 = 0;
                    if (!DbgReadMem(sock, pid, maps.ebootStart + kGameCheatTable2, &cheat2, 8)) continue;
                    if (cheat2 == 0) continue; // still loading; never count as a miss
                    if (!DbgReadMem(sock, pid, maps.ebootStart + kGameCheatTable3, &cheat3, 8)) continue;
                    if (cheat2 != maps.ebootStart + kGameCheatHealRepair ||
                        cheat3 != maps.ebootStart + kGameCheatWantedUp) {
                        tracked[idx].misses++;
                        if (tracked[idx].misses >= 6) {
                            LogHex("skipping mismatched cheat table=", cheat2);
                            tracked[idx].state = 2;
                        }
                        continue;
                    }

                    // Wait until rtld has resolved GOT_scePadReadState to an external libScePad import
                    // (avoid injecting while the slot still holds an unresolved lazy PLT stub inside eboot).
                    uint64_t origPad = 0;
                    if (!DbgReadMem(sock, pid, maps.ebootStart + kGameGotScePadReadState, &origPad, 8) ||
                        !IsResolvedGotImport(origPad, maps.ebootStart, maps.ebootEnd)) {
                        continue;
                    }

                    g_sys.close(sock);
                    sock = -1;
                    if (g_sys.usleep) g_sys.usleep(1500000u);
                    else DaemonSleepSec(2);

                    sock = ConnectPs5Debug();
                    if (sock < 0) break;

                    uint64_t freshPad = 0;
                    if (!DbgReadMem(sock, pid, maps.ebootStart + kGameGotScePadReadState, &freshPad, 8) ||
                        !IsResolvedGotImport(freshPad, maps.ebootStart, maps.ebootEnd)) {
                        continue;
                    }
                    LogHex("resolved GOT_scePadReadState=", freshPad);

                    uint64_t mbAddr = 0;
                    int rc = InjectIntoGame(sock, pid, maps.ebootStart, maps.lkBase, maps.lkEnd, freshPad, true, &mbAddr);
                    if (rc == 0) {
                        LogHex("auto-injected ok into pid=", (uint64_t)(uint32_t)pid);
                        LogHex("patch mailbox addr=", mbAddr);
                        tracked[idx].state = 1;
                        tracked[idx].mailboxAddr = mbAddr;
                        activeIdx = idx;
                    } else {
                        LogHex("inject failed rc=", (uint64_t)(int64_t)rc);
                        tracked[idx].misses++;
                        if (tracked[idx].misses >= 5) {
                            LogLine("giving up on pid after 5 failed inject attempts");
                            tracked[idx].state = 2;
                        }
                    }
                    break;
                }
            }

            if (activeIdx >= 0 && g_sys.usleep) {
                g_sys.usleep(40000u);
            } else {
                if (sock >= 0) { g_sys.close(sock); sock = -1; }
                DaemonSleepSec(2);
            }
        }
        return 0;
    }
#endif

    int LoaderMain(payload_args_t* args) {
        // PS5 payload loaders (elfldr/etaHEN) use malloc() and do NOT zero .bss!
        z_memset(&g_sys, 0, sizeof(g_sys));

        #define RES(fn, sym) g_sys.fn = (decltype(g_sys.fn))ResolveAny(args, sym)
        RES(open, "sceKernelOpen");     if (!g_sys.open) RES(open, "open");
        RES(read, "sceKernelRead");     if (!g_sys.read) RES(read, "read");
        RES(write, "sceKernelWrite");   if (!g_sys.write) RES(write, "write");
        RES(close, "sceKernelClose");   if (!g_sys.close) RES(close, "close");
        RES(mkdir, "sceKernelMkdir");   if (!g_sys.mkdir) RES(mkdir, "mkdir");
        RES(mmap, "mmap");
        RES(munmap, "munmap");
        RES(socket, "socket");
        RES(connect, "connect");
        RES(send, "send");
        RES(recv, "recv");
        RES(sleep, "sceKernelSleep");   if (!g_sys.sleep) RES(sleep, "sleep");
        RES(usleep, "sceKernelUsleep"); if (!g_sys.usleep) RES(usleep, "usleep");
        RES(getpid, "getpid");
        RES(kill, "kill");
        #undef RES

        if (!g_sys.open || !g_sys.write || !g_sys.close || !g_sys.mmap || !g_sys.munmap ||
            !g_sys.socket || !g_sys.connect || !g_sys.send || !g_sys.recv) {
            return -1;
        }
        if (g_sys.mkdir) g_sys.mkdir("/data/ViceSuite", 0777);

#ifdef AUTOLOAD_DAEMON
        return AutoLoaderLoop();
#else
        int lfd = g_sys.open(LogPath(), 0x0601, 0666);
        if (lfd >= 0) g_sys.close(lfd);
        LogLine("ViceSuiteLoader " VICE_SUITE_VERSION " starting");

        int sock = ConnectPs5Debug();
        if (sock < 0) {
            LogLine("ps5debug not reachable on 744");
            Notify("Vice Suite: ps5debug-NG not running (port 744)");
            return -3;
        }

        if (!DbgCmd(sock, CMD_PROC_LIST, nullptr, 0)) {
            LogLine("CMD_PROC_LIST failed");
            g_sys.close(sock);
            return -4;
        }
        uint32_t procCount = 0;
        if (!RecvAll(sock, &procCount, 4)) { g_sys.close(sock); return -4; }
        int32_t ebootPids[16];
        int ebootCount = 0;
        for (uint32_t i = 0; i < procCount; i++) {
            struct { char name[32]; int32_t pid; } __attribute__((packed)) pe;
            if (!RecvAll(sock, &pe, sizeof(pe))) { g_sys.close(sock); return -4; }
            pe.name[31] = 0;
            if (z_strcmp(pe.name, "eboot.bin") == 0 && ebootCount < 16) ebootPids[ebootCount++] = pe.pid;
        }
        if (ebootCount == 0) {
            LogLine("GTA VI (eboot.bin) is not running");
            Notify("Vice Suite: launch GTA VI first");
            g_sys.close(sock);
            return -5;
        }

        int32_t gamePid = -1;
        ProcMapsInfo maps;
        z_memset(&maps, 0, sizeof(maps));
        for (int i = 0; i < ebootCount; i++) {
            ProcMapsInfo cand;
            if (!QueryProcMaps(sock, ebootPids[i], &cand) || !cand.lkBase) continue;
            uint64_t base = cand.ebootStart ? cand.ebootStart : kGameEbootBaseDefault;
            uint64_t sz = (cand.ebootEnd > base) ? (cand.ebootEnd - base) : kGameImageSize;
            if (sz < kGameMinImageSize || sz > kGameMaxImageSize) continue;
            uint64_t c2 = 0, c3 = 0;
            if (DbgReadMem(sock, ebootPids[i], base + kGameCheatTable2, &c2, 8) &&
                DbgReadMem(sock, ebootPids[i], base + kGameCheatTable3, &c3, 8) &&
                c2 == base + kGameCheatHealRepair && c3 == base + kGameCheatWantedUp) {
                gamePid = ebootPids[i];
                maps = cand;
                break;
            }
        }
        if (gamePid < 0) {
            LogLine("GTA VI 01.002.001 eboot.bin not found");
            Notify("Vice Suite: GTA VI 01.002.001 not running");
            g_sys.close(sock);
            return -5;
        }

        uint64_t ebootBase = maps.ebootStart ? maps.ebootStart : kGameEbootBaseDefault;
        uint64_t ebootEnd  = (maps.ebootEnd > ebootBase) ? maps.ebootEnd : (ebootBase + kGameImageSize);
        LogHex("target pid=", (uint64_t)(uint32_t)gamePid);
        LogHex("eboot start=", ebootBase);
        LogHex("eboot size=", ebootEnd - ebootBase);
        LogHex("libkernel base=", maps.lkBase);

        uint64_t origPad = 0;
        for (int tries = 0; tries < 20; tries++) {
            if (DbgReadMem(sock, gamePid, ebootBase + kGameGotScePadReadState, &origPad, 8) &&
                IsResolvedGotImport(origPad, ebootBase, ebootEnd)) {
                break;
            }
            origPad = 0;
            if (g_sys.usleep) g_sys.usleep(500000u);
            else if (g_sys.sleep) g_sys.sleep(1);
            else break;
        }
        if (!origPad) {
            LogLine("GOT_scePadReadState not resolved yet");
            Notify("Vice Suite: wait for GTA VI to finish loading");
            g_sys.close(sock);
            return -10;
        }
        LogHex("resolved GOT_scePadReadState=", origPad);

        int rc = InjectIntoGame(sock, gamePid, ebootBase, maps.lkBase, maps.lkEnd, origPad, false);
        g_sys.close(sock);
        return rc;
#endif
    }
}

} // namespace Loader

extern "C" __attribute__((section(".text.entry"))) int _start(payload_args_t* args) {
    int rc = Loader::LoaderMain(args);
    if (args && args->payloadout) *args->payloadout = rc;
    return rc;
}
