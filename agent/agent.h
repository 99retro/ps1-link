// PS1 Link agent: a couple of kilobytes that stay in kernel memory while a game runs and, once per
// frame, tell the memory card (sd2psXtd link relay, MMCE command 2Ah) which watched bytes changed.
// Shared by the agent itself and by the loader that installs it.
#pragma once
#include <stdint.h>

// Kernel RAM the BIOS and games leave alone. Measured on an SCPH-5501 with a game running: zeros
// up to 0xC17F, something of the BIOS's at 0xC180-0xC1EA (an agent put at 0xC180 kept it from
// loading the game), and nothing known above. The agent spent days at 0xC400 without trouble, so
// that is where it starts; games keep their BIOS patches from 0xDF80 (psx-spx "BIOS RAM Map").
#define AGENT_BASE        0x8000C400u   // code: +0 COP0 breakpoint entry, +8 exception entry
#define AGENT_CODE_MAX    0xCA0u
#define AGENT_STATE       (AGENT_BASE + AGENT_CODE_MAX)   // 0x8000D0A0; agent_entry.s has it too
#define AGENT_STACK_TOP   (AGENT_STATE + 0x170u)          // the stack: 216 bytes above the state block
#define AGENT_TABLE       AGENT_STACK_TOP                 // 0x8000D210
#define AGENT_TABLE_BYTES (0x8000DF80u - AGENT_TABLE)     // 3440
// The picture shown when an achievement unlocks takes the end of the table: whoever sends the
// commands only sends a picture while the table leaves that part alone.
#define AGENT_POPUP_BYTES 0x278u
#define AGENT_POPUP       (AGENT_TABLE + AGENT_TABLE_BYTES - AGENT_POPUP_BYTES)

// The table is a run of entries, each a range of consecutive bytes to watch:
//   3 bytes  address of the first one (bits 0-20 in main RAM; bit 21 set = scratchpad, bits 0-9)
//   1 byte   bits 0-5 length - 1, bit 7 = report every byte even if unchanged
//   length   the value last reported for each byte
// A watched byte is known to the other side by its ordinal: how many watched bytes come before it.
#define ENTRY_SCRATCHPAD 0x00200000u
#define ENTRY_REPORT     0x80u
#define ENTRY_LENGTH     0x3Fu
#define RANGE_MAX        64u

// One exchange per frame. Up: seq, watched bytes (16 bit), then up to UP_RECORDS of {ordinal
// (16 bit), value}. COUNT_PARTIAL in the count says more bytes changed than fit: what the other
// side holds is then not yet the console's memory as of this frame. Down: 4-byte commands
// {op, address (24 bit)}.
#define UP_HEADER     3u
#define UP_RECORDS    12u
#define COUNT_PARTIAL 0x8000u
#define DOWN_MAX      16u
#define OP_RESET      2u     // forget every address
#define OP_RESYNC     3u     // report every value again
#define OP_RANGE      0x80u  // | (length - 1): watch that many bytes from the address
// A picture to show over the game for a while, one bit per pixel, rows of whole bytes, leftmost
// pixel in the top bit. It comes down as {OP_POPUP, bytes per row, rows, frames to stay / 8}, then
// its bytes three at a time, then {OP_POPUP_SHOW, bytes sent (16 bit)}: shown only if all arrived.
// With POPUP_ICON in the third byte of OP_POPUP an icon comes before the picture's bytes and is
// drawn over its left edge, one row down: sixteen colours of two bytes each, then 16 rows of 16
// pixels, four bits a pixel, the left one in the high bits. The picture has an even number of rows.
#define POPUP_ICON    0x80u
#define OP_POPUP      4u
#define OP_POPUP_DATA 5u
#define OP_POPUP_SHOW 6u
#define POPUP_HEAD_ROWS 9u   // the rows from the top drawn in the heading's colour
#define LINK_COMMAND  0x2Au
#define LINK_DONE     0x47u

// Frames that do not come from the agent start with a byte >= 0x80 (the agent's seq stays below).
// From the loader: this byte, 16 bytes of RetroAchievements hash, boot file name. 0x80 was the
// first agent (one address per table entry, 864 of them); this one announces itself with 0x81.
#define FRAME_GAME    0x83u    // 0x82 took 8 bytes down per frame; 0x81 had no popups and a table of 4224 bytes

typedef struct {
    uint32_t original;    // 0x00 the BIOS exception handler we chain to
    uint32_t entry;       // 0x04 first instruction of the game: where the hook gets installed
    uint16_t count;       // 0x08 watched bytes
    uint16_t used;        // 0x0A bytes of table in use
    uint8_t  seq;         // 0x0C
    uint8_t  stage;       // 0x0D 0 = waiting for the BIOS to reach the shell, 1 = waiting for the game
    uint16_t port;        // 0x0E JOY_CTRL port bit: 0x0000 or 0x2000
    uint32_t saved[21];   // 0x10 registers of whoever we interrupted
    uint32_t done;        // 0x64 (no longer counted: the code had no room left; seq tells)
    uint32_t failed;      // 0x68 (no longer counted: the code had no room left)
    uint32_t busy;        // 0x6C (no longer counted)
    uint16_t at_entry;    // 0x70 where the next scan starts: table offset of an entry,
    uint16_t at_ordinal;  // 0x72 the ordinal of its first byte,
    uint8_t  at_byte;     // 0x74 and the byte inside it
    uint8_t  popup[3];    // 0x75 the picture, as OP_POPUP gave it: bytes per row, rows, frames to stay / 8
    uint16_t popup_frames;// 0x78 frames it still has to stay: 0 = nothing on screen
    uint16_t popup_at;    // 0x7A bytes of it received
    uint32_t popup_where; // 0x7C where the last frame put it in the frame buffer (y << 16 | x), 0 = it did not
    uint16_t popup_offset;// 0x80 the next row of it to send: where its bits start,
    uint8_t  popup_line;  // 0x82 and which row it is
} AgentState;

#define AGENT ((AgentState *)AGENT_STATE)

// Puts the agent on the exception vector. Only a stock vector is replaced: "lui k0; addiu/ori k0;
// jr k0; nop". Anything else means a BIOS we do not know, and the game runs without us.
// 1 = hooked now, 2 = it already was, 0 = left alone. The caller flushes the instruction cache.
static inline int agent_hook(void) {
    uint32_t *vector = (uint32_t *)0x80000080;
    uint32_t high = vector[0], low = vector[1];
    if ((high >> 16) != 0x3C1A || vector[2] != 0x03400008) return 0;
    uint32_t target;
    if ((low >> 16) == 0x275A) target = (high << 16) + (uint32_t)(int16_t)low;
    else if ((low >> 16) == 0x375A) target = (high << 16) | (low & 0xFFFF);
    else return 0;
    if (target == AGENT_BASE + 8) return 2;
    AGENT->original = target;
    vector[0] = 0x3C1A0000 | (AGENT_BASE >> 16);          // lui  k0, 0x8000
    vector[1] = 0x375A0000 | ((AGENT_BASE + 8) & 0xFFFF); // ori  k0, k0, lo
    return 1;
}

// The installer that rides inside a game's disc image (stub.c). link/patch.py finds this block in
// the built stub by its magic and fills it in for each game.
#define STUB_BASE  0x801F8000u         // far above any game's code, far below the boot stack
#define STUB_MAGIC "PS1LINK-STUB-V1\0"
typedef struct {
    char     magic[16];
    uint8_t  hash[16];                 // RetroAchievements hash of the game's real boot file
    char     name[40];                 // that file's name as RetroAchievements writes it
    char     game[40];                 // what to boot: "cdrom:\\PS1GAME.EXE;1"
    uint32_t stack;                    // STACK of the disc's SYSTEM.CNF
    uint32_t entry;                    // the game's first instruction (PS-X EXE initial_pc)
    uint32_t flags;                    // STUB_MARKS, STUB_BARE
} StubParams;
#define STUB_MARKS 1u                  // paint a square on the BIOS's screen at each step (patch.py --marks)
#define STUB_BARE  2u                  // start the game and nothing else: no agent, no word to the Link (to tell the two apart when a game misbehaves)
