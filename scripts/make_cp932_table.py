#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes src/core/formats/Cp932Table.inc: the two-byte characters of CP932, from Python's codec.

One row per lead byte (0x81-0x9F, 0xE0-0xEF, 0xFA-0xFC), 188 trail bytes each (0x40-0x7E, 0x80-0xFC);
0 where there is none.
"""
from pathlib import Path

LEADS = [*range(0x81, 0xA0), *range(0xE0, 0xF0), *range(0xFA, 0xFD)]
TRAILS = [t for t in range(0x40, 0xFD) if t != 0x7F]


def char(lead, trail):
    try:
        return ord(bytes([lead, trail]).decode("cp932"))
    except (UnicodeDecodeError, TypeError):
        return 0


def main():
    values = [char(lead, trail) for lead in LEADS for trail in TRAILS]
    # The encoder takes the first place a character has, skipping 0xED and 0xEE: the same choice as Windows
    # (Python takes 0xED and 0xEE for the characters that are there and in 0xFA-0xFC).
    first = {}
    for i, value in enumerate(values):
        lead = LEADS[i // len(TRAILS)]
        if value and lead not in (0xED, 0xEE):
            first.setdefault(value, bytes([lead, TRAILS[i % len(TRAILS)]]))
    for value in set(values) - {0}:
        python = chr(value).encode("cp932")
        assert value in first and (first[value] == python or python[0] in (0xED, 0xEE)), hex(value)
    lines = [", ".join(f"0x{v:04X}" for v in values[i:i + 16]) + "," for i in range(0, len(values), 16)]
    out = Path(__file__).resolve().parent.parent / "src/core/formats/Cp932Table.inc"
    out.write_text("// Written by scripts/make_cp932_table.py: do not edit.\n" + "\n".join(lines) + "\n")
    print(len(values), "entries")


if __name__ == "__main__":
    main()
