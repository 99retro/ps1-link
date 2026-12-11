#!/usr/bin/env python3
"""Puts the PS1 Link installer inside a PlayStation disc image, or takes it out again.

    patch.py status  <game.cue | game.bin | folder> ...
    patch.py patch   [--marks] [--tail] [--bare] <game.cue | game.bin | folder> ...
    patch.py unpatch <game.cue | game.bin | folder> ...

Run with no arguments (a double click), it asks what to do and where the games are.

A folder stands for every .cue under it. What "patch" changes in the image (a raw MODE2/2352 data
track), all of it in place:

  - the last four sectors of the disc's system area, empty on a licensed disc, receive the
    installer (ps1link-stub.psexe, with this game's RetroAchievements hash filled in);
  - a few sectors of the empty run at the end of the track receive what "unpatch" needs;
  - the directory record of the disc's boot file points at the installer instead;
  - the root directory gets one more record, PS1GAME.EXE, pointing at the real boot file.

A disc whose system area is not empty there is left alone, unless --tail allows the installer at
the end of the track too (where a drive emulator was seen failing to fetch it). --marks makes the
installer paint a square on the BIOS's screen at each step, to see where a boot stops. --bare
makes it start the game and nothing else (no agent, no achievements): when a game misbehaves, that
tells whether the changed image or the agent is to blame.

Nothing else moves, SYSTEM.CNF stays as it is, and the size of the image does not change. The
console then boots the installer, which tells the ESP32 which game this is, leaves the agent in
memory and has the BIOS load PS1GAME.EXE. See stub.c.
"""
import hashlib
import os
import re
import struct
import sys

SECTOR = 2352
STUB_MAGIC = b"PS1LINK-STUB-V1\0"
UNDO_MAGIC = b"PS1LINK-UNDO-V1\0"
GAME_NAME = b"PS1GAME.EXE;1"
MARGIN = 4          # empty sectors left before and after what we write
UNDO_AT = b"PS1LINK-UNDO-AT\0"   # at the end of an installer that is not next to its undo data: + its sector
# The installer goes in the last sectors of the disc's system area when they are empty (they follow
# the licence data and nothing uses them): right next to the directory and the game, so the BIOS
# does not have to cross the whole disc to fetch it and come back. A drive emulator stopped booting
# a game whose installer sat at the end of a 50 minute track.
LOW_FIRST, LOW_LAST = 12, 15
HERE = os.path.dirname(os.path.abspath(__file__))
# The installer, built by agent/build.sh: next to this file in a release, else where the build leaves it.
STUB = next((p for p in (os.path.join(HERE, "ps1link-stub.psexe"), os.path.join(HERE, "..", "agent", "build", "ps1link-stub.psexe"))
             if os.path.exists(p)), os.path.join(HERE, "ps1link-stub.psexe"))

# ---------------------------------------------------------------- sector checksums (ECMA-130)

EDC_LUT, ECC_F, ECC_B = [0] * 256, [0] * 256, [0] * 256
for _i in range(256):
    _edc = _i
    for _ in range(8):
        _edc = (_edc >> 1) ^ (0xD8018001 if _edc & 1 else 0)
    EDC_LUT[_i] = _edc
    _f = ((_i << 1) ^ (0x11D if _i & 0x80 else 0)) & 0xFF
    ECC_F[_i] = _f
    ECC_B[_i ^ _f] = _i


def _ecc(data, major_count, minor_count, major_mult, minor_inc):
    size = major_count * minor_count
    out = bytearray(major_count * 2)
    for major in range(major_count):
        index = (major >> 1) * major_mult + (major & 1)
        a = b = 0
        for _ in range(minor_count):
            value = data[index]
            index += minor_inc
            if index >= size:
                index -= size
            a ^= value
            b ^= value
            a = ECC_F[a]
        a = ECC_B[ECC_F[a] ^ b]
        out[major] = a
        out[major + major_count] = a ^ b
    return out


def seal(sector):
    """Recomputes EDC and ECC of a mode 2 form 1 sector (bytearray of 2352) after its data changed."""
    edc = 0
    for value in sector[16:2072]:
        edc = (edc >> 8) ^ EDC_LUT[(edc ^ value) & 0xFF]
    sector[2072:2076] = struct.pack("<I", edc)
    body = bytearray(4) + sector[16:2076]        # the address does not count in mode 2
    sector[2076:2248] = _ecc(body, 86, 24, 2, 86)
    body += sector[2076:2248]
    sector[2248:2352] = _ecc(body, 52, 43, 86, 88)
    return sector


# ---------------------------------------------------------------- the image


class Image:
    def __init__(self, path):
        self.path = path
        self.file = open(path, "r+b")
        self.sectors = os.path.getsize(path) // SECTOR
        raw = self.raw(16)
        if raw[:12] != b"\x00" + b"\xff" * 10 + b"\x00" or raw[15] != 2 or raw[25:30] != b"CD001":
            raise ValueError("not a MODE2/2352 PlayStation data track")
        pvd = raw[24:2072]
        self.root_lba, self.root_size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]

    def raw(self, lba):
        self.file.seek(lba * SECTOR)
        return bytearray(self.file.read(SECTOR))

    def data(self, lba, count=1):
        return b"".join(bytes(self.raw(lba + i)[24:2072]) for i in range(count))

    def write(self, lba, data, last=False):
        """Writes 2048 bytes of user data into a sector, as mode 2 form 1, keeping its address."""
        sector = self.raw(lba)
        sub = bytes([0, 0, 0x89 if last else 0x08, 0])
        sector[16:24] = sub + sub
        sector[24:2072] = data.ljust(2048, b"\0")
        self.file.seek(lba * SECTOR)
        self.file.write(seal(sector))

    def put(self, lba, raw):
        self.file.seek(lba * SECTOR)
        self.file.write(raw)

    def records(self, lba, size):
        """Directory records of a directory extent: (sector lba, offset, record bytes)."""
        for sector in range((size + 2047) // 2048):
            data, at = self.data(lba + sector), 0
            while at < 2048 and data[at]:
                yield lba + sector, at, data[at:at + data[at]]
                at += data[at]

    def find(self, path):
        """Record of a file given as RetroAchievements writes it (DIR\\FILE.EXE): (sector, offset, record)."""
        lba, size = self.root_lba, self.root_size
        parts = path.upper().split("\\")
        for depth, part in enumerate(parts):
            want = part.encode() + (b";1" if depth == len(parts) - 1 else b"")
            for sector, at, record in self.records(lba, size):
                name = bytes(record[33:33 + record[32]])
                if name.upper() == want or (depth < len(parts) - 1 and name.upper().split(b";")[0] == part.encode()):
                    if depth == len(parts) - 1:
                        return sector, at, record
                    lba, size = struct.unpack_from("<I", record, 2)[0], struct.unpack_from("<I", record, 10)[0]
                    break
            else:
                return None
        return None

    def files_end(self):
        """First sector after everything the file system uses: every file and directory, at any depth."""
        end, seen, todo = 0, set(), [(self.root_lba, self.root_size)]
        while todo:
            lba, size = todo.pop()
            if lba in seen or lba >= self.sectors:
                continue
            seen.add(lba)
            end = max(end, lba + (size + 2047) // 2048)
            for _, _, record in self.records(lba, size):
                at, length = struct.unpack_from("<I", record, 2)[0], struct.unpack_from("<I", record, 10)[0]
                if record[25] & 2:
                    if record[32] != 1 or record[33] > 1:        # not "." or ".."
                        todo.append((at, length))
                elif at < self.sectors:                          # a file within this track (not another track)
                    end = max(end, min(at + (length + 2047) // 2048, self.sectors))
        return min(end, self.sectors)

    def free_tail(self):
        """First sector of the run that ends the track holding nothing: no file, and no data either
        (a game may keep data outside the file system and find it by its position)."""
        lba = self.sectors
        while lba > 0 and not any(self.raw(lba - 1)[24:2072]):
            lba -= 1
        return max(lba, self.files_end())


def boot_of(image):
    """(boot file as RetroAchievements names it, STACK) from SYSTEM.CNF."""
    found = image.find("SYSTEM.CNF")
    if not found:
        raise ValueError("no SYSTEM.CNF: not a bootable PlayStation disc")
    record = found[2]
    text = image.data(struct.unpack_from("<I", record, 2)[0])[:struct.unpack_from("<I", record, 10)[0]].decode("latin1")
    boot = re.search(r"^\s*BOOT\s*=\s*(?:cdrom:)?\\*([^\s;]+)", text, re.M | re.I)
    stack = re.search(r"^\s*STACK\s*=\s*([0-9a-fA-F]+)", text, re.M | re.I)
    if not boot:
        raise ValueError("SYSTEM.CNF has no BOOT line")
    return boot.group(1), int(stack.group(1), 16) if stack else 0x801FFFF0


def retro_hash(name, image, lba, size):
    head = image.data(lba)
    if head[:8] == b"PS-X EXE":
        size = struct.unpack_from("<I", head, 0x1C)[0] + 2048
    return hashlib.md5(name.encode() + image.data(lba, (size + 2047) // 2048)[:size]).digest()


def state(image):
    """None when the image is as it came, else (first sector of the installer, sector with the undo data,
    first sector we took at the end of the track)."""
    name, _ = boot_of(image)
    found = image.find(name)
    if not found:
        raise ValueError(f"boot file {name} not found")
    lba, size = struct.unpack_from("<I", found[2], 2)[0], struct.unpack_from("<I", found[2], 10)[0]
    sectors = (size + 2047) // 2048
    body = image.data(lba, min(sectors, 8))
    if STUB_MAGIC not in body:
        return None
    undo, tail = lba + sectors, lba               # the undo data follows the installer,
    if body[size - 20:size - 4] == UNDO_AT:       # unless the installer says where it is
        undo = tail = struct.unpack_from("<I", body, size - 4)[0]
    if image.data(undo)[:16] != UNDO_MAGIC:
        raise ValueError("installer found but its undo data is missing")
    return lba, undo, tail


def unpatch(image):
    found = state(image)
    if not found:
        return "already as it came"
    stub, undo, tail = found
    data = image.data(undo)
    count = data[16]
    saved = []
    for i in range(count + 1):                   # every sector that was changed, as it was; first, an empty one
        lba = struct.unpack_from("<I", data, 16 + 4 * i)[0] if i else 0
        saved.append((lba, image.raw(undo + 1 + 2 * i)[24:2072] + image.raw(undo + 2 + 2 * i)[24:2072]))
    for lba, raw in saved[1:]:
        image.put(lba, raw[:SECTOR])
    for lba in range(tail, undo + 3 + 2 * count):   # the empty sectors differ only in their address
        image.put(lba, image.raw(lba)[:16] + saved[0][1][16:SECTOR])
    image.file.flush()
    return "installer removed"


def patch(image, marks=False, tail_allowed=False, bare=False):
    if state(image):
        unpatch(image)
    name, stack = boot_of(image)
    boot_sector, boot_at, boot = image.find(name)
    boot_lba, boot_size = struct.unpack_from("<I", boot, 2)[0], struct.unpack_from("<I", boot, 10)[0]
    if image.data(boot_lba)[:8] != b"PS-X EXE":
        raise ValueError(f"{name} is not a PS-X EXE")
    if image.find(GAME_NAME[:-2].decode()):
        raise ValueError("the disc already has a PS1GAME.EXE")
    head = image.data(boot_lba)
    text, text_size = struct.unpack_from("<I", head, 0x18)[0], struct.unpack_from("<I", head, 0x1C)[0]
    if (text & 0x1FFFFFFF) + text_size > 0x1F0000:
        raise ValueError("the game's code reaches the memory the installer runs from")

    stub = bytearray(open(STUB, "rb").read())
    at = stub.find(STUB_MAGIC)
    if at < 0:
        raise ValueError("ps1link-stub.psexe has no parameter block: rebuild it")
    stub[at + 16:at + 32] = retro_hash(name, image, boot_lba, boot_size)
    stub[at + 32:at + 72] = name.encode()[:39].ljust(40, b"\0")
    struct.pack_into("<I", stub, at + 112, stack)
    struct.pack_into("<I", stub, at + 116, struct.unpack_from("<I", head, 0x10)[0])  # entry (initial_pc)
    struct.pack_into("<I", stub, at + 120, (1 if marks else 0) | (2 if bare else 0))                        # flags: STUB_MARKS
    stub_sectors = (len(stub) + 2047) // 2048

    # The new record goes where the first sector of the root directory ends: the BIOS reads no further.
    root = bytearray(image.data(image.root_lba))
    end = 0
    while end < 2048 and root[end]:
        end += root[end]
    record = bytearray(boot)
    if len(GAME_NAME) != record[32]:             # another name length: rebuild around the system use bytes
        system_use = record[33 + record[32] + (1 - record[32] % 2):]
        record = record[:33] + GAME_NAME + (b"" if len(GAME_NAME) % 2 else b"\0") + system_use
        record[0], record[32] = len(record), len(GAME_NAME)
    else:
        record[33:33 + len(GAME_NAME)] = GAME_NAME
    if end + len(record) > 2048:
        raise ValueError("no room for one more file in the root directory")

    low = stub_sectors <= LOW_LAST - LOW_FIRST + 1 and not any(image.data(LOW_FIRST, LOW_LAST - LOW_FIRST + 1))
    if not low and not tail_allowed:
        raise ValueError("sectors 12 to 15 are in use: no place for the installer next to the game (--tail for the end of the track)")
    changed = sorted({image.root_lba, boot_sector} | (set(range(LOW_FIRST, LOW_FIRST + stub_sectors)) if low else set()))
    needed = (0 if low else stub_sectors) + 3 + 2 * len(changed)
    tail = image.free_tail()
    if image.sectors - tail < needed + 2 * MARGIN:
        raise ValueError(f"only {image.sectors - tail} empty sectors at the end of the track, {needed + 2 * MARGIN} needed")
    first = tail + MARGIN
    blank = image.raw(first)
    if any(image.raw(first + i)[16:] != blank[16:] for i in range(needed)):
        raise ValueError("the empty sectors at the end of the track are not all alike")

    # Where things go: the installer in the system area or, failing that, at the end of the track;
    # what is needed to undo all this always at the end of the track.
    at_stub, at_undo = (LOW_FIRST, first) if low else (first, first + stub_sectors)
    if low:
        if any(stub[-20:]):
            raise ValueError("the installer has no room for the address of its undo data")
        stub[-20:] = UNDO_AT + struct.pack("<I", at_undo)
    undo = bytearray(UNDO_MAGIC) + bytes([len(changed), 0, 0, 0])
    for lba in changed:
        undo += struct.pack("<I", lba)
    kept = [bytes(blank)] + [bytes(image.raw(lba)) for lba in changed]
    for i in range(stub_sectors):
        image.write(at_stub + i, bytes(stub[i * 2048:(i + 1) * 2048]), last=i == stub_sectors - 1)
    image.write(at_undo, bytes(undo))
    for i, raw in enumerate(kept):               # a raw sector is 2352 bytes: it takes two of ours
        image.write(at_undo + 1 + 2 * i, raw[:2048])
        image.write(at_undo + 2 + 2 * i, raw[2048:])
    first = at_stub

    root[end:end + len(record)] = record
    if boot_sector == image.root_lba:
        struct.pack_into("<I", root, boot_at + 2, first)
        struct.pack_into(">I", root, boot_at + 6, first)
        struct.pack_into("<I", root, boot_at + 10, len(stub))
        struct.pack_into(">I", root, boot_at + 14, len(stub))
    else:
        other = bytearray(image.data(boot_sector))
        struct.pack_into("<I", other, boot_at + 2, first)
        struct.pack_into(">I", other, boot_at + 6, first)
        struct.pack_into("<I", other, boot_at + 10, len(stub))
        struct.pack_into(">I", other, boot_at + 14, len(stub))
        sector = image.raw(boot_sector)
        sector[24:2072] = other
        image.put(boot_sector, seal(sector))
    sector = image.raw(image.root_lba)
    sector[24:2072] = root
    image.put(image.root_lba, seal(sector))
    image.file.flush()
    os.fsync(image.file.fileno())
    return f"installer at sector {first}, {name} hash {bytes(stub[at + 16:at + 32]).hex()}"


# ---------------------------------------------------------------- command line


def tracks(target):
    """Data track files named by the arguments: a .bin, a .cue (its first track) or a folder of them."""
    if os.path.isdir(target):
        for folder, _, files in sorted(os.walk(target)):
            for name in sorted(files):
                if name.lower().endswith(".cue") and not name.startswith("."):
                    yield from tracks(os.path.join(folder, name))
    elif target.lower().endswith(".cue"):
        text = open(target, encoding="latin1").read()
        first = re.search(r'FILE\s+"([^"]+)"\s+BINARY\s+TRACK\s+01\s+MODE2/2352', text, re.I)
        if first:
            yield os.path.join(os.path.dirname(target), first.group(1))
        else:
            print(f"{os.path.basename(target)}: first track is not MODE2/2352, skipped")
    else:
        yield target


def ask():
    """No arguments (a double click): the questions the command line would have answered."""
    print("PS1 Link: puts the achievements installer inside PlayStation disc images (.cue + .bin).\n")
    print("  1  Patch games (add the installer; already patched games are brought up to date)")
    print("  2  Unpatch games (put them back exactly as they were)")
    print("  3  Only show which games are patched\n")
    action = {"1": "patch", "2": "unpatch", "3": "status"}.get(input("Type 1, 2 or 3 and press Enter: ").strip())
    if not action:
        sys.exit("Nothing done.")
    print("\nDrag the folder with your games (or the SD card itself) into this window and press Enter:")
    # A dragged path arrives quoted (Windows) or with its spaces escaped (macOS, Linux).
    where = input("> ").strip()
    where = where[1:-1] if len(where) > 1 and where[0] == where[-1] and where[0] in "\"'" else where
    if os.name != "nt":
        where = re.sub(r"\\(.)", r"\1", where)
    if not os.path.exists(where):
        sys.exit(f"There is nothing at {where}")
    return [action, where]


def main():
    asked = len(sys.argv) < 2
    try:
        run(ask() if asked else sys.argv[1:])
    finally:
        if asked:
            input("\nPress Enter to close.")


def run(argv):
    arguments = [a for a in argv if not a.startswith("--")]
    options = {a for a in argv if a.startswith("--")}
    if len(arguments) < 2 or arguments[0] not in ("status", "patch", "unpatch") or options - {"--marks", "--tail", "--bare"}:
        sys.exit(__doc__)
    done = failed = 0
    for target in arguments[1:]:
        for path in tracks(target):
            label = os.path.basename(path)
            try:
                image = Image(path)
                if arguments[0] == "status":
                    found = state(image)
                    print(f"{label}: {'has the installer, at sector %d' % found[0] if found else 'as it came'}")
                elif arguments[0] == "patch":
                    print(f"{label}: {patch(image, '--marks' in options, '--tail' in options, '--bare' in options)}")
                else:
                    print(f"{label}: {unpatch(image)}")
                done += 1
            except (ValueError, OSError) as error:
                failed += 1
                print(f"{label}: NOT DONE, {error}")
    if done + failed > 1:
        print(f"{done} done, {failed} not done")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
