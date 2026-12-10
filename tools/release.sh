#!/bin/sh
# Puts what the project page hands out into docs/: the ESP32 firmware the page's installer writes,
# the patcher as one zip, and the card firmware. Run from anywhere; needs PlatformIO and Docker.
#   tools/release.sh            everything
#   tools/release.sh firmware   only the ESP32 firmware     (also: patcher, card)
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
what=${1:-all}

if [ "$what" = all ] || [ "$what" = firmware ]; then
    (cd "$root/firmware" && "${PIO:-pio}" run -e ps1link)       # PIO=/path/to/pio when several are installed
    out=$root/firmware/.pio/build/ps1link
    boot=$(find "$HOME/.platformio/packages" -name boot_app0.bin | head -1)
    cp "$out/bootloader.bin" "$out/partitions.bin" "$out/firmware.bin" "$boot" "$root/docs/firmware/"
    version=$(sed -n 's/.*FW_VERSION *= *"\([^"]*\)".*/\1/p' "$root/firmware/src/main.cpp")
    cat > "$root/docs/firmware/manifest.json" <<JSON
{
  "name": "PS1 Link",
  "version": "$version",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "ESP32-S3",
      "parts": [
        { "path": "bootloader.bin", "offset": 0 },
        { "path": "partitions.bin", "offset": 32768 },
        { "path": "boot_app0.bin", "offset": 57344 },
        { "path": "firmware.bin", "offset": 65536 }
      ]
    }
  ]
}
JSON
    echo "docs/firmware: $version"
fi

if [ "$what" = all ] || [ "$what" = patcher ]; then
    "$root/agent/build.sh" docker
    rm -f "$root/docs/patcher/ps1link-patcher.zip"
    (cd "$root" && zip -q -X docs/patcher/ps1link-patcher.zip patcher/patch.py patcher/ps1link-stub.psexe \
        "patcher/Patch games.command" patcher/patch-games.bat patcher/README.txt)
    echo "docs/patcher/ps1link-patcher.zip"
fi

if [ "$what" = all ] || [ "$what" = card ]; then
    "$root/card/build.sh"
fi
