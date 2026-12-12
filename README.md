<p align="center"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/brand/logo-dark.svg"><img src="docs/brand/logo-light.svg" alt="PS1 Link: RetroAchievements on a real PlayStation" width="430"></picture></p>

# PS1 Link

RetroAchievements on a real PlayStation, with the unlock drawn over the game: an ESP32-S3 on the
USB port of a memory card that runs [sd2psXtd](https://github.com/sd2psXtd/firmware), in a console
that loads its games from a [PicoStation](https://github.com/paulocode/picostation). No soldering,
and the PicoStation keeps its firmware. The PlayStation sibling of
[SC64 Link](https://github.com/99retro/sc64-link).

```
PlayStation <-memory card slot-> card (sd2psXtd + relay) <-USB-> ESP32-S3 <-Wi-Fi-> LAN (browser, MQTT)
```

![The unlock balloon as the console draws it](docs/img/tv-unlock-box.png)

Project page, with the installers: <https://99retro.github.io/ps1-link/>

## How it works

A PlayStation gives a running game the whole machine, and the only thing it lets talk back is the
memory card. So:

1. **A tool prepares each game** (`patcher/`). It writes an 8 KB installer into four sectors of the
   disc image that licensed discs leave empty and points the disc's boot entry at it. Nothing moves,
   the size stays, and `unpatch` gives the original back bit for bit.
2. **The installer runs first** (`agent/stub.c`). It finds the card, tells the Link which game this
   is (the hash RetroAchievements uses), leaves a 3 KB agent in the kernel's memory and has the BIOS
   load the game.
3. **The agent runs once per frame** (`agent/agent.c`), in the vertical blank. It sends the card the
   bytes that changed in the memory the game's achievements read, and takes orders back.
4. **The card relays** (`card/`): one command added to sd2psXtd carries those bytes between the
   console and the card's USB port.
5. **The Link judges** (`firmware/`): it keeps a mirror of that memory, runs rcheevos on it, sends
   each unlock to RetroAchievements and the balloon (badge, points, name) back down the same way.

## What it does

- **Achievements while you play**, softcore, on the account you sign in with on the Link's page.
- **The balloon on the TV**: 208 by 18 pixels, the achievement's badge in 16 colours, drawn two rows
  per frame so that the game never waits for it. It reaches the console about 0.7 s after the unlock
  (measured on Castlevania: Symphony of the Night; the badges are fetched when the game starts).
- **A web interface** at `http://ps1link.local/` laid out like the project's page and in the same
  pixel art (the two share one stylesheet), in eight
  languages (the balloon's headline follows the choice): what is
  being played, the last unlock, the history of sessions (with where a game stopped when it did not
  work), every PlayStation achievement list, and the card's folders and channels to switch.
- **Saves from the browser**: the saves of each card with their icons; download one or the whole
  card, upload a save (`.mcs`) or a card, delete. The card keeps what it had as a copy on the
  microSD (`.bak`), and nothing changes while a game runs.
- **MQTT** with Home Assistant discovery: console on or off, game, last unlock.

## Build one

The [project page](https://99retro.github.io/ps1-link/#build) does all of this from a browser. In
short:

| Part | What |
|---|---|
| Console | a PlayStation with a PicoStation, on its own firmware (tested: SCPH-5501) |
| Memory card | one that runs sd2psXtd: PSXMemCard Gen2 (tested), sd2psx, PMC+, PSXMemCard, PMCZero |
| Board | ESP32-S3 dev board, N16R8, two USB-C sockets (tested on a YD-ESP32-S3) |
| Cable, power | USB-C with data from the board to the card; any 5 V charger for the board |

1. **Leave the board's USB-OTG jumper open.** The console powers the card. (SC64 Link needs it
   closed; a board prepared for that one is not for this.)
2. **Flash the Link**: the installer on the page, or `cd firmware && pio run -e ps1link -t upload`
   with the board's `COM` socket on a cable. (If the board does not show up on `COM`, its `USB` socket
   works too: hold `BOOT` while plugging the cable in.)
3. **Flash the card** with the UF2 for your board from `docs/card/`: see [card/](card/README.md).
4. **Plug it in**: card in either slot, the board's `USB` socket to the card, `COM` to the charger.
5. **Wi-Fi**: join the `PS1-Link` access point, open `http://192.168.4.1/`, and in System give
   your network (2.4 GHz). From then on: `http://ps1link.local/`.
6. **RetroAchievements**: sign in under Achievements. The Link keeps only the token.
7. **Prepare the games** on the PicoStation's SD card: see below.
8. **Play**: open a game from the PicoStation's menu as always.

## A case to print

![Three cases: a memory card, the pad's four buttons, the logo's chain](docs/case/render-all.webp)

Three lids on one base, for the board without pin headers: `docs/case/base.stl` and
`lid-card.stl`, `lid-pad.stl` or `lid-mark.stl` (the [page](https://99retro.github.io/ps1-link/#case)
has the buttons). It is the [SC64 Link case](https://github.com/99retro/sc64-link/tree/main/case),
printed and fitted, with a PlayStation face; these three lids have not been printed yet.
[`case/`](case/) says how to print them, in one colour or several, and how they are made.

## Preparing games

Download `ps1link-patcher.zip` from the page (or use `patcher/` here). It needs Python 3 and
nothing else.

- macOS: double click `Patch games.command`. Windows: `patch-games.bat`. Linux: `python3 patch.py`.
  It asks what to do and where the games are; drag the SD card into the window.
- Or from a terminal:

```sh
python3 patcher/patch.py status  /Volumes/PICOSTATION     # which games have the installer
python3 patcher/patch.py patch   /Volumes/PICOSTATION     # add it, or bring it up to date
python3 patcher/patch.py unpatch "Game (USA).cue"         # back to the original, bit for bit
python3 patcher/patch.py patch --marks "Game (USA).cue"   # a coloured square per boot step, to see where a boot stops
python3 patcher/patch.py patch --bare "Game (USA).cue"    # the installer without the agent: is it the image or the agent?
```

Images are `.cue` + `.bin`, raw MODE2/2352. A game is left alone, and the line says why, when its
code reaches the memory the installer runs from, when the disc's root directory is full, or when
the image has data where the installer would go. Of 113 images it was run on, 106 were prepared.

With `--marks` the installer paints squares at the top left of the BIOS's screen: blue (it is
running), yellow (the agent is in place), green (the BIOS was asked to read the game), white (it
read it, the game is starting). A red one, painted with or without `--marks`, is one time the BIOS
could not read the game.

## When it does not work

- **Nothing under Achievements while you play**: in System, "Achievements on the card" must read
  "firmware with the Link relay" (else the card lacks the relay); the cable to the card must carry data; the
  game must be prepared (`patch.py status`).
- **The game stops at the black logo screen**: patch it again with `--marks` and read the squares
  (see above).
- **The console goes to its own menu** (Memory Card, CD Player): it did not see a disc. It has
  happened now and then here; opening the game again was enough.
- **The history says the disc is unknown**: the game runs, but RetroAchievements does not list this
  copy.
- **The history says the agent did not answer**: the game did not start after the installer.
- **A game misbehaves or freezes**: `patch.py unpatch` gives the original back. `patch.py patch
  --bare` keeps the installer but leaves the agent out, which tells whether the changed image or the
  agent is to blame. Open an issue with the game, what the history said and which of the two it was.
- **See the balloon without an unlock**: `http://ps1link.local/api/live/popup?title=Hello` with a
  prepared game running.

## Limits

PS1 Link is experimental and young.

- **Tested on one console and one card**: an SCPH-5501 (NTSC) with a PicoStation and a PSXMemCard
  Gen2. One game has been played, Castlevania: Symphony of the Night: sessions of ten minutes and
  more, one achievement earned on the console, the balloon seen through the Link's test call
  (`/api/live/popup?title=...`), one change of area through a loading room. A second game,
  Resident Evil 3: Nemesis, was played with the Link following it and showed the test balloon on
  the TV (firmware 0.14.0). The other prepared games have not been opened. PAL is untested.
- **Patch again after updating.** Games prepared before 11 December 2026 carry an agent that held
  the game's interrupts back for two milliseconds a frame; Castlevania: Symphony of the Night never
  left its loading rooms with it. The agent now gives way to any interrupt the game has enabled.
- **The save manager is new.** Tried on a PSXMemCard Gen2 with test cards, through the Link with
  the console on, the card in use included (a save added and one deleted while the console had the
  card). Download the card first when it matters. It needs card firmware `1.5.2-link3` and Link firmware 0.13.0 or
  newer.
- **Softcore only.** The console cannot be held to hardcore rules from the outside.
- **PicoStation only.** A console that reads real discs cannot run a prepared game.
- **Kernel memory**: the agent borrows `0x8000C400`-`0x8000DF80`, which the games seen so far leave
  alone. A game that uses it would misbehave: unpatch it and open an issue.
- **The Link's page has no password** and HTTP is not encrypted: home network only. Wi-Fi is 2.4 GHz.
- **Networks with several access points.** After a restart on another access point of the same
  name, such a network took about three minutes to reach the Link again (measured here: 4 s on the
  same one, 189 s on the other). From 0.15.2 the Link goes back to the access point it was on, so
  it answers within seconds; the first start on a network, or the loss of that access point, can
  still cost those minutes. The board is not dead: wait, or look at `wifi` in `/api/status`.
- **Translations.** English and Portuguese are the author's. Spanish, French, German, Italian,
  Japanese and Chinese were made by machine and no native speaker has read them. Each sentence is
  one line of `docs/lang/<code>.json` (the page) or `firmware/web/lang/<code>.json` (the Link):
  corrections are welcome, and `tools/check_lang.py` and `tools/check_ui_lang.py` say if a file is
  still whole.

## The repository

| Folder | What |
|---|---|
| [`firmware/`](firmware/README.md) | the ESP32-S3 firmware (PlatformIO) |
| [`agent/`](agent/README.md) | the agent and the installer that run on the console (MIPS, bare metal) |
| `patcher/` | the tool that puts the installer into disc images, and takes it out |
| [`card/`](card/README.md) | the relay, as a patch on sd2psXtd, and its build |
| `docs/` | the project page, with what its installers hand out; the logo is in `docs/brand/`, for dark and for light backgrounds |
| `case/` | the case: `make_all.py` builds its three lids and the base in Blender and writes them to `docs/case/` |
| `tools/pixel_art.py` | draws the pixel art of the page and of the Link's interface, and the logo: the console, the icons, the frames, the pad's four symbols as a chain |
| `tools/` | `release.sh` fills `docs/` from the sources; `check_lang.py` and `check_ui_lang.py` check the translations of the page (`docs/lang/`) and of the Link (`firmware/web/lang/`) |

Everything the page hands out is built from here: `tools/release.sh` (PlatformIO and Docker).

**Releases.** Each version is a [release](https://github.com/99retro/ps1-link/releases) with its
files, built on GitHub from the tagged sources: a tag `vX.Y.Z` runs `.github/workflows/release.yml`,
which runs `tools/release.sh`, names the files with `tools/dist.py` and takes the release's text
from that version's part of [`CHANGELOG.md`](CHANGELOG.md). Every push runs the checks and the
builds of `.github/workflows/ci.yml`, among them the patcher on Linux, Windows and macOS
(`python3 patcher/test_patch.py` does the same on any computer).

## Credits and licence

- [sd2psXtd](https://github.com/sd2psXtd/firmware), the card firmware this adds one command to (GPL-3.0).
- [PicoStation](https://github.com/paulocode/picostation) and its forks, the drive emulator.
- [RetroAchievements](https://retroachievements.org) and [rcheevos](https://github.com/RetroAchievements/rcheevos) (MIT).
- [ps1-bare-metal](https://github.com/spicyjpeg/ps1-bare-metal) by spicyjpeg (MIT): the ELF to PS-X EXE converter.
- [PNGdec](https://github.com/bitbank2/PNGdec) (Apache-2.0) and the 5x7 font of Adafruit GFX (BSD), in the firmware.

PS1 Link is free software under the GPL-3.0. It is not affiliated with Sony, RetroAchievements,
sd2psXtd or the PicoStation project. PlayStation is a trademark of Sony Interactive Entertainment.
