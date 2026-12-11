#!/bin/sh
# macOS: double click (the first time: right click, Open). Asks what to do and where the games are.
cd "$(dirname "$0")" || exit 1
if ! python3 -c "" 2>/dev/null; then
    echo "Python 3 is not on this Mac yet."
    echo "Accept the developer tools macOS offers, or install Python from https://www.python.org/downloads/ , and open this again."
    printf "Press Enter to close. "; read -r _
    exit 1
fi
exec python3 patch.py
