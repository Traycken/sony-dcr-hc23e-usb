#!/usr/bin/env python3
"""Extract public symbols from an embedded CodeView NB11 block in a PE file."""

from __future__ import annotations

import argparse
import re
import struct
from pathlib import Path


def u16(data: bytes, offset: int) -> int:
    return struct.unpack_from("<H", data, offset)[0]


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def pe_layout(data: bytes) -> tuple[int, list[dict[str, int | str]]]:
    pe_offset = u32(data, 0x3C)
    if data[pe_offset : pe_offset + 4] != b"PE\0\0":
        raise ValueError("Signature PE introuvable")

    section_count = u16(data, pe_offset + 6)
    optional_header_size = u16(data, pe_offset + 20)
    optional_header = pe_offset + 24
    magic = u16(data, optional_header)
    image_base = u32(data, optional_header + 28) if magic == 0x10B else 0
    table_offset = pe_offset + 24 + optional_header_size
    sections = []
    for index in range(section_count):
        offset = table_offset + index * 40
        name = data[offset : offset + 8].split(b"\0", 1)[0].decode("ascii", "replace")
        sections.append(
            {
                "number": index + 1,
                "name": name,
                "virtual_size": u32(data, offset + 8),
                "rva": u32(data, offset + 12),
                "raw_size": u32(data, offset + 16),
                "raw_offset": u32(data, offset + 20),
            }
        )
    return image_base, sections


def rva_to_file(sections: list[dict[str, int | str]], rva: int) -> int | None:
    for section in sections:
        section_rva = int(section["rva"])
        extent = max(int(section["virtual_size"]), int(section["raw_size"]))
        if section_rva <= rva < section_rva + extent:
            return int(section["raw_offset"]) + rva - section_rva
    return None


def find_nb11(data: bytes) -> int:
    candidates = []
    start = 0
    while True:
        position = data.find(b"NB11", start)
        if position < 0:
            break
        candidates.append(position)
        start = position + 4

    for position in candidates:
        if position + 8 > len(data):
            continue
        directory_offset = u32(data, position + 4)
        directory = position + directory_offset
        if directory + 16 > len(data):
            continue
        header_size, entry_size = struct.unpack_from("<HH", data, directory)
        if header_size >= 16 and entry_size >= 12:
            return position
    raise ValueError("Bloc CodeView NB11 valide introuvable")


def public_symbols(data: bytes, nb11_offset: int) -> list[dict[str, int | str]]:
    directory = nb11_offset + u32(data, nb11_offset + 4)
    header_size, entry_size, entry_count, _, _ = struct.unpack_from("<HHIII", data, directory)

    global_publics = None
    for index in range(entry_count):
        entry = directory + header_size + index * entry_size
        subsection, module, offset, size = struct.unpack_from("<HHII", data, entry)
        if subsection == 0x012A and module == 0xFFFF:
            global_publics = (nb11_offset + offset, size)
            break
    if global_publics is None:
        raise ValueError("Sous-section sstGlobalPub (0x012A) introuvable")

    subsection, subsection_size = global_publics
    _, _, symbol_bytes, _, _ = struct.unpack_from("<HHIII", data, subsection)
    cursor = subsection + 16
    end = min(cursor + symbol_bytes, subsection + subsection_size, len(data))
    symbols = []

    while cursor + 4 <= end:
        record_length = u16(data, cursor)
        next_record = cursor + record_length + 2
        if record_length < 2 or next_record > end:
            break
        record_type = u16(data, cursor + 2)

        # S_PUB32_ST: flags:u32, offset:u32, segment:u16, Pascal string.
        if record_type == 0x1009 and record_length >= 15:
            flags = u32(data, cursor + 4)
            offset = u32(data, cursor + 8)
            segment = u16(data, cursor + 12)
            name_length = data[cursor + 14]
            name_start = cursor + 15
            name_end = min(name_start + name_length, next_record)
            name = data[name_start:name_end].decode("ascii", "replace")
            symbols.append(
                {
                    "name": name,
                    "segment": segment,
                    "offset": offset,
                    "flags": flags,
                    "record_offset": cursor,
                }
            )
        cursor = next_record

    return symbols


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=Path)
    parser.add_argument("--filter", default=".", help="Expression régulière appliquée au nom")
    parser.add_argument(
        "--pointers",
        action="store_true",
        help="Interprète les symboles de données comme des pointeurs PE 32 bits",
    )
    args = parser.parse_args()

    data = args.binary.read_bytes()
    image_base, sections = pe_layout(data)
    nb11_offset = find_nb11(data)
    matcher = re.compile(args.filter, re.IGNORECASE)

    print(f"NB11 file=0x{nb11_offset:X}")
    for symbol in public_symbols(data, nb11_offset):
        name = str(symbol["name"])
        if not matcher.search(name):
            continue
        segment = int(symbol["segment"])
        offset = int(symbol["offset"])
        if 1 <= segment <= len(sections):
            section = sections[segment - 1]
            rva = int(section["rva"]) + offset
            file_offset = int(section["raw_offset"]) + offset
            location = (
                f"seg={segment}:{section['name']}+0x{offset:X} "
                f"rva=0x{rva:X} file=0x{file_offset:X}"
            )
        else:
            location = f"seg={segment}+0x{offset:X}"
        pointer = ""
        if args.pointers and 1 <= segment <= len(sections):
            value_offset = int(sections[segment - 1]["raw_offset"]) + offset
            if value_offset + 4 <= len(data):
                value = u32(data, value_offset)
                target_rva = value - image_base if value >= image_base else value
                target_file = rva_to_file(sections, target_rva)
                if target_file is not None:
                    pointer = f" ptr=0x{value:X}->rva=0x{target_rva:X}/file=0x{target_file:X}"
                else:
                    pointer = f" value=0x{value:X}"
        print(f"{location}{pointer}  {name}")


if __name__ == "__main__":
    main()
