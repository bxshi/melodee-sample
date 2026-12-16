#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Schwung's screen code for the MPC's binary: shared/, shadow/ and host/ (its font) with its MIT licence, from
build/deps/schwung (src/melodee/dependencies.py, the pinned release), as one pack the Makefile links in
(src/melodee/schwung/schwung_pack.S) and Melodee unpacks into RAM the first time a module's pages or a module want it
(src/melodee/schwung/mpc_device.cpp). The pack is the plug-in support pack's (tools/plugin_support/build.py): "MPS1",
a file count, then each file's name length, name, mode, size and bytes (little-endian 32-bit words), in name order.

    python3 tools/schwung_pack.py build/deps/schwung build/schwung.pack
"""
from pathlib import Path
import struct
import sys

PARTS = ("shared", "shadow", "host")


def files_of(folder):
    found = [folder / "LICENSE"]
    for part in PARTS:
        found += [p for p in (folder / part).rglob("*") if p.is_file()]
    return sorted(found, key=lambda p: p.relative_to(folder).as_posix())


def pack(folder, target):
    for needed in (folder / "LICENSE", *(folder / part for part in PARTS)):
        if not needed.exists():
            sys.exit(f"{needed} is missing: run tools/dependencies.py")
    files = files_of(folder)
    data = bytearray(b"MPS1") + struct.pack("<I", len(files))
    for path in files:
        name = path.relative_to(folder).as_posix().encode()
        body = path.read_bytes()
        data += struct.pack("<I", len(name)) + name + struct.pack("<II", path.stat().st_mode & 0o777, len(body)) + body
    target.parent.mkdir(parents=True, exist_ok=True)
    part = target.with_name(target.name + ".part")
    part.write_bytes(bytes(data))
    part.replace(target)
    print(f"{target}: {len(files)} files, {len(data) // 1024} KiB")


if __name__ == "__main__":
    pack(Path(sys.argv[1] if len(sys.argv) > 1 else "build/deps/schwung"),
         Path(sys.argv[2] if len(sys.argv) > 2 else "build/schwung.pack"))
