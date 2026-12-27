#!/usr/bin/env python3
# Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes a copy of ICU's data library (libicudata.so.NN) with only what the program needs.

Qt is linked to ICU and opens it for the alphabetical order of texts. The complete library also has
the names of countries, currencies, units, languages and time zones in hundreds of languages, and
the tables of old text encodings (the program converts those with iconv): about 30 MB.

Usage: slim-icu.py <libicudata.so.NN> <output> [C compiler]

What is asked for and missing is an ordinary "not found" for ICU, which then goes on with its root
data. See https://unicode-org.github.io/icu/userguide/icu_data/ for the names.
"""
import os
import re
import struct
import subprocess
import sys
import tempfile

KEEP = [re.compile(p) for p in (
    r"coll/.*",                       # alphabetical order, in every language
    r"(root|en|en_US|en_US_POSIX|pt|pt_BR|pt_PT|pool|res_index)\.res",
    r"zone/(root|en|pt|pt_PT|pool|res_index|tzdbNames)\.res",
    # Not of one language: calendars, time zones, which language stands in for which.
    r"(supplementalData|likelySubtags|keyTypeData|timezoneTypes|zoneinfo64|metaZones|windowsZones|"
    r"numberingSystems|plurals|pluralRanges|dayPeriods|genderList|grammaticalFeatures|icustd|icuver|langInfo)\.res",
    r"cnvalias\.icu",                 # the names of the encodings: without it not even UTF-8 opens
    r"(nfkc|nfkc_cf|uts46)\.nrm",
    r"ulayout\.icu",
)]


def fail(message):
    sys.exit(f"slim-icu: {message}")


def find_package(blob):
    """The data package inside the library: (start, size of its header)."""
    at = -1
    while (at := blob.find(b"CmnD", at + 1)) >= 0:
        start = at - 12  # MappedData (4 bytes) and the first 8 of UDataInfo come before the format
        if start >= 0 and blob[start + 2:start + 4] == b"\xda\x27":
            return start, struct.unpack_from("<H", blob, start)[0]
    fail("no ICU data package in this library")


def read_items(blob, start, header):
    base = start + header
    count = struct.unpack_from("<I", blob, base)[0]
    if not 100 < count < 100000:
        fail(f"unexpected number of items: {count}")
    toc = [struct.unpack_from("<II", blob, base + 4 + 8 * i) for i in range(count)]
    names = [blob[base + o:blob.index(b"\0", base + o)].decode("ascii") for o, _ in toc]
    offsets = [o for _, o in toc]
    if offsets != sorted(offsets) or names != sorted(names):
        fail("the items are not in the expected order")
    # The last one ends where the library's data does; its own length is not written anywhere, and
    # it is a language that is not kept.
    return [(names[i], blob[base + offsets[i]:base + offsets[i + 1]]) for i in range(count - 1)], names[-1]


def write_package(header, items):
    names = bytearray()
    toc_size = 4 + 8 * len(items)
    name_at, data_at = [], []
    for name, _ in items:
        name_at.append(toc_size + len(names))
        names += name.encode("ascii") + b"\0"
    position = toc_size + len(names)
    body = bytearray()
    first = position + (-position % 16)
    body += b"\0" * (first - position)
    for _, data in items:
        body += b"\0" * (-(toc_size + len(names) + len(body)) % 16)
        data_at.append(toc_size + len(names) + len(body))
        body += data
    toc = struct.pack("<I", len(items)) + b"".join(struct.pack("<II", n, d) for n, d in zip(name_at, data_at))
    return header + toc + bytes(names) + bytes(body)


def main():
    if len(sys.argv) not in (3, 4):
        fail("usage: slim-icu.py <libicudata.so.NN> <output> [C compiler]")
    source, output = sys.argv[1], sys.argv[2]
    compiler = sys.argv[3] if len(sys.argv) == 4 else "cc"
    with open(source, "rb") as f:
        blob = f.read()
    if blob[:6] != b"\x7fELF\x02\x01":
        fail("not a 64-bit little-endian library")
    start, header_size = find_package(blob)
    items, last = read_items(blob, start, header_size)
    match = re.fullmatch(r"(icudt(\d+)l)/.*", items[0][0])
    if not match:
        fail(f"unexpected name: {items[0][0]}")
    prefix, version = match.group(1) + "/", match.group(2)
    wanted = [(n, d) for n, d in items if any(p.fullmatch(n[len(prefix):]) for p in KEEP)]
    kept = {n[len(prefix):] for n, _ in wanted}
    for needed in ("root.res", "coll/root.res", "coll/ucadata.icu", "cnvalias.icu", "pool.res"):
        if needed not in kept:
            fail(f"{needed} is missing")
    if any(p.fullmatch(last[len(prefix):]) for p in KEEP):
        fail(f"the last item, {last}, would have to be kept")

    package = write_package(blob[start:start + header_size], wanted)
    with tempfile.TemporaryDirectory() as work:
        with open(os.path.join(work, "data.dat"), "wb") as f:
            f.write(package)
        with open(os.path.join(work, "data.S"), "w", encoding="ascii") as f:
            f.write(f"""    .section .rodata
    .balign 16
    .globl icudt{version}_dat
    .type icudt{version}_dat, %object
icudt{version}_dat:
    .incbin "data.dat"
    .size icudt{version}_dat, . - icudt{version}_dat
    .section .note.GNU-stack, "", %progbits
""")
        subprocess.run([*compiler.split(), "-shared", "-nostdlib", f"-Wl,-soname,libicudata.so.{version}", "-o", "slim.so", "data.S"],
                       cwd=work, check=True)
        with open(os.path.join(work, "slim.so"), "rb") as f:
            library = f.read()
    with open(output, "wb") as f:
        f.write(library)
    os.chmod(output, 0o755)
    print(f"ICU data: {len(items) + 1} items, {len(blob) / 1048576:.1f} MB -> {len(wanted)} items, {len(library) / 1048576:.1f} MB")


if __name__ == "__main__":
    main()
