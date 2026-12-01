#include "ps5debug.h"
#include "loader_api.h"

namespace Loader {

namespace {
    struct SockAddrIn {
        uint8_t sin_len;
        uint8_t sin_family;
        uint16_t sin_port;
        uint32_t sin_addr;
        char sin_zero[8];
    };
}

bool SendAll(int sock, const void* buf, size_t len) {
    const uint8_t* p = (const uint8_t*)buf;
    size_t off = 0;
    while (off < len) {
        int64_t n = g_sys.send(sock, p + off, len - off, 0x20000 /*MSG_NOSIGNAL*/);
        if (n <= 0) return false;
        off += (size_t)n;
    }
    return true;
}

bool RecvAll(int sock, void* buf, size_t len) {
    uint8_t* p = (uint8_t*)buf;
    size_t off = 0;
    while (off < len) {
        int64_t n = g_sys.recv(sock, p + off, len - off, 0);
        if (n <= 0) return false;
        off += (size_t)n;
    }
    return true;
}

bool DbgCmd(int sock, uint32_t cmd, const void* payload, uint32_t plen) {
    if (plen <= 64u) {
        uint8_t pkt[12 + 64];
        uint32_t hdr[3] = { 0xFFAABBCCu, cmd, plen };
        z_memcpy(pkt, hdr, 12u);
        if (plen && payload) z_memcpy(pkt + 12u, payload, plen);
        if (!SendAll(sock, pkt, 12u + plen)) return false;
    } else {
        uint32_t hdr[3] = { 0xFFAABBCCu, cmd, plen };
        if (!SendAll(sock, hdr, sizeof(hdr))) return false;
        if (plen && !SendAll(sock, payload, plen)) return false;
    }
    uint32_t st = 0;
    if (!RecvAll(sock, &st, sizeof(st))) return false;
    return st == CMD_SUCCESS;
}

int ConnectPs5Debug() {
    int sock = g_sys.socket(2 /*AF_INET*/, 1 /*SOCK_STREAM*/, 0);
    if (sock < 0) return -1;

    SockAddrIn addr;
    z_memset(&addr, 0, sizeof(addr));
    addr.sin_len = sizeof(addr);
    addr.sin_family = 2;
    addr.sin_port = __builtin_bswap16(744);
    addr.sin_addr = 0x0100007Fu; // 127.0.0.1

    if (g_sys.connect(sock, &addr, sizeof(addr)) != 0) {
        g_sys.close(sock);
        return -1;
    }
    return sock;
}

bool DbgReadMem(int sock, int32_t pid, uint64_t addr, void* out, uint32_t len) {
    struct { int32_t pid; uint64_t addr; uint32_t len; } __attribute__((packed)) req = { pid, addr, len };
    return DbgCmd(sock, CMD_PROC_READ, &req, sizeof(req)) && RecvAll(sock, out, len);
}

bool DbgWriteMem(int sock, int32_t pid, uint64_t addr, const void* data, uint32_t len) {
    struct { int32_t pid; uint64_t addr; uint32_t len; } __attribute__((packed)) req = { pid, addr, len };
    if (!DbgCmd(sock, CMD_PROC_WRITE, &req, sizeof(req)) || !SendAll(sock, data, len)) return false;
    uint32_t st = 0;
    return RecvAll(sock, &st, 4) && st == CMD_SUCCESS;
}

bool QueryProcMaps(int sock, int32_t pid, ProcMapsInfo* out) {
    z_memset(out, 0, sizeof(*out));
    if (!DbgCmd(sock, CMD_PROC_MAPS, &pid, 4)) return false;
    uint32_t mapCount = 0;
    if (!RecvAll(sock, &mapCount, 4)) return false;
    bool lkExact = false;
    uint64_t fallbackEbootStart = 0, fallbackEbootEnd = 0;
    for (uint32_t i = 0; i < mapCount; i++) {
        struct { char name[32]; uint64_t start, end, offset; uint16_t prot; } __attribute__((packed)) me;
        if (!RecvAll(sock, &me, sizeof(me))) return false;
        me.name[31] = 0;
        if ((me.prot & 4) && z_contains(me.name, "libkernel")) {
            bool isExact = (z_strcmp(me.name, "libkernel.sprx") == 0 ||
                            z_strcmp(me.name, "libkernel_sys.sprx") == 0 ||
                            z_strcmp(me.name, "libkernel_web.sprx") == 0);
            if (!out->lkBase || (isExact && !lkExact)) {
                out->lkBase = me.start;
                out->lkEnd  = me.end;
                lkExact = isExact;
            } else if (me.start == out->lkEnd && me.end <= out->lkBase + 0x400000ull) {
                out->lkEnd = me.end;
            }
        }
        if (z_contains(me.name, "eboot") || z_contains(me.name, "executable")) {
            if (!out->ebootStart) {
                if (me.prot & 4) {
                    out->ebootStart = me.start;
                    out->ebootEnd   = me.end;
                } else if (!fallbackEbootStart) {
                    fallbackEbootStart = me.start;
                    fallbackEbootEnd   = me.end;
                }
            } else if (me.start >= out->ebootStart && me.end <= out->ebootStart + 0x20000000ull) {
                if (me.end > out->ebootEnd) out->ebootEnd = me.end;
            }
        } else if (out->ebootStart && me.name[0] == 0 && me.start == out->ebootEnd &&
                   (me.prot & 3) == 3 && me.end <= out->ebootStart + 0x10000000ull) {
            // Contiguous unnamed RW .bss segment on firmwares/backports that strip .bss VMA names
            out->ebootEnd = me.end;
        }
    }
    if (!out->ebootStart && fallbackEbootStart) {
        out->ebootStart = fallbackEbootStart;
        out->ebootEnd   = fallbackEbootEnd;
    }
    return true;
}

namespace {
    uint64_t ScanSyscallStub(const uint8_t* buf, size_t len, uint32_t sysno) {
        uint8_t b0 = (uint8_t)(sysno & 0xFFu);
        uint8_t b1 = (uint8_t)((sysno >> 8) & 0xFFu);
        uint8_t b2 = (uint8_t)((sysno >> 16) & 0xFFu);
        uint8_t b3 = (uint8_t)((sysno >> 24) & 0xFFu);

        // 1. mov rax, imm32; mov r10, rcx; syscall  (48 c7 c0 <u32> 49 89 ca 0f 05)
        for (size_t i = 0; i + 12 <= len; i++) {
            if (buf[i] == 0x48 && buf[i + 1] == 0xC7 && buf[i + 2] == 0xC0 &&
                buf[i + 3] == b0 && buf[i + 4] == b1 && buf[i + 5] == b2 && buf[i + 6] == b3 &&
                buf[i + 7] == 0x49 && buf[i + 8] == 0x89 && buf[i + 9] == 0xCA &&
                buf[i + 10] == 0x0F && buf[i + 11] == 0x05) {
                return (uint64_t)i;
            }
        }
        // 2. mov eax, imm32; mov r10, rcx; syscall  (b8 <u32> 49 89 ca 0f 05)
        for (size_t i = 0; i + 10 <= len; i++) {
            if (buf[i] == 0xB8 &&
                buf[i + 1] == b0 && buf[i + 2] == b1 && buf[i + 3] == b2 && buf[i + 4] == b3 &&
                buf[i + 5] == 0x49 && buf[i + 6] == 0x89 && buf[i + 7] == 0xCA &&
                buf[i + 8] == 0x0F && buf[i + 9] == 0x05) {
                return (uint64_t)i;
            }
        }
        // 3. mov r10, rcx; mov rax, imm32; syscall  (49 89 ca 48 c7 c0 <u32> 0f 05)
        for (size_t i = 0; i + 12 <= len; i++) {
            if (buf[i] == 0x49 && buf[i + 1] == 0x89 && buf[i + 2] == 0xCA &&
                buf[i + 3] == 0x48 && buf[i + 4] == 0xC7 && buf[i + 5] == 0xC0 &&
                buf[i + 6] == b0 && buf[i + 7] == b1 && buf[i + 8] == b2 && buf[i + 9] == b3 &&
                buf[i + 10] == 0x0F && buf[i + 11] == 0x05) {
                return (uint64_t)i;
            }
        }
        // 4. mov r10, rcx; mov eax, imm32; syscall  (49 89 ca b8 <u32> 0f 05)
        for (size_t i = 0; i + 10 <= len; i++) {
            if (buf[i] == 0x49 && buf[i + 1] == 0x89 && buf[i + 2] == 0xCA &&
                buf[i + 3] == 0xB8 &&
                buf[i + 4] == b0 && buf[i + 5] == b1 && buf[i + 6] == b2 && buf[i + 7] == b3 &&
                buf[i + 8] == 0x0F && buf[i + 9] == 0x05) {
                return (uint64_t)i;
            }
        }
        return ~0ull;
    }
}

bool ResolveLibkernelSyscalls(int sock, int32_t pid, uint64_t lkBase, uint64_t lkEnd,
                              LibkernelSyscalls* out) {
    z_memset(out, 0, sizeof(*out));
    if (!lkBase || lkEnd <= lkBase) return false;

    uint64_t span = lkEnd - lkBase;
    if (span > 0x400000ull) span = 0x400000ull; // cap at 4 MiB
    size_t bufSize = (size_t)((span + 0x3FFFull) & ~0x3FFFull);

    uint8_t* buf = (uint8_t*)g_sys.mmap(nullptr, bufSize, 3 /*RW*/, 0x1002 /*PRIVATE|ANON*/, -1, 0);
    if (!buf || buf == (void*)-1) return false;

    bool readOk = true;
    const uint32_t kChunk = 0x10000u;
    for (uint64_t off = 0; off < span; off += kChunk) {
        uint32_t take = (span - off > kChunk) ? kChunk : (uint32_t)(span - off);
        if (!DbgReadMem(sock, pid, lkBase + off, buf + off, take)) {
            readOk = false;
            break;
        }
    }

    uint64_t dlsymOff = ~0ull;
    uint64_t modListOff = ~0ull;
    uint64_t mmapOff = ~0ull;
    uint64_t clockOff = ~0ull;
    if (readOk) {
        dlsymOff = ScanSyscallStub(buf, (size_t)span, kSysDynlibDlsym);
        // Prefer full sys_dynlib_get_list (592); fall back to SDK5 filtered list (659)
        modListOff = ScanSyscallStub(buf, (size_t)span, kSysDynlibGetList);
        if (modListOff == ~0ull) {
            modListOff = ScanSyscallStub(buf, (size_t)span, kSysDynlibGetList2);
        }
        mmapOff = ScanSyscallStub(buf, (size_t)span, kSysMmap);
        clockOff = ScanSyscallStub(buf, (size_t)span, kSysClockGettime);
    }

    g_sys.munmap(buf, bufSize);

    if (!readOk || mmapOff == ~0ull || clockOff == ~0ull) return false;
    out->dlsym        = (dlsymOff != ~0ull) ? (lkBase + dlsymOff) : 0;
    out->modList      = (modListOff != ~0ull) ? (lkBase + modListOff) : 0;
    out->mmap         = lkBase + mmapOff;
    out->clockGettime = lkBase + clockOff;
    return true;
}

} // namespace Loader
