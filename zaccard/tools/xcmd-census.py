#!/usr/bin/env python3
"""Inventory the XCMD and XFCN resources in HyperCard stacks.

ZacCard's compatibility work is driven by real externals, not by the ones we
happen to think of first.  This tool walks a folder, a set of stack files, or
an HFS/HFS+ disk image and prints the external commands each stack carries.

It reads only; it never loads or runs an XCMD/XFCN.  For disk images it uses
the user's `mac-hfs.py` (the same reader the Classic tools use) when that is
available.  Folders are read through ZacCard's sidecar conventions:

    name/..namedfork/rsrc
    name/rsrc
    ._name                     AppleDouble
    .AppleDouble/name
    .rsrc/name                 SheepShaver shared folders
    stem.rsrc

Examples:

    xcmd-census.py ~/Classic/HyperCard\\ 2.4.1
    xcmd-census.py --hfs-image ~/Downloads/The_Egyptian_Pyramids.iso
    xcmd-census.py --json stacks/ > census.json
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import os
import struct
import sys
from collections import Counter, defaultdict
from pathlib import Path

XCMD = 0x58434D44  # 'XCMD'
XFCN = 0x5846434E  # 'XFCN'
STAK = b"STAK"
MAX_STACK_SIZE = 128 * 1024 * 1024


def u16(data: bytes, offset: int) -> int:
    return struct.unpack_from(">H", data, offset)[0]


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from(">I", data, offset)[0]


def fourcc(value: int) -> str:
    return "".join(chr((value >> shift) & 0xFF) if 32 <= ((value >> shift) & 0xFF) < 127
                   else "?" for shift in (24, 16, 8, 0))


def mac_roman(data: bytes) -> str:
    return data.decode("mac_roman", "replace")


def round_up_128(value: int) -> int:
    return (value + 127) & ~127


def read_limited(path: Path, limit: int = MAX_STACK_SIZE) -> bytes | None:
    try:
        if not path.is_file():
            return None
        if path.stat().st_size > limit:
            return None
        return path.read_bytes()
    except OSError:
        return None


def parse_apple_entries(data: bytes):
    """Return the AppleSingle/Double entries as {id: bytes}.

    The caller decides whether a missing data fork is an error: a sidecar is
    supposed to have only the resource fork.
    """
    if len(data) < 26 or u32(data, 0) not in (0x00051600, 0x00051607):
        return None
    count = u16(data, 24)
    if 26 + count * 12 > len(data):
        return None
    entries = {}
    for i in range(count):
        at = 26 + i * 12
        entry_id, offset, length = struct.unpack_from(">III", data, at)
        if offset + length > len(data):
            continue
        entries[entry_id] = data[offset:offset + length]
    return entries


def looks_like_macbinary(data: bytes) -> bool:
    if len(data) < 128 or data[0] != 0 or data[74] != 0 or data[82] != 0:
        return False
    name_length = data[1]
    if not 1 <= name_length <= 63:
        return False
    data_length = u32(data, 83)
    rsrc_length = u32(data, 87)
    if data_length > MAX_STACK_SIZE or rsrc_length > MAX_STACK_SIZE:
        return False
    secondary = u16(data, 120)
    needed = 128 + round_up_128(secondary) + round_up_128(data_length)
    return needed + rsrc_length <= len(data) + 127


def unwrap(data: bytes):
    """Return (data_fork, resource_fork, type, creator, container)."""
    entries = parse_apple_entries(data)
    if entries is not None:
        kind = "AppleSingle" if u32(data, 0) == 0x00051600 else "AppleDouble"
        finder = entries.get(9, b"")
        ftype = finder[:4] if len(finder) >= 4 else b""
        creator = finder[4:8] if len(finder) >= 8 else b""
        return entries.get(1, b""), entries.get(2, b""), ftype, creator, kind
    if looks_like_macbinary(data):
        data_length = u32(data, 83)
        rsrc_length = u32(data, 87)
        data_offset = 128 + round_up_128(u16(data, 120))
        rsrc_offset = data_offset + round_up_128(data_length)
        return (data[data_offset:data_offset + data_length],
                data[rsrc_offset:rsrc_offset + rsrc_length],
                data[65:69], data[69:73], "MacBinary")
    return data, b"", b"", b"", "data fork"


def sidecar_resource(path: Path) -> tuple[bytes | None, str | None]:
    """Read a resource fork beside `path` using ZacCard's search order."""
    stem = path.stem if path.suffix and not path.name.startswith(".") else path.name
    candidates = [
        (path / "..namedfork" / "rsrc", False),
        (path / "rsrc", False),
        (path.parent / ("._" + path.name), True),
        (path.parent / ".AppleDouble" / path.name, True),
        (path.parent / ".rsrc" / path.name, False),
        (path.parent / (stem + ".rsrc"), False),
    ]
    for candidate, apple_double in candidates:
        try:
            if not candidate.is_file():
                continue
            raw = read_limited(candidate)
            if raw is None:
                continue
            if apple_double:
                entries = parse_apple_entries(raw)
                if entries is None or 2 not in entries:
                    continue
                return entries[2], str(candidate)
            return raw, str(candidate)
        except OSError:
            continue
    return None, None


def parse_resource_fork(data: bytes):
    """Yield {type, id, name, size} for every resource in a resource fork."""
    if len(data) < 16:
        return
    data_offset, map_offset, data_length, map_length = struct.unpack_from(">IIII", data, 0)
    if map_offset + map_length > len(data) or data_offset + data_length > len(data):
        return
    rmap = data[map_offset:map_offset + map_length]
    if len(rmap) < 28:
        return
    type_list_offset, name_list_offset = u16(rmap, 24), u16(rmap, 26)
    if type_list_offset + 2 > len(rmap):
        return
    type_count = u16(rmap, type_list_offset) + 1
    for type_index in range(type_count):
        entry = type_list_offset + 2 + type_index * 8
        if entry + 8 > len(rmap):
            break
        rtype = u32(rmap, entry)
        count = u16(rmap, entry + 4) + 1
        ref_offset = u16(rmap, entry + 6)
        for index in range(count):
            ref = type_list_offset + ref_offset + index * 12
            if ref + 12 > len(rmap):
                break
            resource_id = struct.unpack_from(">h", rmap, ref)[0]
            name_offset = u16(rmap, ref + 2)
            offset = u32(rmap, ref + 4) & 0xFFFFFF
            name = ""
            if name_offset != 0xFFFF:
                at = name_list_offset + name_offset
                if at < len(rmap):
                    length = rmap[at]
                    name = mac_roman(rmap[at + 1:at + 1 + length])
            data_at = data_offset + offset
            if data_at + 4 > len(data):
                continue
            size = u32(data, data_at)
            if data_at + 4 + size > len(data):
                continue
            yield {
                "type": fourcc(rtype),
                "type_code": rtype,
                "id": resource_id,
                "name": name,
                "size": size,
            }


def stack_record(path: str, data_fork: bytes, resource_fork: bytes | None,
                 container: str, rsrc_source: str | None):
    if len(data_fork) < 8 or data_fork[4:8] != STAK:
        return None
    externals = []
    if resource_fork:
        for resource in parse_resource_fork(resource_fork):
            if resource["type_code"] in (XCMD, XFCN):
                externals.append(resource)
    return {
        "path": path,
        "data_size": len(data_fork),
        "rsrc_size": len(resource_fork) if resource_fork else 0,
        "container": container,
        "rsrc_source": rsrc_source,
        "externals": externals,
    }


def scan_file(path: Path):
    raw = read_limited(path)
    if raw is None:
        return None
    data_fork, resource_fork, ftype, _creator, container = unwrap(raw)
    if len(data_fork) < 8 or data_fork[4:8] != STAK:
        return None
    rsrc_source = None
    if not resource_fork:
        resource_fork, rsrc_source = sidecar_resource(path)
    return stack_record(str(path), data_fork, resource_fork, container, rsrc_source)


def scan_folder(root: Path):
    records = []
    for dirpath, dirnames, filenames in os.walk(root):
        # Sidecars are read through their data file.
        dirnames[:] = sorted(d for d in dirnames if d not in (".rsrc", ".AppleDouble", ".finf"))
        for filename in sorted(filenames):
            if filename.startswith("._"):
                continue
            path = Path(dirpath) / filename
            try:
                if path.is_symlink() or not path.is_file():
                    continue
                record = scan_file(path)
            except OSError:
                continue
            if record:
                records.append(record)
    return records


def find_mac_hfs(explicit: str | None):
    candidates = [
        explicit,
        os.environ.get("ZACCARD_MAC_HFS"),
        "/usr/share/zacos9/tools/mac-hfs.py",
        str(Path(__file__).resolve().parents[3] / "tools" / "mac-hfs.py"),
    ]
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            spec = importlib.util.spec_from_file_location("zaccard_mac_hfs", candidate)
            if spec and spec.loader:
                module = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(module)
                return module
    return None


def scan_hfs(image: Path, hfs_tool: str | None, max_data_size: int):
    module = find_mac_hfs(hfs_tool)
    if module is None:
        raise SystemExit("xcmd-census: no mac-hfs.py found; pass --hfs-tool PATH")
    try:
        volume = module.open_volume(str(image))
    except Exception as error:  # mac-hfs.py raises its own MacVolumeError
        raise SystemExit(f"xcmd-census: {image}: {error}") from error

    records = []
    seen_folders = set()

    def walk(folder_id: int, prefix: str):
        if folder_id in seen_folders:
            return
        seen_folders.add(folder_id)
        for entry in sorted(volume.children.get(folder_id, []), key=lambda item: item["name"].casefold()):
            name = entry["name"]
            if entry["folder"]:
                walk(entry["id"], prefix + name + ":")
                continue
            if entry.get("rsrc_size", 0) <= 0:
                continue
            if entry.get("data_size", 0) > max_data_size:
                continue
            try:
                data_fork = volume.fork(entry, resource=False)
            except Exception:
                continue
            if len(data_fork) < 8 or data_fork[4:8] != STAK:
                continue
            try:
                resource_fork = volume.fork(entry, resource=True)
            except Exception:
                resource_fork = b""
            record = stack_record(f"{image}:{prefix}{name}", data_fork, resource_fork,
                                  "HFS image", str(image))
            if record:
                records.append(record)

    walk(2, "")
    return records


def report(records, args):
    counts = Counter()
    sizes = defaultdict(int)
    stacks_for = defaultdict(set)
    for record in records:
        for external in record["externals"]:
            key = (external["type"], external["name"] or f"id {external['id']}")
            counts[key] += 1
            sizes[key] += external["size"]
            stacks_for[key].add(record["path"])

    total_externals = sum(len(record["externals"]) for record in records)
    with_externals = sum(1 for record in records if record["externals"])
    if args.json:
        print(json.dumps({
            "stacks_scanned": len(records),
            "stacks_with_externals": with_externals,
            "external_resources": total_externals,
            "unique_externals": len(counts),
            "externals": [
                {
                    "type": kind,
                    "name": name,
                    "count": count,
                    "code_bytes": sizes[(kind, name)],
                    "stacks": sorted(stacks_for[(kind, name)]),
                }
                for (kind, name), count in counts.most_common()
            ],
            "stacks": records,
        }, indent=2, ensure_ascii=False))
        return

    print(f"Stacks scanned: {len(records)}")
    print(f"Stacks with externals: {with_externals}")
    print(f"External resources: {total_externals}")
    print(f"Unique externals: {len(counts)}")
    if counts:
        print()
        print(f"{'count':>5}  {'kind':4}  {'name':28}  {'code bytes':>10}  stacks")
        print(f"{'-'*5:>5}  {'-'*4:4}  {'-'*28:28}  {'-'*10:>10}  {'-'*6}")
        shown = 0
        for (kind, name), count in counts.most_common():
            if count < args.min_count:
                continue
            if args.top and shown >= args.top:
                break
            print(f"{count:5d}  {kind:4}  {name[:28]:28}  {sizes[(kind, name)]:10d}  "
                  f"{len(stacks_for[(kind, name)])}")
            shown += 1
    if args.show_stacks:
        print()
        for record in records:
            if not record["externals"]:
                continue
            print(record["path"])
            for external in record["externals"]:
                name = external["name"] or f"id {external['id']}"
                print(f"  {external['type']} {name} (id {external['id']}, {external['size']} bytes)")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="*", help="stack files or folders to scan")
    parser.add_argument("--hfs-image", action="append", default=[],
                        help="HFS/HFS+ image to scan (may be given more than once)")
    parser.add_argument("--hfs-tool", help="path to mac-hfs.py")
    parser.add_argument("--json", action="store_true", help="print machine-readable JSON")
    parser.add_argument("--show-stacks", action="store_true", help="list each stack's externals")
    parser.add_argument("--top", type=int, default=0, help="show only the N most common (0 = all)")
    parser.add_argument("--min-count", type=int, default=1, help="hide externals below this count")
    parser.add_argument("--max-data-size", type=int, default=32 * 1024 * 1024,
                        help="skip image files whose data fork is larger than this")
    args = parser.parse_args()

    if not args.paths and not args.hfs_image:
        parser.error("give at least one stack file, folder, or --hfs-image")

    records = []
    for path_text in args.paths:
        path = Path(path_text).expanduser()
        if not path.exists():
            print(f"xcmd-census: {path}: no such file or directory", file=sys.stderr)
            return 2
        if path.is_dir():
            records.extend(scan_folder(path))
        else:
            record = scan_file(path)
            if record:
                records.append(record)
    for image_text in args.hfs_image:
        records.extend(scan_hfs(Path(image_text).expanduser(), args.hfs_tool, args.max_data_size))

    report(records, args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
