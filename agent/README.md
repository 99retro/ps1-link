# The agent and its installer

What runs on the PlayStation. Two pieces, both built by `./build.sh` (or `./build.sh docker`):

- **The agent** (`agent.c`, `agent_entry.s`, 3232 bytes): lives in the kernel's memory at
  `0x8000C400`, hooked on the exception vector. Once per frame, in the vertical blank, it sends the
  bytes that changed in the memory ranges it was told to watch, takes up to 16 bytes of orders
  back, and draws the unlock balloon when there is one. The layout and the protocol are in
  `agent.h`.
- **The installer** (`stub.c`, `stub_entry.s`, 8192 bytes, a PS-X EXE at `0x801F8000` with the agent
  inside): what a patched disc boots. It finds the card with the relay, tells the Link which game
  this is, copies the agent into place, arms a breakpoint at the game's entry and has the BIOS load
  the game (`PS1GAME.EXE`, the name the patcher gave the real boot file).

The build output is `patcher/ps1link-stub.psexe`, which `patcher/patch.py` writes into disc images.

Rules the build enforces, because the agent runs inside someone else's interrupt: no data sections
(the copy is only code), no multiply or divide (the game's HI/LO are not saved), stack frames of
200 bytes at most, 3232 bytes of code at most.

`tools/convertExecutable.py` is from [ps1-bare-metal](https://github.com/spicyjpeg/ps1-bare-metal)
by spicyjpeg (MIT).
