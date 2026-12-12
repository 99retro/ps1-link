#!/usr/bin/env python3
"""The patcher on a disc image made here: patch, look, patch again, unpatch, and the file is the
one it was, bit for bit. Through the command line, as a person runs it.

    python3 patcher/test_patch.py

The image is the least a PlayStation disc can be for the patcher: a MODE2/2352 track with a volume
descriptor, a root directory, SYSTEM.CNF and a boot file. No game is needed, and none is here.
"""
import hashlib, os, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import patch as patcher                      # for its sector checksums only: the tool itself runs as a command

SECTORS, ROOT, CNF, EXE = 240, 22, 23, 24
NAME = "SLUS_999.99"


def sector(lba, data=b""):
    """A mode 2 form 1 sector with its address, as on a disc."""
    minute, second, frame = (lba + 150) // 4500, (lba + 150) // 75 % 60, (lba + 150) % 75
    bcd = lambda n: n // 10 * 16 + n % 10
    raw = bytearray(patcher.SECTOR)
    raw[0:12] = b"\x00" + b"\xff" * 10 + b"\x00"
    raw[12:16] = bytes([bcd(minute), bcd(second), bcd(frame), 2])
    raw[16:24] = bytes([0, 0, 8, 0]) * 2
    raw[24:24 + len(data)] = data
    return bytes(patcher.seal(raw))


def record(name, lba, size, folder=False):
    body = bytearray(33) + name + (b"" if len(name) % 2 else b"\0")
    body[0], body[25], body[32] = len(body), 2 if folder else 0, len(name)
    struct.pack_into("<I", body, 2, lba); struct.pack_into(">I", body, 6, lba)
    struct.pack_into("<I", body, 10, size); struct.pack_into(">I", body, 14, size)
    return bytes(body)


def disc():
    cnf = b"BOOT = cdrom:\\" + NAME.encode() + b";1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801fff00\r\n"
    exe = bytearray(2048 + 4096)                               # a PS-X EXE: its header, then 4096 bytes of "code"
    exe[0:8] = b"PS-X EXE"
    struct.pack_into("<I", exe, 0x10, 0x80010000); struct.pack_into("<I", exe, 0x18, 0x80010000); struct.pack_into("<I", exe, 0x1C, 4096)
    exe[2048:] = bytes((i * 7 + 1) & 0xFF for i in range(4096))
    volume = bytearray(2048)
    volume[0:6] = b"\x01CD001"; volume[6] = 1
    volume[156:190] = record(b"\0", ROOT, 2048, True)
    root = record(b"\0", ROOT, 2048, True) + record(b"\1", ROOT, 2048, True) + record(b"SYSTEM.CNF;1", CNF, len(cnf)) + record(NAME.encode() + b";1", EXE, len(exe))
    data = {16: bytes(volume), ROOT: root, CNF: cnf}
    data.update({EXE + i: bytes(exe[i * 2048:(i + 1) * 2048]) for i in range(len(exe) // 2048)})
    return b"".join(sector(lba, data.get(lba, b"")) for lba in range(SECTORS)), hashlib.md5(NAME.encode() + bytes(exe)).hexdigest()


def run(*arguments):
    done = subprocess.run([sys.executable, os.path.join(HERE, "patch.py"), *arguments], capture_output=True, text=True)
    return done.returncode, done.stdout + done.stderr


def main():
    image, wanted_hash = disc()
    with tempfile.TemporaryDirectory(prefix="ps1 link ") as folder:      # a space in the path, as a dragged folder may have
        track = os.path.join(folder, "Game (USA).bin")
        open(track, "wb").write(image)
        open(os.path.join(folder, "Game (USA).cue"), "w").write('FILE "Game (USA).bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
        read = lambda: open(track, "rb").read()

        code, said = run("status", folder)
        assert code == 0 and "as it came" in said, said
        code, said = run("patch", folder)
        assert code == 0 and "installer at sector 12" in said and wanted_hash in said, said          # the hash RetroAchievements knows the game by
        patched = read()
        assert len(patched) == len(image) and patched != image
        assert patcher.STUB_MAGIC in patched and b"PS1GAME.EXE;1" in patched
        code, said = run("status", folder)
        assert code == 0 and "has the installer, at sector 12" in said, said
        code, said = run("patch", "--bare", track)                                                # again, by the .bin: brought up to date, not stacked
        assert code == 0 and "installer at sector 12" in said, said
        assert patched.count(patcher.STUB_MAGIC) == read().count(patcher.STUB_MAGIC)
        code, said = run("unpatch", os.path.join(folder, "Game (USA).cue"))
        assert code == 0 and "installer removed" in said, said
        assert read() == image, "unpatch did not give back the file it was given"
        code, said = run("unpatch", folder)
        assert code == 0 and "already as it came" in said, said

        open(track, "wb").write(image[:16 * patcher.SECTOR] + bytes(len(image) - 16 * patcher.SECTOR))   # not a disc: left alone, and said so
        before = read()
        code, said = run("patch", folder)
        assert code == 1 and "NOT DONE" in said and read() == before, said
    print("patcher tests passed")


if __name__ == "__main__":
    main()
