#!/usr/bin/env python3
"""Every text the Link's page translates (firmware/web/index.html, T('...')) has its entry in each
firmware/web/lang/<code>.json, every file has the same entries as en.json, and a piece of a sentence
keeps the spaces around it.

    python3 tools/check_ui_lang.py
"""
import json, pathlib, re, sys

web = pathlib.Path(__file__).resolve().parent.parent / "firmware" / "web"
page = (web / "index.html").read_text(encoding="utf-8")
used = set(re.findall(r"T\('((?:[^'\\]|\\.)*)'\)", page))
english = json.loads((web / "lang" / "en.json").read_text(encoding="utf-8"))
bad = 0
for key in sorted(used - english.keys()):
    bad += 1; print(f"en.json: {key!r} is used by the page and missing")
edges = lambda text: (len(text) - len(text.lstrip(" ")), len(text) - len(text.rstrip(" ")))
for path in sorted((web / "lang").glob("*.json")):
    other = json.loads(path.read_text(encoding="utf-8"))
    for key in english.keys() - other.keys():
        bad += 1; print(f"{path.name}: {key!r} is missing")
    for key in other.keys() - english.keys():
        bad += 1; print(f"{path.name}: {key!r} is not in en.json")
    for key, value in other.items():
        if key in english and edges(value) != edges(key):
            bad += 1; print(f"{path.name}: {key!r} lost or gained a space at an end: {value!r}")
print(f"{len(english)} texts, {len(list((web / 'lang').glob('*.json')))} languages, {bad} problems")
sys.exit(1 if bad else 0)
