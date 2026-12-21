#!/usr/bin/env python3
"""Build a Module.symvers for a kernel you cannot rebuild.

The image's kernel has CONFIG_MODVERSIONS=y, so a loadable module must carry the
exact CRC the kernel was built with for every symbol it imports. Every .ko in the
running system carries a __versions section of (crc, name) pairs, so those CRCs
can be recovered from the modules themselves.

Usage: harvest_versions.py <dir-with-ko-files> > Module.symvers
"""
import os
import struct
import sys


def elf_sections(data):
    if data[:4] != b"\x7fELF":
        return {}
    endian = "<" if data[5] == 1 else ">"
    if data[4] == 1:  # ELF32
        shoff = struct.unpack_from(endian + "I", data, 0x20)[0]
        shentsize = struct.unpack_from(endian + "H", data, 0x2E)[0]
        shnum = struct.unpack_from(endian + "H", data, 0x30)[0]
        shstrndx = struct.unpack_from(endian + "H", data, 0x32)[0]
        fmt = endian + "IIIIIIIIII"
    else:
        shoff = struct.unpack_from(endian + "Q", data, 0x28)[0]
        shentsize = struct.unpack_from(endian + "H", data, 0x3A)[0]
        shnum = struct.unpack_from(endian + "H", data, 0x3C)[0]
        shstrndx = struct.unpack_from(endian + "H", data, 0x3E)[0]
        fmt = endian + "IIQQQQIIQQ"
    secs = [struct.unpack_from(fmt, data, shoff + i * shentsize) for i in range(shnum)]
    strtab = secs[shstrndx]
    names = data[strtab[4]:strtab[4] + strtab[5]]
    out = {}
    for f in secs:
        name = names[f[0]:names.find(b"\0", f[0])].decode()
        out[name] = (f[4], f[5])
    return out


def main():
    root = sys.argv[1]
    seen = {}
    for dirpath, _, files in os.walk(root):
        for fn in files:
            if not fn.endswith(".ko"):
                continue
            data = open(os.path.join(dirpath, fn), "rb").read()
            secs = elf_sections(data)
            if "__versions" not in secs:
                continue
            off, size = secs["__versions"]
            blob = data[off:off + size]
            # struct modversion_info { unsigned long crc; char name[MODULE_NAME_LEN]; }
            for i in range(0, len(blob) - 63, 64):
                crc = struct.unpack_from("<I", blob, i)[0]
                name = blob[i + 4:i + 64].split(b"\0")[0].decode(errors="replace")
                if name and name not in seen:
                    seen[name] = crc
    for name, crc in seen.items():
        sys.stdout.write("0x%08x\t%s\tvmlinux\tEXPORT_SYMBOL\n" % (crc, name))
    sys.stderr.write("%d symbols\n" % len(seen))


main()
