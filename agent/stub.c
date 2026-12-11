// PS1 Link installer that rides inside a game's disc image. link/patch.py points the directory
// record of the disc's boot file at this program and adds the real one back under another name, so
// the BIOS boots this instead: it tells the ESP32 which game it is through the memory card's link
// relay, leaves the agent on the exception vector and has the BIOS load the game. No other disc, no
// lid: the game is started from the PicoStation's list as always. Without a card that speaks the
// relay, or on a BIOS whose vector we do not know, it only loads the game.
#include "agent.h"
#include "sio.h"

extern const uint8_t agentImage[];
void biosFlushCache(void);
// What the BIOS keeps of a PS-X EXE's header (psx-spx "BIOS File Execute and Flush Cache").
typedef struct {
    uint32_t pc, gp, text, text_size, data, data_size, bss, bss_size, stack, stack_size, saved[5];
} Executable;
int  biosLoad(const char *name, Executable *header);
int  biosExec(Executable *header, int argc, char **argv);
void enterCriticalSection(void);
void exitCriticalSection(void);

#define GP0 (*(volatile uint32_t *)0x1F801810)
#define GP1 (*(volatile uint32_t *)0x1F801814)   // read: the GPU's status

// A coloured square on the BIOS's screen (the one with the PlayStation logo), so that a game that
// does not start tells how far this got: from the left, blue for "the installer is running",
// yellow for "the agent is in place", green for "the BIOS was asked to read the game", white for
// "it read it, the game is being started", and a red one for each time the BIOS could not read it.
// The game wipes them when it sets up its own screen. Only the red ones are always painted; the
// rest is for images patched with --marks, to find out where a boot stops.
enum { BLUE = 0xFF0000, YELLOW = 0x00FFFF, GREEN = 0x00FF00, WHITE = 0xFFFFFF, RED = 0x0000FF };
static void mark(unsigned place, uint32_t colour) {
    for (int turns = 100000; turns && !(GP1 & 0x04000000u); turns--) {}   // between commands
    GP0 = 0x02000000u | colour;                            // fill a rectangle: colour, where, how big
    GP0 = (48u << 16) | (48u + (place << 5) + (place << 4));
    GP0 = (32u << 16) | 32u;
}

#define step(place, colour) do { if (params->flags & STUB_MARKS) mark(place, colour); } while (0)

// Filled in per game by link/patch.py.
__attribute__((section(".data.params"), used))
const volatile StubParams stubParams = { STUB_MAGIC, {0}, "", "cdrom:\\PS1GAME.EXE;1", 0x801FFFF0, 0, 0 };

// One exchange with the link relay: sends length bytes up, takes nothing. 1 when the card finished it.
static int relay(uint16_t port, const volatile uint8_t *data, unsigned length) {
    uint16_t control = CTRL_TX_ENABLE | CTRL_SELECT | CTRL_ACK_IRQ | port;
    int ok = 0;
    JOY_CTRL = control | CTRL_ACKNOWLEDGE;
    for (int drain = 8; drain && (JOY_STAT & STAT_RX_READY); drain--) (void)JOY_DATA;
    for (volatile int settle = 4 * SELECT_SETTLE; settle; settle--) {}
    do {
        if (exchange(0x81, control, 0) < 0) break;
        if (exchange(LINK_COMMAND, control, 0) < 0) break;
        if (exchange(0, control, 0) < 0) break;               // nothing down: that direction is the agent's
        if (exchange((uint8_t)length, control, 0) < 0) break;
        if (exchange(0, control, 0) != 0) break;
        unsigned at;
        for (at = 0; at < length; at++)
            if (exchange(data[at], control, 0) < 0) break;
        if (at < length) break;
        ok = exchange(0, control, 1) == (int)LINK_DONE;
    } while (0);
    JOY_CTRL = 0;
    for (volatile int settle = 4 * SELECT_SETTLE; settle; settle--) {}
    return ok;
}

void stub_main(void) {
    const volatile StubParams *params = &stubParams;
    step(0, BLUE);
    enterCriticalSection();
    // The game restarting itself comes through here again: the agent is already in place then,
    // with its table, and must be left as it is.
    uint32_t *vector = (uint32_t *)0x80000080;
    int ours = vector[1] == (0x375A0000 | ((AGENT_BASE + 8) & 0xFFFF)) && vector[0] == (0x3C1A0000 | (AGENT_BASE >> 16));
    if (!ours && !(params->flags & STUB_BARE)) {
        JOY_CTRL = 0x0040;                                    // reset the port: nobody has set it up yet
        JOY_MODE = 0x000D;
        JOY_BAUD = 0x0088;
        int port = -1;
        for (int attempt = 0; attempt < 6 && port < 0; attempt++)
            if (relay((attempt & 1) ? 0x2000 : 0, 0, 0)) port = attempt & 1;
        if (port >= 0) {
            uint8_t frame[1 + 16 + sizeof(params->name)];
            unsigned length = 17;
            frame[0] = FRAME_GAME;
            for (unsigned i = 0; i < 16; i++) frame[1 + i] = params->hash[i];
            for (unsigned i = 0; i < sizeof(params->name) - 1 && params->name[i]; i++) frame[length++] = (uint8_t)params->name[i];
            for (int attempt = 0; attempt < 5 && !relay(port ? 0x2000 : 0, frame, length); attempt++) {}

            uint8_t *agent = (uint8_t *)AGENT_BASE;
            for (unsigned i = 0; i < AGENT_CODE_MAX; i++) agent[i] = agentImage[i];
            uint8_t *state = (uint8_t *)AGENT_STATE;
            for (unsigned i = 0; i < sizeof(AgentState); i++) state[i] = 0;
            AGENT->port = port ? 0x2000 : 0;
            AGENT->entry = params->entry;
            AGENT->stage = 1;
            // Hook at the game's first instruction, not here: biosLoadExec jumps straight to the game
            // and its own startup would overwrite a vector we set now. A COP0 execution breakpoint at
            // the entry lets the agent install itself then (agent_entry.s, stage 1).
            uint32_t *brk = (uint32_t *)0x80000040;
            brk[0] = 0x3C1A0000 | (AGENT_BASE >> 16);          // lui  k0, hi
            brk[1] = 0x375A0000 | (AGENT_BASE & 0xFFFF);       // ori  k0, k0, lo
            brk[2] = 0x03400008;                               // jr   k0
            brk[3] = 0x00000000;
            __asm__ volatile(
                "mtc0 %0, $3\n"        // BPC = entry
                "li   $t0, -1\n"
                "mtc0 $t0, $11\n"      // BPCM = all ones
                "lui  $t0, 0xe180\n"
                "mtc0 $t0, $7\n"       // DCIC = TR|UD|KD|PCE|DE
                "nop\n" : : "r"(params->entry) : "$t0");
            step(1, YELLOW);
        }
        I_STAT = ~0x80u;                                      // the card's acknowledges are not the game's
    }
    biosFlushCache();
    exitCriticalSection();
    // Read and start the game in two steps, as the BIOS itself does for a boot file (LoadExec would
    // do both, but says nothing in between and has oddities of its own). The BIOS gives up on a
    // read that takes too long, which a drive emulator on a slow card can cause now and then: ask
    // again instead of stopping at the first refusal.
    static Executable game = {1};
    for (unsigned tries = 0;; tries++) {
        step(2, GREEN);
        if (biosLoad((const char *)params->game, &game)) {
            step(3, WHITE);
            game.stack = params->stack;
            game.stack_size = 0;
            // The BIOS starts a boot file with interrupts off, and games count on that while they
            // set up their pads and callbacks: one arriving in the middle of it crashes them.
            enterCriticalSection();
            biosExec(&game, 1, 0);
            exitCriticalSection();                            // it came back: reading again needs them
        }
        mark(4 + (tries & 7), RED);
        for (volatile int wait = 2000000; wait; wait--) {}    // about half a second
    }
}
