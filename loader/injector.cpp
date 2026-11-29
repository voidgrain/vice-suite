#include "injector.h"
#include "loader_api.h"
#include "ps5debug.h"

namespace Loader {

namespace {
    struct Elf64_Ehdr {
        uint8_t e_ident[16];
        uint16_t e_type, e_machine;
        uint32_t e_version;
        uint64_t e_entry, e_phoff, e_shoff;
        uint32_t e_flags;
        uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
    };
    struct Elf64_Phdr {
        uint32_t p_type, p_flags;
        uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align;
    };
    struct Elf64_Shdr {
        uint32_t sh_name, sh_type;
        uint64_t sh_flags, sh_addr, sh_offset, sh_size;
        uint32_t sh_link, sh_info;
        uint64_t sh_addralign, sh_entsize;
    };
    struct Elf64_Sym {
        uint32_t st_name;
        uint8_t st_info, st_other;
        uint16_t st_shndx;
        uint64_t st_value, st_size;
    };
    struct Elf64_Rela {
        uint64_t r_offset, r_info;
        int64_t r_addend;
    };
}

int InjectIntoGame(int sock, int32_t gamePid, uint64_t ebootBase,
    uint64_t lkBase, uint64_t lkEnd,
    uint64_t origPad, bool enableMailboxDaemon, uint64_t* outMailboxAddr)
{
    if (outMailboxAddr) *outMailboxAddr = 0;

    LibkernelSyscalls lkSys;
    if (!ResolveLibkernelSyscalls(sock, gamePid, lkBase, lkEnd, &lkSys)) {
        LogLine("Failed to locate libkernel syscall stubs");
        return -7;
    }
    LogHex("resolved sys_mmap rva=", lkSys.mmap - lkBase);
    LogHex("resolved sys_clock_gettime rva=", lkSys.clockGettime - lkBase);
    if (lkSys.dlsym)   LogHex("resolved sys_dynlib_dlsym rva=", lkSys.dlsym - lkBase);
    if (lkSys.modList) LogHex("resolved sys_dynlib_get_list rva=", lkSys.modList - lkBase);

    const uint8_t* elf = g_menuElfStart;
    size_t elfLen = (size_t)(g_menuElfEnd - g_menuElfStart);
    if (elfLen < sizeof(Elf64_Ehdr)) return -8;
    const auto* eh = (const Elf64_Ehdr*)elf;
    const auto* ph = (const Elf64_Phdr*)(elf + eh->e_phoff);
    const auto* sh = (const Elf64_Shdr*)(elf + eh->e_shoff);

    uint64_t minVa = ~0ull, maxVa = 0;
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == 1) {
            if (ph[i].p_vaddr < minVa) minVa = ph[i].p_vaddr;
            if (ph[i].p_vaddr + ph[i].p_memsz > maxVa) maxVa = ph[i].p_vaddr + ph[i].p_memsz;
        }
    }
    uint32_t imgSize = (uint32_t)((maxVa - minVa + 0x3FFFull) & ~0x3FFFull);
    uint8_t* image = (uint8_t*)g_sys.mmap(nullptr, imgSize, 3 /*RW*/, 0x1002 /*PRIVATE|ANON*/, -1, 0);
    if (image == (void*)-1 || !image) {
        LogLine("mmap failed");
        return -9;
    }
    z_memset(image, 0, imgSize);
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == 1 && ph[i].p_filesz) {
            z_memcpy(image + (ph[i].p_vaddr - minVa), elf + ph[i].p_offset, ph[i].p_filesz);
        }
    }

    uint64_t bootstrapOff = 0, hostApiOff = 0, mailboxOff = 0;
    bool hasBootstrap = false, hasHostApi = false, hasMailbox = false;
    for (uint16_t i = 0; i < eh->e_shnum; i++) {
        if (sh[i].sh_type == 2 || sh[i].sh_type == 11) {
            const char* strtab = (const char*)(elf + sh[sh[i].sh_link].sh_offset);
            size_t cnt = sh[i].sh_size / sh[i].sh_entsize;
            for (size_t j = 0; j < cnt; j++) {
                const auto* sym = (const Elf64_Sym*)(elf + sh[i].sh_offset + j * sh[i].sh_entsize);
                const char* nm = strtab + sym->st_name;
                if (z_strcmp(nm, "pad_bootstrap") == 0)       { bootstrapOff = sym->st_value - minVa; hasBootstrap = true; }
                else if (z_strcmp(nm, "g_hostApi") == 0)      { hostApiOff = sym->st_value - minVa;   hasHostApi = true; }
                else if (z_strcmp(nm, "g_patchMailbox") == 0) { mailboxOff = sym->st_value - minVa;   hasMailbox = true; }
            }
        }
    }
    if (!hasBootstrap || !hasHostApi) {
        LogLine("Missing pad_bootstrap or g_hostApi in embedded ELF");
        g_sys.munmap(image, imgSize);
        return -10;
    }

    struct { int32_t pid; uint32_t len; } __attribute__((packed)) allocReq = { gamePid, imgSize };
    if (!DbgCmd(sock, CMD_PROC_ALLOC, &allocReq, sizeof(allocReq))) {
        LogLine("CMD_PROC_ALLOC failed");
        g_sys.munmap(image, imgSize);
        return -11;
    }
    uint64_t remoteBase = 0;
    if (!RecvAll(sock, &remoteBase, 8) || !remoteBase) {
        LogLine("remoteBase null");
        g_sys.munmap(image, imgSize);
        return -11;
    }

    struct { int32_t pid; uint64_t addr; uint32_t len; uint32_t prot; } __attribute__((packed)) protReq = { gamePid, remoteBase, imgSize, 7 };
    if (!DbgCmd(sock, CMD_PROC_PROTECT, &protReq, sizeof(protReq))) {
        LogLine("CMD_PROC_PROTECT failed");
        g_sys.munmap(image, imgSize);
        return -12;
    }

    for (uint16_t i = 0; i < eh->e_shnum; i++) {
        if (sh[i].sh_type == 4) {
            size_t cnt = sh[i].sh_size / sh[i].sh_entsize;
            for (size_t j = 0; j < cnt; j++) {
                const auto* r = (const Elf64_Rela*)(elf + sh[i].sh_offset + j * sh[i].sh_entsize);
                if ((r->r_info & 0xFFFFFFFFu) == 8) {
                    *(uint64_t*)(image + (r->r_offset - minVa)) = remoteBase + (uint64_t)(r->r_addend - (int64_t)minVa);
                }
            }
        }
    }

    uint64_t padSlot = ebootBase + kGameGotScePadReadState;
    uint64_t* hostApi = (uint64_t*)(image + hostApiOff);
    hostApi[0] = 0x4D454E55484F5354ull;
    hostApi[1] = lkSys.modList;
    hostApi[2] = lkSys.dlsym;
    hostApi[3] = origPad;
    hostApi[4] = padSlot;
    hostApi[5] = lkBase;
    hostApi[6] = (uint64_t)(uint32_t)gamePid;
    hostApi[7] = ebootBase;
    hostApi[8] = lkSys.mmap;
    hostApi[9] = lkSys.clockGettime;

    if (hasMailbox) {
        auto* mb = (PatchMailbox*)(image + mailboxOff);
        z_memset(mb, 0, sizeof(*mb));
        mb->magic = kPatchMailboxMagic;
        mb->daemonAlive = enableMailboxDaemon ? 1u : 0u;
        if (outMailboxAddr) *outMailboxAddr = remoteBase + mailboxOff;
    }

    if (!DbgWriteMem(sock, gamePid, remoteBase, image, imgSize)) {
        LogLine("CMD_PROC_WRITE image failed");
        g_sys.munmap(image, imgSize);
        return -13;
    }

    struct { int32_t pid; uint64_t addr; uint32_t len; uint32_t prot; } __attribute__((packed)) gotProt = {
        gamePid, padSlot & ~0x3FFFull, 0x4000, 3
    };
    if (!DbgCmd(sock, CMD_PROC_PROTECT, &gotProt, sizeof(gotProt))) {
        LogLine("GOT CMD_PROC_PROTECT failed");
        g_sys.munmap(image, imgSize);
        return -14;
    }

    uint64_t hookAddr = remoteBase + bootstrapOff;
    if (!DbgWriteMem(sock, gamePid, padSlot, &hookAddr, 8)) {
        LogLine("GOT CMD_PROC_WRITE failed");
        g_sys.munmap(image, imgSize);
        return -14;
    }

    g_sys.munmap(image, imgSize);
    LogLine("Vice Suite GOT bootstrap installed ok");
    return 0;
}

} // namespace Loader
