#!/usr/bin/env python3
"""Verify far2l's bundled Mach-O dependencies without executing any binaries.

Packaging uses @loader_path for every private dependency, so each image can be
checked independently of its host process. Only Apple's system libraries may
remain outside the bundle. Parsing load commands directly also allows this
check to run on Linux and BSD, without Xcode or third-party Python packages.
"""

import argparse
from pathlib import Path
import posixpath
import struct


THIN = {bytes.fromhex(magic): (endian, size) for magic, endian, size in (
    ("cefaedfe", "<", 28), ("feedface", ">", 28),
    ("cffaedfe", "<", 32), ("feedfacf", ">", 32),
)}
FAT = {bytes.fromhex(magic): (endian, layout) for magic, endian, layout in (
    ("cafebabe", ">", "iiIII"), ("bebafeca", "<", "iiIII"),
    ("cafebabf", ">", "iiQQII"), ("bfbafeca", "<", "iiQQII"),
)}
# LOAD, ID, WEAK, REEXPORT, LAZY and UPWARD dylib commands.
DYLIB_COMMANDS = {0xC, 0xD, 0x80000018, 0x8000001F, 0x20, 0x80000023}
LC_RPATH = 0x8000001C


def system_path(name):
    name = posixpath.normpath(name)
    return name in ("/usr/lib", "/System/Library") or name.startswith(("/usr/lib/", "/System/Library/"))


def read_slice(data, offset, size):
    end = offset + size
    endian, header_size = THIN[data[offset:offset + 4]]
    if size < header_size or end > len(data):
        raise ValueError("truncated Mach-O header")
    header = struct.unpack_from(endian + "IiiIIII", data, offset)
    cpu, ncmds, sizeofcmds = header[1], header[4], header[5]
    position = offset + header_size
    commands_end = position + sizeofcmds
    if commands_end > end:
        raise ValueError("truncated Mach-O load commands")
    references, rpaths = [], []
    for _ in range(ncmds):
        if position + 8 > commands_end:
            raise ValueError("missing Mach-O load command")
        command, length = struct.unpack_from(endian + "II", data, position)
        if length < 8 or position + length > commands_end:
            raise ValueError("invalid Mach-O load command size")
        if command in DYLIB_COMMANDS or command == LC_RPATH:
            minimum = 12 if command == LC_RPATH else 24
            if length < minimum:
                raise ValueError("truncated Mach-O path command")
            start = struct.unpack_from(endian + "I", data, position + 8)[0]
            if not minimum <= start < length:
                raise ValueError("invalid Mach-O path offset")
            raw = data[position + start:position + length]
            if b"\0" not in raw:
                raise ValueError("unterminated Mach-O path")
            name = raw.split(b"\0", 1)[0].decode("utf-8")
            (rpaths if command == LC_RPATH else references).append(name)
        position += length
    if position != commands_end:
        raise ValueError("inconsistent Mach-O load command count")
    return cpu, references, rpaths


def read_macho(path):
    with path.open("rb") as stream:
        magic = stream.read(4)
        if magic not in THIN and magic not in FAT:
            return []
        stream.seek(0)
        data = stream.read()
    if magic in THIN:
        return [read_slice(data, 0, len(data))]
    endian, layout = FAT[magic]
    if len(data) < 8:
        raise ValueError("truncated universal Mach-O header")
    count = struct.unpack_from(endian + "I", data, 4)[0]
    entry_size = struct.calcsize(endian + layout)
    if not count or 8 + count * entry_size > len(data):
        raise ValueError("invalid universal Mach-O architecture table")
    images = []
    for index in range(count):
        entry = struct.unpack_from(endian + layout, data, 8 + index * entry_size)
        cpu, _, offset, size = entry[:4]
        if offset < 8 + count * entry_size or data[offset:offset + 4] not in THIN:
            raise ValueError("invalid universal Mach-O slice")
        image = read_slice(data, offset, size)
        if image[0] != cpu:
            raise ValueError("universal Mach-O architecture mismatch")
        images.append(image)
    return images


def inside(path, app):
    return path == app or app in path.parents


def verify(app):
    app = app.resolve(strict=True)
    main = app / "Contents/MacOS/far2l"
    images = {}
    for path in sorted(app.rglob("*")):
        if path.is_symlink():
            if not inside(path.resolve(strict=True), app):
                raise RuntimeError(f"Symlink leaves the bundle: {path}")
            continue
        if path.is_file():
            try:
                slices = read_macho(path)
            except (ValueError, KeyError, struct.error) as error:
                raise RuntimeError(f"Invalid Mach-O {path}: {error}") from error
            if slices:
                images[path.resolve()] = slices
    if main.resolve() not in images:
        raise RuntimeError(f"Missing Mach-O executable: {main}")

    references_checked = 0
    for path, slices in images.items():
        for cpu, references, rpaths in slices:
            for rpath in rpaths:
                if system_path(rpath):
                    continue
                if not rpath.startswith("@loader_path/") or not inside(
                        (path.parent / rpath[len("@loader_path/"):]).resolve(), app):
                    raise RuntimeError(f"External or unsupported rpath in {path}: {rpath}")
            for name in references:
                if system_path(name):
                    continue
                if not name.startswith("@loader_path/"):
                    raise RuntimeError(f"Expected a bundled @loader_path reference in {path}: {name}")
                target = (path.parent / name[len("@loader_path/"):]).resolve()
                if not inside(target, app):
                    raise RuntimeError(f"Dependency leaves the bundle in {path}: {name}")
                if target not in images:
                    raise RuntimeError(f"Missing bundled Mach-O dependency in {path}: {name}")
                if cpu not in {image[0] for image in images[target]}:
                    raise RuntimeError(f"Dependency architecture mismatch in {path}: {name} (CPU {cpu:#x})")
                references_checked += 1
    print(f"Verified {len(images)} Mach-O files and {references_checked} bundled references in {app}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", type=Path, required=True)
    args = parser.parse_args()
    try:
        verify(args.app)
    except (RuntimeError, OSError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
