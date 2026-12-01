#!/usr/bin/env python3
"""Direct RAM injector for Vice Suite via ps5debug-NG (port 744)."""
import argparse
import os
import socket
import struct
import sys

# GTA VI PPSA38500 01.002.001 offsets (firmware-agnostic)
GAME_EBOOT_BASE          = 0x400000
GAME_GOT_SCEPADREADSTATE = 0xA3EA780

# Immutable PS5/FreeBSD kernel syscall numbers
SYS_CLOCK_GETTIME    = 232  # 0x0E8
SYS_MMAP             = 477  # 0x1DD
SYS_DYNLIB_DLSYM     = 591  # 0x24F
SYS_DYNLIB_GET_LIST  = 592  # 0x250
SYS_DYNLIB_GET_LIST2 = 659  # 0x293 (PS5 SDK 5.00+)

CMD_PROC_LIST    = 0xBDAA0001
CMD_PROC_READ    = 0xBDAA0002
CMD_PROC_WRITE   = 0xBDAA0003
CMD_PROC_MAPS    = 0xBDAA0004
CMD_PROC_PROTECT = 0xBDAA0008
CMD_PROC_ALLOC   = 0xBDAA000B
CMD_SUCCESS      = 0x80000000


def recvall(sock, n):
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise EOFError("Connection closed")
        buf.extend(chunk)
    return bytes(buf)


class Ps5Debug:
    def __init__(self, host, port=744):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.s.settimeout(10.0)
        self.s.connect((host, port))

    def close(self):
        self.s.close()

    def _hdr(self, cmd, data=b""):
        self.s.sendall(struct.pack("<III", 0xFFAABBCC, cmd, len(data)) + data)
        (st,) = struct.unpack("<I", recvall(self.s, 4))
        if st != CMD_SUCCESS:
            raise RuntimeError(f"cmd {cmd:#x} failed with status {st:#010x}")

    def proc_list(self):
        self._hdr(CMD_PROC_LIST)
        (cnt,) = struct.unpack("<I", recvall(self.s, 4))
        raw = recvall(self.s, cnt * 36)
        out = []
        for i in range(cnt):
            nm, pid = struct.unpack_from("<32si", raw, i * 36)
            out.append((nm.split(b"\x00", 1)[0].decode("utf-8", "replace"), pid))
        return out

    def proc_maps(self, pid):
        self._hdr(CMD_PROC_MAPS, struct.pack("<I", pid))
        (cnt,) = struct.unpack("<I", recvall(self.s, 4))
        raw = recvall(self.s, cnt * 58)
        out = []
        for i in range(cnt):
            nm, start, end, off, prot = struct.unpack_from("<32sQQQH", raw, i * 58)
            out.append((nm.split(b"\x00", 1)[0].decode("utf-8", "replace"), start, end, off, prot))
        return out

    def proc_read(self, pid, addr, length):
        self._hdr(CMD_PROC_READ, struct.pack("<IQI", pid, addr, length))
        return recvall(self.s, length)

    def proc_alloc(self, pid, length):
        self._hdr(CMD_PROC_ALLOC, struct.pack("<II", pid, length))
        return struct.unpack("<Q", recvall(self.s, 8))[0]

    def proc_protect(self, pid, addr, length, prot):
        self._hdr(CMD_PROC_PROTECT, struct.pack("<IQII", pid, addr, length, prot))

    def proc_write(self, pid, addr, data):
        self._hdr(CMD_PROC_WRITE, struct.pack("<IQI", pid, addr, len(data)))
        self.s.sendall(data)
        (st,) = struct.unpack("<I", recvall(self.s, 4))
        if st != CMD_SUCCESS:
            raise RuntimeError(f"proc_write failed with {st:#010x}")


def parse_elf(path):
    with open(path, "rb") as f:
        data = f.read()
    e_phoff, e_shoff = struct.unpack_from("<QQ", data, 32)
    e_phentsize, e_phnum, e_shentsize, e_shnum, _ = struct.unpack_from("<HHHHH", data, 54)
    phdrs = [struct.unpack_from("<IIQQQQQQ", data, e_phoff + i * e_phentsize) for i in range(e_phnum)]
    shdrs = [struct.unpack_from("<IIQQQQIIQQ", data, e_shoff + i * e_shentsize) for i in range(e_shnum)]

    min_va, max_va = None, 0
    loads = []
    for pt, pf, poff, pv, pp, pfs, pms, pal in phdrs:
        if pt == 1:
            loads.append((pf, poff, pv, pfs, pms))
            min_va = pv if min_va is None else min(min_va, pv)
            max_va = max(max_va, pv + pms)

    img_size = (max_va - min_va + 0x3FFF) & ~0x3FFF
    image = bytearray(img_size)
    for pf, poff, pv, pfs, pms in loads:
        image[pv - min_va : pv - min_va + pfs] = data[poff : poff + pfs]

    syms = {}
    for _, sh_type, _, _, sh_off, sh_sz, sh_link, _, _, sh_entsize in shdrs:
        if sh_type in (2, 11):
            str_off, str_sz = shdrs[sh_link][4], shdrs[sh_link][5]
            strtab = data[str_off : str_off + str_sz]
            for p in range(sh_off, sh_off + sh_sz, sh_entsize):
                st_name, _, _, _, st_val, _ = struct.unpack_from("<IBBHQQ", data, p)
                nm = strtab[st_name : strtab.find(b"\x00", st_name)].decode("utf-8", "replace")
                if nm and st_val:
                    syms[nm] = st_val - min_va
        elif sh_type == 4:
            for p in range(sh_off, sh_off + sh_sz, sh_entsize):
                r_off, r_info, r_addend = struct.unpack_from("<QQq", data, p)
                r_type = r_info & 0xFFFFFFFF
                if r_type == 8:
                    syms.setdefault("__relas__", []).append((r_off - min_va, r_addend - min_va))
                elif r_type != 0:
                    raise RuntimeError(f"Unsupported relocation type {r_type} at {r_off:#x}")
    return image, syms


def main():
    parser = argparse.ArgumentParser(description="Inject Vice Suite ELF into running GTA VI via ps5debug-NG.")
    parser.add_argument("elf", nargs="?", default="build/vice_suite.elf", help="Path to vice_suite.elf")
    parser.add_argument("--ip", default=os.environ.get("PS5_IP", ""), help="PS5 IP address (or set PS5_IP)")
    parser.add_argument("--port", type=int, default=int(os.environ.get("PS5_DEBUG_PORT", "744")), help="ps5debug port")
    args = parser.parse_args()

    if not args.ip:
        parser.error("PS5 IP required: pass --ip <address> or set the PS5_IP environment variable.")

    image, syms = parse_elf(args.elf)
    boot_off = syms["pad_bootstrap"]
    host_off = syms["g_hostApi"]
    relas = syms.get("__relas__", [])
    print(f"ELF image={len(image):#x} bytes, relas={len(relas)}, pad_bootstrap={boot_off:#x}, g_hostApi={host_off:#x}")

    dbg = Ps5Debug(args.ip, args.port)
    try:
        procs = dbg.proc_list()
        pid = next((p for n, p in procs if n == "eboot.bin"), None)
        if pid is None:
            raise RuntimeError("eboot.bin is not running")
        print(f"Target eboot.bin pid={pid}")

        maps = dbg.proc_maps(pid)
        lk_seg = next(
            (
                (start, end)
                for nm, start, end, off, prot in maps
                if nm in ("libkernel.sprx", "libkernel_sys.sprx", "libkernel_web.sprx") and (prot & 4)
            ),
            None,
        )
        if lk_seg is None:
            lk_seg = next(
                ((start, end) for nm, start, end, off, prot in maps if "libkernel" in nm and (prot & 4)),
                None,
            )
        if lk_seg is None:
            raise RuntimeError("libkernel executable segment not found in eboot.bin maps")
        lk_base, lk_end = lk_seg
        lk_span = min(lk_end - lk_base, 0x400000)
        lk_text = dbg.proc_read(pid, lk_base, lk_span)

        def find_syscall_stub(sysno):
            imm = struct.pack("<I", sysno)
            for pat in (
                b"\x48\xc7\xc0" + imm + b"\x49\x89\xca\x0f\x05",
                b"\xb8" + imm + b"\x49\x89\xca\x0f\x05",
                b"\x49\x89\xca\x48\xc7\xc0" + imm + b"\x0f\x05",
                b"\x49\x89\xca\xb8" + imm + b"\x0f\x05",
            ):
                idx = lk_text.find(pat)
                if idx >= 0:
                    return idx
            return -1

        dlsym_off = find_syscall_stub(SYS_DYNLIB_DLSYM)
        modlist_off = find_syscall_stub(SYS_DYNLIB_GET_LIST)
        if modlist_off < 0:
            modlist_off = find_syscall_stub(SYS_DYNLIB_GET_LIST2)
        mmap_off = find_syscall_stub(SYS_MMAP)
        clock_off = find_syscall_stub(SYS_CLOCK_GETTIME)
        if mmap_off < 0 or clock_off < 0:
            raise RuntimeError("Failed to locate libkernel mmap/clock_gettime syscall stubs")
        print(
            f"libkernel base={lk_base:#x} (mmap=+{mmap_off:#x}, clock=+{clock_off:#x}, "
            f"dlsym={f'+{dlsym_off:#x}' if dlsym_off >= 0 else 'none'}, "
            f"get_list={f'+{modlist_off:#x}' if modlist_off >= 0 else 'none'})"
        )

        eboot_seg = next(
            (
                (start, end)
                for nm, start, end, off, prot in maps
                if ("eboot" in nm or "executable" in nm) and (prot & 4)
            ),
            None,
        )
        eboot_base = eboot_seg[0] if eboot_seg else GAME_EBOOT_BASE
        eboot_end = eboot_base + 0xE7C8000
        for nm, start, end, off, prot in maps:
            if ("eboot" in nm or "executable" in nm) and eboot_base <= start < eboot_base + 0x20000000:
                if end > eboot_end:
                    eboot_end = end

        pad_slot = eboot_base + GAME_GOT_SCEPADREADSTATE
        (orig_pad,) = struct.unpack("<Q", dbg.proc_read(pid, pad_slot, 8))
        if orig_pad < 0x100000 or (eboot_base <= orig_pad < eboot_end):
            raise RuntimeError(f"GOT_scePadReadState ({orig_pad:#x}) is not yet resolved externally")
        print(f"Original GOT_scePadReadState ({pad_slot:#x}) = {orig_pad:#x}")

        remote_base = dbg.proc_alloc(pid, len(image))
        print(f"Allocated remote image @ {remote_base:#x}")
        dbg.proc_protect(pid, remote_base, len(image), 7)

        for r_off, r_val in relas:
            struct.pack_into("<Q", image, r_off, remote_base + r_val)

        struct.pack_into(
            "<10Q", image, host_off,
            0x4D454E55484F5354,
            (lk_base + modlist_off) if modlist_off >= 0 else 0,
            (lk_base + dlsym_off) if dlsym_off >= 0 else 0,
            orig_pad,
            pad_slot,
            lk_base,
            pid,
            eboot_base,
            lk_base + mmap_off,
            lk_base + clock_off,
        )

        dbg.proc_write(pid, remote_base, bytes(image))
        try:
            dbg.proc_protect(pid, pad_slot & ~0x3FFF, 0x4000, 3)
        except RuntimeError as e:
            print(f"Warning: GOT proc_protect failed ({e}); continuing with kernel write")
        dbg.proc_write(pid, pad_slot, struct.pack("<Q", remote_base + boot_off))
        print(f"Installed pad_bootstrap @ {remote_base + boot_off:#x}")
    finally:
        dbg.close()


if __name__ == "__main__":
    main()
