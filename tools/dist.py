#!/usr/bin/env python3
"""What a release is made of, once tools/release.sh has filled docs/ from the sources.

    python3 tools/dist.py notes 0.16.0          that version's part of CHANGELOG.md, for the release's text
    python3 tools/dist.py files 0.16.0 dist     the files of the release, under the names it gives them

The release workflow (.github/workflows/release.yml) runs both; so can anyone, by hand.
"""
import os, shutil, sys, zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")


def notes(version):
    out, inside = [], False
    for line in open(os.path.join(ROOT, "CHANGELOG.md"), encoding="utf-8"):
        if line.startswith("## "):
            if inside:
                break
            inside = line[3:].split()[0] == version
            continue
        if inside:
            out.append(line)
    return "".join(out).strip() + "\n"


def files(version, out):
    docs = os.path.join(ROOT, "docs"); os.makedirs(out, exist_ok=True)
    for name, end in (("firmware.bin", ""), ("bootloader.bin", "-bootloader"), ("partitions.bin", "-partitions"), ("boot_app0.bin", "-boot_app0")):
        shutil.copy(os.path.join(docs, "firmware", name), os.path.join(out, f"ps1-link-{version}{end}.bin"))
    for name in sorted(os.listdir(os.path.join(docs, "card"))):
        if name.endswith("-link.uf2"):
            shutil.copy(os.path.join(docs, "card", name), os.path.join(out, "ps1-link-card-" + name[:-len("-link.uf2")] + ".uf2"))
    shutil.copy(os.path.join(docs, "patcher", "ps1link-patcher.zip"), os.path.join(out, "ps1-link-patcher.zip"))
    with zipfile.ZipFile(os.path.join(out, "ps1-link-case.zip"), "w", zipfile.ZIP_DEFLATED) as z:      # the case: every STL, with its folders
        case = os.path.join(docs, "case")
        for folder, _, names in sorted(os.walk(case)):
            for name in sorted(names):
                if name.endswith(".stl"):
                    path = os.path.join(folder, name)
                    z.write(path, os.path.join("ps1-link-case", os.path.relpath(path, case)))
    return sorted(os.listdir(out))


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "notes":
        text = notes(sys.argv[2])
        if not text.strip():
            sys.exit(f"CHANGELOG.md has no section for {sys.argv[2]}")
        sys.stdout.write(text)
    elif len(sys.argv) == 4 and sys.argv[1] == "files":
        print("\n".join(files(sys.argv[2], sys.argv[3])))
    else:
        sys.exit(__doc__)
