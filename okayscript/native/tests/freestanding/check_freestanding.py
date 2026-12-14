#!/usr/bin/env python3
# Checks a --freestanding build's output (design note 123): an ELF64 object or executable for x86-64 or AArch64.
#   check_freestanding.py <file> [--listing <okayscript build --asm output>] [allowed undefined symbol...]
# - no instruction that asks the operating system for anything in the code: AArch64 `svc`, `hvc` and `smc`, word by
#   word; x86-64 `syscall` (0F 05), `sysenter` (0F 34) and `int 0x80` (CD 80), found by a byte search, and with
#   --listing (OkayCodegen's x86-64 listing of the same code: each instruction's offset and bytes) a hit counts only
#   where an instruction starts (the same bytes inside a longer one, such as a displacement, are not that
#   instruction); the listing's first bytes must be the code's, or the listing does not describe this file;
# - an executable has no interpreter and no dynamic section, and starts at the freestanding start code (x86-64
#   `xor ebp, ebp; and rsp, -16`; AArch64 `mov x29, xzr`); its code (no section header names it: from after the
#   program headers to the start code's endless jump) is what is searched;
# - an object needs no symbol from outside except the ones named (the host's).
# Prints "ok: ..." or the problems, exit 1. Written from the ELF gABI (header, section header, program header and
# symbol table layouts), the Intel SDM's encodings of those three instructions and the Arm ARM's exception-generating
# instruction class. Our own code.
import struct
import sys


def main():
    path = sys.argv[1]
    rest = sys.argv[2:]
    starts = None
    first = b""
    if rest[:1] == ["--listing"]:
        starts = {}  # each byte's offset: the instructions of its listing line
        for line in open(rest[1]):
            # "  OFFSET  BYTES...   instructions": the offset in columns 2-8, the bytes in 10-41 (one line may hold
            # several instructions: "mov r10, r8; mov r8, r9; syscall")
            if len(line) > 10 and line.startswith("  ") and all(c in "0123456789abcdef" for c in line[2:8]):
                off = int(line[2:8], 16)
                nbytes = len(line[10:42].split())
                for k in range(off, off + nbytes):
                    starts[k] = line[42:].strip()
                if off == len(first) and len(first) < 16:  # the first instructions' bytes: is it this code?
                    first += bytes(int(b, 16) for b in line[10:42].split())
        rest = rest[2:]
    allowed = set(rest)
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2:
        print(f"{path}: not an ELF64 file")
        return 1
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    e_entry, e_phoff, e_shoff = struct.unpack_from("<QQQ", data, 24)
    e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHHHH", data, 54)
    arm = e_machine == 183
    if e_machine not in (62, 183):
        print(f"{path}: machine {e_machine}, not x86-64 or AArch64")
        return 1
    problems = []
    sections = []
    for i in range(e_shnum):
        name, kind, flags, addr, off, size, link = struct.unpack_from("<IIQQQQI", data, e_shoff + i * e_shentsize)
        sections.append((name, kind, flags, addr, off, size, link))
    strtab = sections[e_shstrndx][4] if e_shnum else 0

    def sname(s):
        end = data.index(b"\0", strtab + s[0])
        return data[strtab + s[0]:end].decode()

    def scan(where, code):
        if starts is not None and not arm:
            # where the listing's code starts in this code: its first bytes, found once
            base = code.find(first)
            if len(first) < 8 or base < 0 or code.find(first, base + 1) >= 0:
                problems.append(f"{where}: the listing's first instructions are not found once in this code")
                base = 0
            code = code[base:]
        if arm:
            for at in range(0, len(code) - 3, 4):
                w = struct.unpack_from("<I", code, at)[0]
                if w & 0xFFE0001C == 0xD4000000 and w & 3 in (1, 2, 3):
                    kind = {1: "svc", 2: "hvc", 3: "smc"}[w & 3]
                    problems.append(f"{where}+{at:#x}: {kind} #{(w >> 5) & 0xFFFF}")
        else:
            for pat, kind in ((b"\x0f\x05", "syscall"), (b"\x0f\x34", "sysenter"), (b"\xcd\x80", "int 0x80")):
                at = code.find(pat)
                while at >= 0:
                    if starts is None or kind in starts.get(at, ""):
                        problems.append(f"{where}+{at:#x}: {kind}")
                    at = code.find(pat, at + 1)

    code_bytes = 0
    for s in sections:
        if not (s[2] & 4) or s[1] == 8:  # SHF_EXECINSTR, not NOBITS
            continue
        code = data[s[4]:s[4] + s[5]]
        code_bytes += len(code)
        scan(sname(s), code)
    if e_type == 2 and code_bytes == 0:
        # OkayCodegen's executables have one loadable segment and no .text section header: the code runs from the ELF
        # header (or the program headers before it) to the start code's endless jump (`jmp .` EB FE, `b .` 14000000)
        loads = [struct.unpack_from("<IIQQQQ", data, e_phoff + i * e_phentsize) for i in range(e_phnum)]
        seg = [p for p in loads if p[0] == 1 and p[3] <= e_entry < p[3] + p[5]]
        if seg:
            entry_off = seg[0][2] + (e_entry - seg[0][3])
            stop = b"\x00\x00\x00\x14" if arm else b"\xeb\xfe"
            end = data.find(stop, entry_off)
            # (the program headers are after the code in OkayCodegen's files; before it in others)
            begin = e_phoff + e_phnum * e_phentsize if e_phoff < entry_off else 64
            begin += (-begin) % (4 if arm else 1)
            if end >= 0:
                code = data[begin:end + len(stop)]
                code_bytes = len(code)
                scan("code", code)
    if code_bytes == 0:
        problems.append("no code")
    if e_type == 2:  # an executable
        for i in range(e_phnum):
            p_type = struct.unpack_from("<I", data, e_phoff + i * e_phentsize)[0]
            if p_type == 3:
                problems.append("it has an interpreter (PT_INTERP)")
            if p_type == 2:
                problems.append("it has a dynamic section (PT_DYNAMIC)")
        at = None
        for p_ in range(e_phnum):
            p_type, _, p_off, p_vaddr, _, p_filesz = struct.unpack_from("<IIQQQQ", data, e_phoff + p_ * e_phentsize)
            if p_type == 1 and p_vaddr <= e_entry < p_vaddr + p_filesz:
                at = p_off + (e_entry - p_vaddr)
        if at is None:
            problems.append(f"the entry point {e_entry:#x} is not in a loaded segment")
        else:
            want = b"\xfd\x03\x1f\xaa" if arm else b"\x31\xed\x48\x83\xe4\xf0"
            if data[at:at + len(want)] != want:
                problems.append(f"the entry point does not start with the freestanding start code: {data[at:at + 8].hex()}")
    elif e_type == 1:  # an object: what it needs from outside
        for s in sections:
            if s[1] != 2:  # SHT_SYMTAB
                continue
            strs = sections[s[6]][4]
            for at in range(s[4] + 24, s[4] + s[5], 24):
                st_name, st_info, _, st_shndx = struct.unpack_from("<IBBH", data, at)
                if st_shndx != 0 or st_name == 0:
                    continue
                end = data.index(b"\0", strs + st_name)
                n = data[strs + st_name:end].decode()
                if n not in allowed:
                    problems.append(f"it needs `{n}` from outside")
    else:
        problems.append(f"ELF type {e_type}, not an object or an executable")
    if problems:
        for p in problems:
            print(f"{path}: {p}")
        return 1
    print(f"ok: {path}: {'AArch64' if arm else 'x86-64'} {'executable' if e_type == 2 else 'object'}, "
          f"{code_bytes} bytes of code, no system call")
    return 0


if __name__ == "__main__":
    sys.exit(main())
