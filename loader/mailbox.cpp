#include "mailbox.h"
#include "loader_api.h"
#include "ps5debug.h"

namespace Loader {

void ReplacePreviousDaemon()
{
    if (!g_sys.getpid || !g_sys.kill) return;
    int32_t myPid = g_sys.getpid();
    const char* pidPath = "/data/ViceSuite/autoloader.pid";

    if (g_sys.read) {
        int rfd = g_sys.open(pidPath, 0 /*O_RDONLY*/, 0);
        if (rfd >= 0) {
            int32_t oldPid = 0;
            if (g_sys.read(rfd, &oldPid, sizeof(oldPid)) == (int64_t)sizeof(oldPid)) {
                if (oldPid > 1 && oldPid != myPid) {
                    g_sys.kill(oldPid, 9);
                    LogHex("replaced old daemon pid=", (uint64_t)(uint32_t)oldPid);
                }
            }
            g_sys.close(rfd);
        }
    }

    int sock = ConnectPs5Debug();
    if (sock >= 0) {
        char myName[32];
        z_memset(myName, 0, sizeof(myName));
        int32_t pids[16];
        char names[16][32];
        int nMatch = 0;
        if (DbgCmd(sock, CMD_PROC_LIST, nullptr, 0)) {
            uint32_t procCount = 0;
            if (RecvAll(sock, &procCount, 4)) {
                for (uint32_t i = 0; i < procCount; i++) {
                    struct { char name[32]; int32_t pid; } __attribute__((packed)) pe;
                    if (!RecvAll(sock, &pe, sizeof(pe))) break;
                    pe.name[31] = 0;
                    if (pe.pid == myPid) {
                        z_memcpy(myName, pe.name, 32);
                    } else if (pe.name[0] == 'e' && pe.name[1] == 'p' && nMatch < 16) {
                        pids[nMatch] = pe.pid;
                        z_memcpy(names[nMatch], pe.name, 32);
                        nMatch++;
                    }
                }
            }
        }
        g_sys.close(sock);
        if (myName[0]) {
            for (int i = 0; i < nMatch; i++) {
                if (z_strcmp(names[i], myName) == 0 && pids[i] != myPid) {
                    g_sys.kill(pids[i], 9);
                    LogHex("killed older same-name daemon pid=", (uint64_t)(uint32_t)pids[i]);
                }
            }
        }
    }

    int wfd = g_sys.open(pidPath, 0x0601 /*WRONLY|CREAT|TRUNC*/, 0666);
    if (wfd >= 0) {
        g_sys.write(wfd, &myPid, sizeof(myPid));
        g_sys.close(wfd);
    }
}

int ServiceMailboxOnce(int sock, int32_t pid, uint64_t mailboxAddr)
{
    uint32_t hdr[6]; // magic, daemonAlive, reqSeq, ackSeq, result, count
    if (!DbgReadMem(sock, pid, mailboxAddr, hdr, sizeof(hdr))) return -1;
    if (hdr[0] != kPatchMailboxMagic || hdr[2] == hdr[3]) return 0;

    uint32_t reqSeq = hdr[2];
    uint32_t count  = hdr[5];
    uint32_t res    = 0u;

    if (count > 0u && count <= kPatchMaxBatch) {
        PatchEntry entries[kPatchMaxBatch];
        if (DbgReadMem(sock, pid, mailboxAddr + 24u, entries, count * (uint32_t)sizeof(PatchEntry))) {
            bool needWrite[kPatchMaxBatch];
            res = 1u;

            for (uint32_t i = 0; i < count; i++) {
                needWrite[i] = false;
                const PatchEntry& e = entries[i];
                if (!e.addr || e.len == 0u || e.len > sizeof(e.want)) { res = 0u; break; }
                if (e.op == 1u) {
                    needWrite[i] = true;
                } else if (e.op == 2u || e.op == 3u) {
                    uint8_t cur[112];
                    if (!DbgReadMem(sock, pid, e.addr, cur, e.len)) { res = 0u; break; }
                    if (z_memeq(cur, e.want, e.len)) {
                        needWrite[i] = false;
                    } else if (e.op == 2u ? z_memeq(cur, e.alt, e.len) : z_iszero(cur, e.len)) {
                        needWrite[i] = true;
                    } else {
                        res = 2u;
                        break;
                    }
                } else {
                    res = 0u;
                    break;
                }
            }

            if (res == 1u) {
                for (uint32_t i = 0; i < count; i++) {
                    if (!needWrite[i]) continue;
                    if (!DbgWriteMem(sock, pid, entries[i].addr, entries[i].want, entries[i].len)) {
                        res = 0u;
                        break;
                    }
                }
            }

            if (res == 1u) LogHex("mailbox batch ok first=", entries[0].addr);
            else if (res == 2u) LogHex("mailbox batch CONFLICT first=", entries[0].addr);
            else LogHex("mailbox batch IO_FAIL first=", entries[0].addr);
        }
    }

    if (!DbgWriteMem(sock, pid, mailboxAddr + 16u, &res, sizeof(res))) return -1;
    if (!DbgWriteMem(sock, pid, mailboxAddr + 12u, &reqSeq, sizeof(reqSeq))) return -1;
    return 1;
}

} // namespace Loader
