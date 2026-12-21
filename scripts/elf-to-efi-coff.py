#!/usr/bin/env python3
"""Convert a bounded x86-64 PIC ELF object to a PE/COFF object.

Only section-relative PC32 and PLT32 relocations are accepted. Every target
must be defined in the input object. This keeps the EFI image position independent.
"""
from pathlib import Path
import struct
import sys


def convert(data):
    if data[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<HH", data, 16) != (1, 62):
        raise ValueError("expected a little-endian x86-64 ELF relocatable object")
    shoff = struct.unpack_from("<Q", data, 40)[0]
    entsize, count, names_index = struct.unpack_from("<HHH", data, 58)
    if entsize != 64:
        raise ValueError("unexpected ELF section header size")
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + 64*i) for i in range(count)]

    def contents(section):
        return data[section[4]:section[4]+section[5]]

    def string(table, offset):
        return table[offset:table.index(0, offset)].decode("ascii")

    names = contents(sections[names_index])
    by_name = {string(names, s[0]): i for i, s in enumerate(sections)}
    specs = [(".text", b".text", 0x60500020), (".data", b".data", 0xc0500040),
             (".rodata", b".rdata", 0x40500040)]
    mapping = {by_name[name]: n for n, (name, _, _) in enumerate(specs) if name in by_name}
    if len(mapping) != 3:
        raise ValueError("expected text, data and rodata sections")
    for i, s in enumerate(sections):
        if s[2] & 2 and s[5] and s[1] != 7 and i not in mapping:
            raise ValueError(f"unsupported allocated section {string(names, s[0])}")
    symtab = sections[by_name[".symtab"]]
    strings = contents(sections[symtab[6]])
    symbols = [struct.unpack_from("<IBBHQQ", contents(symtab), at)
               for at in range(0, symtab[5], 24)]
    entry = [s for s in symbols if string(strings, s[0]) == "efi_main"]
    if len(entry) != 1 or entry[0][3] != by_name[".text"]:
        raise ValueError("missing EFI entry point")
    payloads = [bytearray(contents(sections[i])) for i in mapping]
    # mapping iteration follows the order of specs.
    relocations = [[] for _ in specs]
    for section in sections:
        if section[1] != 4:  # SHT_RELA
            continue
        if section[7] not in mapping:
            raise ValueError("relocation in unsupported section")
        dest = mapping[section[7]]
        for at in range(0, section[5], 24):
            offset, info, addend = struct.unpack_from("<QQq", contents(section), at)
            kind, symbol = info & 0xffffffff, symbols[info >> 32]
            if kind not in (2, 4) or symbol[3] not in mapping or offset + 4 > len(payloads[dest]):
                raise ValueError(f"unsupported relocation type {kind}, symbol section {symbol[3]}, name {string(strings, symbol[0])}")
            target = mapping[symbol[3]]
            struct.pack_into("<i", payloads[dest], offset, symbol[4] + addend + 4)
            relocations[dest].append((offset, target, 4))  # IMAGE_REL_AMD64_REL32
    if any(len(r) > 65535 for r in relocations):
        raise ValueError("too many relocations")
    result = bytearray(20 + 40 * len(specs))
    headers = []
    for i, (_, name, flags) in enumerate(specs):
        result.extend(bytes((-len(result)) % 16))
        raw = len(result)
        result.extend(payloads[i])
        rel = len(result) if relocations[i] else 0
        for relocation in relocations[i]:
            result.extend(struct.pack("<IIH", *relocation))
        headers.append(struct.pack("<8sIIIIIIHHI", name, 0, 0, len(payloads[i]), raw,
                                   rel, 0, len(relocations[i]), 0, flags))
    symbol_offset = len(result)
    for i, (_, name, _) in enumerate(specs):
        result.extend(struct.pack("<8sIhHBB", name, 0, i+1, 0, 3, 0))
    result.extend(struct.pack("<8sIhHBB", b"efi_main", entry[0][4], 1, 0x20, 2, 0))
    result.extend(struct.pack("<I", 4))
    struct.pack_into("<HHIIIHH", result, 0, 0x8664, len(specs), 0, symbol_offset, 4, 0, 0)
    for i, header in enumerate(headers):
        result[20+40*i:60+40*i] = header
    return result


if __name__ == "__main__":
    try:
        Path(sys.argv[2]).write_bytes(convert(Path(sys.argv[1]).read_bytes()))
    except (IndexError, KeyError, OSError, ValueError, struct.error) as error:
        raise SystemExit(f"EFI object conversion: {error}") from error
