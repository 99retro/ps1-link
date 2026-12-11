"""PlatformIO pre-build step: pack web/index.html (the whole web interface, with the languages of
web/lang/ put in) into src/ui.h, gzipped, which is also how it is served."""
import gzip
import os
import sys

Import("env")  # noqa: F821  (provided by PlatformIO)

ROOT = env.subst("$PROJECT_DIR")  # noqa: F821
sys.path.insert(0, os.path.join(ROOT, "scripts"))
from ui_page import page as build_page  # noqa: E402

page = build_page(ROOT)
packed = gzip.compress(page.encode("utf-8"), 9, mtime=0)
lines = [", ".join(str(b) for b in packed[i:i + 24]) for i in range(0, len(packed), 24)]
with open(os.path.join(ROOT, "src", "ui.h"), "w") as out:
    out.write("// Generated from web/index.html by scripts/embed_ui.py: the web interface, gzipped. Do not edit.\n"
              "#pragma once\n#include <Arduino.h>\n\n"
              f"static const uint32_t UI_SIZE = {len(packed)};\n"
              "static const uint8_t UI[] PROGMEM = {\n    " + ",\n    ".join(lines) + "\n};\n")
print(f"web interface: {len(page)} bytes, {len(packed)} gzipped")
