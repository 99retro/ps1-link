# A case to print

![The three cases](../docs/case/render-all.webp)

A two-part case for the YD-ESP32-S3 board (the "N16R8" one, without pin headers), 32.7 by 69.1 by
10.5 mm. The lid slides in from the USB end on dovetail rails and snaps home: two flexible arms at
the front of the lid carry a tooth that drops into a notch in each rail. To open it, push the lid
towards the USB end. With the two cables plugged in it cannot slide out. No screws, no supports.

The board, every clearance, the rails and the latch are those of the
[SC64 Link case](https://github.com/99retro/sc64-link/tree/main/case), which was printed and fitted
on a Bambu Lab A1 in PLA (0.4 mm nozzle, 0.20 mm layers). What is new here is the face of the lid,
and **these three lids have not been printed yet**: they pass a slicer with no warning, and that is
all that is known.

| Lid | What is on it |
|---|---|
| `lid-card.stl` | a memory card: a label with the whole logo, the arrow of the way in, the grip |
| `lid-pad.stl` | the pad's four buttons where the pad has them, as four caps with their symbols |
| `lid-mark.stl` | the logo's chain of four symbols, alone |

![From above](../docs/case/render-top.webp)

The files are in [`docs/case/`](../docs/case/), which the
[project page](https://99retro.github.io/ps1-link/#case) hands out.

- **One colour:** `base.stl` and one lid, the lid with the logo up. About 40 minutes and 12 g. For
  a logo in a second colour without a multi-colour printer, print the lid alone and change filament
  where the logo starts (z 2.0 mm for `lid-card`, whose arrow then takes that colour too, and for
  `lid-mark`; z 3.0 mm for `lid-pad`).
- **Several colours:** `multicolour/<lid>/` has one file per colour in one frame (`base`, `lid`,
  `logo-tri`, `logo-cir`, `logo-crs`, `logo-sqr`, and `logo-ink` for the name): load them together
  and let the slicer assemble them. The four symbols and the case make five colours, six with the
  name in its own; a printer with four takes the name and the case in one colour, or two symbols
  in one.
- The rails have 0.1 mm of play per side. If the lid is tight, sand its long edges; if the click
  is too hard, sand the steep face of the two teeth.

## How they are made

```sh
Blender -b -P case/make_all.py      # Blender 4 or 5, nothing else
```

`build_case.py` is the case, with the measures and where each came from; `make_all.py` runs it
once per lid, writes the STL files and renders the pictures. The logo's blocks come from
`tools/pixel_art.py`, the same that draw it on the project page, so the three stay one logo. A
block is 0.78 mm on the lids with the chain and 0.8 mm on the caps.

The pad's symbols and the PlayStation name are Sony Interactive Entertainment's; this project is
not affiliated with Sony.
