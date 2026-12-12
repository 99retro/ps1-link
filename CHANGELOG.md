# Changelog

What changed in each version that was handed out, newest first. The version is the Link's
firmware's; each entry also says which card firmware and which agent go with it. Everything here is
experimental: each entry ends with what was and was not tried on hardware.

Releases, with the files built from the tagged sources:
https://github.com/99retro/ps1-link/releases

## 0.16.0 - 2026-12-12

### What is new

- **A logo.** The pad's four symbols as one chain, in blocks, with the name under it. The README
  shows it for a dark or a light background; the project page and the Link's page carry it at the
  top. The files are in `docs/brand/`.
- **A case to print.** The SC64 Link case (same board, same rails and latch) with three lids: a
  memory card with the whole logo, the pad's four buttons, and the chain alone. The files are on
  the project page and in this release (`ps1-link-case.zip`); `case/` builds them with Blender.
- **Releases.** From this version on, a tag builds everything from source on GitHub and attaches
  it to a release.

### With it

- Card firmware `1.5.2-link3` and the agent of 11 December 2026, both unchanged.

### Tried and not tried

- The Link's page with the logo ran on a board. The three lids pass a slicer and have not been
  printed.

## 0.15.2 - 2026-12-11

### What is new

- **The Link's page is laid out like the project page**: the same stylesheet, tabs, a first screen
  with a TV that shows the last unlock as the balloon and a console whose light follows the real
  one, and each screen's actions at the bottom with the pad's buttons.
- `/api/status` says which access point and channel the Link is on (`wifi.bssid`, `wifi.channel`).

### Fixed

- **Choosing another card folder only changed the channel.** sd2psXtd keeps one pending change, so
  "set card N channel M" in one line dropped the card. The Link now sends the folder, waits for the
  card to say it is there, then sends the channel.
- **The Link looked dead after a restart on a network with several access points.** It had joined
  another access point and the network took about three minutes to reach it. It now goes back to
  the one it was on, and answers in seconds.
- The Windows launcher of the patcher ran the tool twice when a game was left as it was.

### With it

- Card firmware `1.5.2-link3` and the agent of 11 December 2026, both unchanged.

### Tried and not tried

- On a PSXMemCard Gen2 in an SCPH-5501: switching card folders, and a save added to and deleted
  from the card in use with the console on. Five updates over Wi-Fi in a row came back in 4 to 5 s.

## 0.14.0 - 2026-12-11

### What is new

- **Saves from the browser.** The Link's page lists the saves of a card with their icons; download
  one or the whole card, upload a save (`.mcs`) or a card, delete. The card keeps what it had as a
  copy on the microSD, and nothing changes while a game runs. Needs the card firmware below.
- **Eight languages** on the project page and on the Link: English, Portuguese, Spanish, French,
  German, Italian, Japanese, Chinese. The balloon's headline follows the choice.
- **Pixel art.** The project page and the Link's page redrawn in the console's grey, a TV's black
  and the pad's four colours, with the art drawn by `tools/pixel_art.py`.

### With it

- **Card firmware `1.5.2-link3`**: the console commands of the save manager (`get`, `put`, `stage`,
  `adopt`, `retire`). Flash the card again to use the saves screen.
- The agent of 11 December 2026, unchanged.

### Tried and not tried

- The save commands ran on a PSXMemCard Gen2 from a computer and through the Link. The card files
  of the other four boards build and have never run.

## 0.11.0 - 2026-12-11

### What is new

- The Link's page and the balloon's headline in English as well as Portuguese.
- The web installer also works through the board's `USB` socket, with `BOOT` held.

### Fixed

- **A game could stop for good at a loading screen** (Castlevania: Symphony of the Night never left
  its loading rooms). The agent held the game's interrupts back for two milliseconds a frame; it
  now gives way to any interrupt the game has enabled. **Patch your games again.**

### With it

- The patcher gains `--bare`: the installer without the agent, to tell the image from the agent
  when a game misbehaves.
- Card firmware `1.5.2-link2`, unchanged.

## 0.10.6 - 2026-12-10

### What is new

- **The balloon reaches the TV in about 0.7 s** instead of several seconds: the Link sends it to
  the card in batches of 120 bytes, and fetches the badges when the game starts.

### With it

- **Card firmware `1.5.2-link2`**: room for several console lines at once. With an older card the
  Link falls back to batches of 48 bytes.

## 0.10.1 - 2026-12-10

The first version handed out.

- Achievements while you play on a real PlayStation, softcore, checked by rcheevos on the Link.
- The balloon on the TV: the badge, the points and the name, drawn two rows a frame.
- The history of sessions, with where a game stopped when it did not work.
- The Link's page: what is being played, every PlayStation achievement list, the card's folders and
  channels. MQTT with Home Assistant discovery.
- The patcher that prepares the games, the card firmware `1.5.2-link1` with the relay, the web
  installer on the project page.
