PS1 Link: the game patcher
==========================

Puts the PS1 Link installer inside PlayStation disc images (.cue + .bin), so that
RetroAchievements work on the console, and takes it out again. The size of an image
does not change, and "unpatch" gives back the file you had, bit for bit.

You need Python 3 (macOS and Linux have it; on Windows it is in the Microsoft Store).

  macOS     double click "Patch games.command"
  Windows   double click "patch-games.bat"
  Linux     python3 patch.py

It asks what to do (1 patch, 2 unpatch, 3 only show) and where the games are: drag the
SD card, or a folder, into the window and press Enter.

From a terminal:

  python3 patch.py status  <game.cue | game.bin | folder>
  python3 patch.py patch   <game.cue | game.bin | folder>
  python3 patch.py unpatch <game.cue | game.bin | folder>

A game marked NOT DONE was left exactly as it was; the line says why.
After you update PS1 Link, patch again to bring the games up to date.

Everything else: https://99retro.github.io/ps1-link/
