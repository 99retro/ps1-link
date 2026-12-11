# The card firmware

PS1 Link needs the memory card to carry bytes between the console and its USB port. That is an
addition to [sd2psXtd](https://github.com/sd2psXtd/firmware) 1.5.2, kept here as patches:

- `0001-feat-ps1-link-relay-…patch`: MMCE command `2Ah` (the console hands the card up to 64 bytes
  and takes up to 64 back, once per frame), `!L <hex>` lines on the USB serial console for what
  came up, a `link <hex>` command for what goes down, and a `status` command (card folder and
  channel in use, relay counters). A console that never sends `2Ah` sees a stock sd2psXtd.
- `0002-feat-usb-room-for-several-console-lines-…patch`: 1024 bytes of USB serial receive buffer
  and 512 of transmit, instead of 64 each, so that the Link can hand the card a batch of `link`
  lines at once. The Link looks at the card's version: from `1.5.2-link2` it sends an unlock
  balloon 120 bytes at a time, before that 48.
- `0003-feat-ps1-card-images-read-and-replaced-…patch`: the console commands the Link's save manager
  uses. `get <path> <offset> <count>` answers `!F <offset> <hex>` with a piece of a card image;
  `put <image>.new <offset> <hex>` writes a piece of a new one, which `stage <image>` can start as
  a copy of the image so that only what changes has to travel; `adopt <image>` puts the `.new` in
  the place of the image and `retire <image>` takes the image away, both keeping what was there as
  `<image>.bak`. For the card in use the change waits for the console to let go of it. Version
  `1.5.2-link3`. **Run on a PSXMemCard Gen2: every command from a computer's USB against a backup of
  the microSD, then through a Link with the card in a console that was on (a test card written,
  read back, changed and removed). Changing the card in use while the console reads it has not
  been tried. Not in the ready-made files below yet.**

## Ready-made files

`docs/card/` (and the [project page](https://99retro.github.io/ps1-link/#card)) has one UF2 per board:

| File | Boards | Status |
|---|---|---|
| `sd2psx-link.uf2` | sd2psx, PSXMemCard Gen2 | this file runs on a PSXMemCard Gen2 |
| `pmcplus-link.uf2` | PMC+ | builds, never run |
| `psxmemcard-link.uf2` | PSXMemCard (first generation) | builds, never run |
| `sd2psxlite-link.uf2` | sd2psxlite | builds, never run |
| `pmczero-link.uf2` | PMCZero | builds, never run |

The card reports version `1.5.2-link2`.

## Flashing

1. Take the card out of the console and plug it into a computer by USB.
2. Put it in update mode. Your card maker's instructions say how; a card that already runs
   sd2psXtd 1.5 or newer also takes the command `reset bl` on its USB serial console (the button on
   the project page sends it).
3. A drive named `RPI-RP2` appears (in the Finder's sidebar or in This PC; it may not show on the
   desktop). Copy the UF2 to it. The card restarts by itself.

The microSD stays inside the card the whole time: what goes on the computer's USB is the card
itself, not its microSD in a reader.

The microSD is not written. To go back, flash an official
[sd2psXtd release](https://github.com/sd2psXtd/firmware/releases) the same way.

**Keep the card in PS1 mode.** A card in PS2 mode in a PlayStation can damage the console.

## Building

```sh
card/build.sh        # needs git and Docker; clones sd2psXtd, applies the patches, builds all five
```

The sources stay in `card/src`. sd2psXtd is under the GPL-3.0, and so is this patch.
