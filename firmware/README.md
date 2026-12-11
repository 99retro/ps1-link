# The Link's firmware (ESP32-S3)

The board is the USB host of the memory card. It reads the relay's lines from the card's USB serial
console, keeps a mirror of the memory the game's achievements read, runs
[rcheevos](https://github.com/RetroAchievements/rcheevos) on it, sends unlocks to RetroAchievements
and the balloon back to the console, and serves the web interface, `/api` and MQTT.

```sh
pio run -e ps1link                 # build (scripts/ fetch rcheevos and pack web/index.html into src/ui.h)
pio run -e ps1link -t upload       # flash by cable, on the board's COM socket
pio run -e ota -t upload           # or over Wi-Fi, once it is at ps1link.local
python3 tools/dev_server.py 8765   # the web interface with a made-up API, at http://localhost:8765
```

Checks that run on a computer:

```sh
c++ -std=c++17 -Isrc test/test_link_core.cpp -o /tmp/l && /tmp/l     # the agent's protocol, with losses
c++ -std=c++17 -Isrc test/test_card_text.cpp -o /tmp/c && /tmp/c
c++ -std=c++17 -Isrc test/test_cdc_find.cpp  -o /tmp/d && /tmp/d
node test/test_mc.js                                                # the memory card format, as the page's save manager handles it
```

| File | What it holds |
|---|---|
| `src/main.cpp` | USB host for the card, Wi-Fi, web server, MQTT and Home Assistant discovery |
| `src/link_core.h` | the protocol with the agent: mirror, table of watched ranges, balloon picture and icon |
| `src/live.cpp` | rcheevos (`rc_client`), unlocks, balloons, badge icons, the history of sessions |
| `src/ra.cpp` | the RetroAchievements account and the achievement lists shown on the page |
| `web/index.html` | the web interface, one file, written in Portuguese. Its stylesheet between the `kit` marks is the project page's, word for word (`tools/pixel_art.py --check` holds the two together, and draws the frames and icons) |
| `web/*.woff2` | its two pixel fonts, Jersey 15 and VT323 (SIL Open Font License); `scripts/ui_page.py` puts them into the page |
| `web/lang/*.json` | each of its texts in seven more languages; `scripts/ui_page.py` puts them into the page when it is packed |

Board: ESP32-S3 with 16 MB of flash and 8 MB of octal PSRAM (N16R8). The partition table is the
one SC64 Link uses, so either firmware can replace the other on the same board.

**The USB-OTG jumper stays open.** The console powers the card; the board must not put 5 V on that
cable.

The API, briefly: `GET /api/status`, `/api/live`, `/api/history`, `/api/cards`;
`GET /api/live/popup?title=Hello` shows a balloon without an unlock, to see it on the TV.

Saves (needs card firmware `1.5.2-link3`; refused while a game runs): `GET /api/save/read?path=Card1/Card1-1.mcd&off=0&n=2048`
answers the bytes; `POST /api/save/write` (`path`, `off`, `data` in hex) fills a new image, which
`POST /api/save/stage` starts as a copy of the card; `POST /api/save/adopt` puts it in place and `POST /api/save/retire` removes a card. The card keeps
what was there as `.bak` on the microSD. The page reads and rewrites the image itself.
