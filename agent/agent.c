// PS1 Link agent, the part that runs once per frame. Everything here must stay free of calls
// into the game or the BIOS: it runs inside the game's vertical blank interrupt, on its own stack.
#include "agent.h"

// The game's interrupts come first. All of this runs with interrupts off, about two milliseconds of
// it talking to the card, and a game that is loading counts on hearing of things in the order they
// happen. Seen on the console: Castlevania: Symphony of the Night never left its loading rooms. It
// sends each sector of a sound bank to the sound chip and, when the next sector arrives, wants that
// transfer already known to be over; held back together, the two interrupts are served disc first,
// the game calls it a DMA error, starts the disc again and tries for ever.
// So an exchange is not begun while any interrupt the game has enabled is waiting, and one in
// progress is dropped between bytes the moment one arrives (the card takes nothing from an exchange
// that is not clocked to its end, and the same report goes again next frame). Any but two: the
// vertical blank, which is what brought us here, and the controller port's, which is our own bytes
// being acknowledged.
#define OTHERS 0x077Eu                   // every interrupt but the vertical blank (bit 0) and the controller port (bit 7)
#define YIELD (I_STAT & I_MASK & OTHERS)
#include "sio.h"

#define TABLE ((uint8_t *)AGENT_TABLE)
#define POPUP ((uint8_t *)AGENT_POPUP)

#define GP0      (*(volatile uint32_t *)0x1F801810)
#define GP1      (*(volatile uint32_t *)0x1F801814)   // read: the GPU's status
#define D2_CHCR  (*(volatile uint32_t *)0x1F8010A8)   // the DMA channel games send their display lists on

#define STAT_WIDE     0x00040000u   // 512 or 640 pixels across (unless STAT_368)
#define STAT_368      0x00010000u
#define STAT_480      0x00080000u   // 480 lines, when interlaced
#define STAT_INTERLACE 0x00400000u
#define STAT_24BIT    0x00200000u   // a movie is on screen
#define STAT_IDLE     0x04000000u   // between commands
#define STAT_READING  0x08000000u   // the game is reading the frame buffer back
#define STAT_EMPTY    0x10000000u   // room for a burst of words

#define PAPER 0x2862u               // 15-bit colours, red in the low bits: navy,
#define GOLD  0x1F5Fu               // the heading,
#define WHITE 0x7FFFu               // the achievement's name

// Two pixels on their way to the frame buffer, which takes them two to a word; where the screen's
// pixels are half as wide each one goes twice.
static void send(uint32_t word) {
    // The GPU takes sixteen words at a go: wait for it to be through the last ones.
    for (int turns = 1000; turns && !(GP1 & STAT_EMPTY); turns--) {}
    GP0 = word;
}

static void pair(unsigned wide, uint32_t left, uint32_t right) {
    if (wide) {
        send(left | (left << 16));
        send(right | (right << 16));
    } else {
        send(left | (right << 16));
    }
}

// The picture of an unlocked achievement, kept over the game while it lasts. It goes into the
// buffer the game has just finished drawing (the one about to be shown), near the top and centred,
// and only when the GPU is doing nothing: a frame in which the game is still sending its display
// list, reading the frame buffer or playing a movie goes without.
// All of this runs with interrupts off, and a game reading its disc cannot wait long for them:
// sending the whole picture took milliseconds and a game froze. So each frame the GPU copies the
// picture from where the frame before left it (the buffer on screen now, which the game leaves
// alone) and only two of its rows are sent, going round and round: it unrolls over nine frames
// and whatever gets damaged is repainted within nine more.
// ponytail: a game with a single buffer that it redraws every frame shows only those two rows at
// a time; send more of them per frame for such games if they matter.
// ponytail: games that draw with the mask test on can keep the picture off some pixels; rare.
static void popup(AgentState *state) {
    unsigned frames = state->popup_frames;
    if (!frames) return;
    state->popup_frames = (uint16_t)(frames - 1);
    uint32_t before = state->popup_where;
    state->popup_where = 0;
    uint32_t stat = GP1;
    if ((stat & (STAT_IDLE | STAT_READING | STAT_24BIT)) != STAT_IDLE || (D2_CHCR & 0x01000000u)) return;
    GP1 = 0x10000003;                   // where the game draws: top left,
    uint32_t corner = GP0;
    GP1 = 0x10000004;                   // and bottom right
    uint32_t far = GP0;
    unsigned left = corner & 0x3FF, top = (corner >> 10) & 0x1FF;
    unsigned width = (far & 0x3FF) + 1 - left, height = ((far >> 10) & 0x1FF) + 1 - top;
    unsigned wide = (stat & STAT_WIDE) && !(stat & STAT_368);                       // pixels half as wide: each one twice
    unsigned tall = (stat & (STAT_480 | STAT_INTERLACE)) == (STAT_480 | STAT_INTERLACE);   // and half as high
    unsigned across = state->popup[0], rows = state->popup[1];
    unsigned w = across << (3 + wide), h = rows << tall;
    // Not a screen we know, or one too small (the subtractions wrap around then).
    if (width - w - 16 > 1024 || height - h - 32 > 512) return;
    uint32_t where = ((top + (12u << tall)) << 16) | (left + ((width - w) >> 1)), size = (h << 16) | w;
    state->popup_where = where;
    // (After a change of screen mode this copies a frame of the wrong shape; the rows repaint it.)
    if (before && before != where) {
        GP0 = 0x80000000;               // copy inside the frame buffer: from, to, how big
        GP0 = before;
        GP0 = where;
        GP0 = size;
    }
    // Two rows of it (an even number of rows, so the pair never wraps), from the bytes sent down:
    // the icon's colours and pixels first when there is one, then the rows of one bit per pixel.
    const uint8_t *icon = (state->popup[2] & POPUP_ICON) ? POPUP : 0;
    unsigned line = state->popup_line, offset = state->popup_offset;
    GP0 = 0xA0000000;                   // copy to the frame buffer: where, how big, then the pixels
    GP0 = where + ((line << tall) << 16);
    GP0 = (0x20000u << tall) | w;
    for (unsigned pass = 0; pass < 2; pass++) {
        const uint8_t *row = POPUP + (icon ? 32 + 128 : 0) + offset;
        uint32_t ink = line < POPUP_HEAD_ROWS ? GOLD : WHITE;
        for (unsigned again = 0; again <= tall; again++)
            for (unsigned at = 0; at < across; at++) {
                if (icon && line - 1 < 16 && at < 2) {             // the icon: 16 pixels from the left, a row down
                    const uint8_t *from = icon + 32 + ((line - 1) << 3) + (at << 2);
                    for (unsigned k = 0; k < 4; k++) {
                        const uint8_t *first = icon + ((from[k] >> 3) & 0x1E), *second = icon + ((from[k] << 1) & 0x1E);
                        pair(wide, first[0] | (first[1] << 8), second[0] | (second[1] << 8));
                    }
                } else {
                    for (unsigned bits = row[at], mask = 0x80; mask; mask >>= 2)
                        pair(wide, (bits & mask) ? ink : PAPER, (bits & (mask >> 1)) ? ink : PAPER);
                }
            }
        offset += across;
        if (++line >= rows) line = offset = 0;
    }
    state->popup_line = (uint8_t)line;
    state->popup_offset = (uint16_t)offset;
}

void agent_frame(void) {
    AgentState *state = AGENT;
    popup(state);
    uint16_t before = JOY_CTRL, before_mode = JOY_MODE, before_baud = JOY_BAUD;
    // Skip when the game is mid pad/card transfer, or when a SIO interrupt is already pending: the
    // BIOS pad driver finished a byte and has not run its handler yet, and clearing that interrupt
    // below would make the game's controller read hang forever.
    if ((before & CTRL_SELECT) || (I_STAT & 0x80u) || YIELD) return;

    // What changed since the last report, starting at the byte where the previous scan stopped and
    // going once around the table.
    uint8_t up[UP_HEADER + 3 * UP_RECORDS], down[DOWN_MAX];
    uint16_t shadow[UP_RECORDS], reported[UP_RECORDS];   // table offsets: values to keep, flags to clear
    unsigned count = state->count, used = state->used, records = 0, flags = 0, left = count;
    unsigned entry = state->at_entry, ordinal = state->at_ordinal, byte = state->at_byte;
    while (left && records < UP_RECORDS) {
        uint8_t *header = TABLE + entry;
        unsigned length = (header[3] & ENTRY_LENGTH) + 1;
        uint32_t address = header[0] | (header[1] << 8) | ((uint32_t)header[2] << 16);
        const volatile uint8_t *memory = (address & ENTRY_SCRATCHPAD)
            ? (const volatile uint8_t *)(0x1F800000u | (address & 0x3FF))
            : (const volatile uint8_t *)(0x80000000u | (address & 0x1FFFFF));
        for (; byte < length && left && records < UP_RECORDS; byte++, left--) {
            uint8_t value = memory[byte];
            if ((header[3] & ENTRY_REPORT) || value != header[4 + byte]) {
                uint8_t *record = &up[UP_HEADER + 3 * records];
                record[0] = (uint8_t)(ordinal + byte);
                record[1] = (uint8_t)((ordinal + byte) >> 8);
                record[2] = value;
                shadow[records++] = (uint16_t)(entry + 4 + byte);
            }
        }
        if (byte < length) break;          // no room for more, or back where the scan began
        if (header[3] & ENTRY_REPORT) reported[flags++] = (uint16_t)(entry + 3);
        ordinal += length;
        entry += 4 + length;
        byte = 0;
        if (entry >= used) entry = ordinal = 0;
    }
    unsigned up_length = UP_HEADER + 3 * records;
    up[0] = state->seq;
    up[1] = (uint8_t)count;
    up[2] = (uint8_t)(count >> 8) | (left ? COUNT_PARTIAL >> 8 : 0);   // stopped early: more to report

    uint16_t control = CTRL_TX_ENABLE | CTRL_SELECT | CTRL_ACK_IRQ | state->port;
    JOY_MODE = 0x000D;                   // 8 bits, no parity: what every pad and card uses
    JOY_BAUD = 0x0088;                   // 250 kHz
    JOY_CTRL = control | CTRL_ACKNOWLEDGE;
    for (int drain = 8; drain && (JOY_STAT & STAT_RX_READY); drain--) (void)JOY_DATA;
    for (volatile int settle = SELECT_SETTLE; settle; settle--) {}

    int ok = 0, down_length = 0;
    do {
        if (exchange(0x81, control, 0) < 0) break;
        if (exchange(LINK_COMMAND, control, 0) < 0) break;
        if (exchange(DOWN_MAX, control, 0) < 0) break;
        if (exchange((uint8_t)up_length, control, 0) < 0) break;
        down_length = exchange(0x00, control, 0);
        if (down_length < 0 || down_length > (int)DOWN_MAX) break;
        unsigned length = up_length > (unsigned)down_length ? up_length : (unsigned)down_length, at;
        for (at = 0; at < length; at++) {
            int in = exchange(at < up_length ? up[at] : 0, control, 0);
            if (in < 0) break;
            if (at < (unsigned)down_length) down[at] = (uint8_t)in;
        }
        if (at < length) break;
        ok = exchange(0x00, control, 1) == (int)LINK_DONE;
    } while (0);

    JOY_CTRL = 0;                        // release the port
    JOY_CTRL = before;
    JOY_MODE = before_mode;              // leave the bus exactly as the game's pad driver set it
    JOY_BAUD = before_baud;
    I_STAT = ~0x80u;                     // ack only our own SIO interrupts (we skipped if one was pending)

    if (!ok) return;
    state->seq = (state->seq + 1) & 0x7F;
    state->at_entry = (uint16_t)entry;
    state->at_ordinal = (uint16_t)ordinal;
    state->at_byte = (uint8_t)byte;
    for (unsigned at = 0; at < records; at++) TABLE[shadow[at]] = up[UP_HEADER + 3 * at + 2];
    for (unsigned at = 0; at < flags; at++) TABLE[reported[at]] &= (uint8_t)~ENTRY_REPORT;
    for (int at = 0; at + 4 <= down_length; at += 4) {
        unsigned op = down[at];
        if (op & OP_RANGE) {
            unsigned length = (op & ENTRY_LENGTH) + 1;
            if (used + 4 + length <= AGENT_TABLE_BYTES) {
                uint8_t *header = TABLE + used;
                header[0] = down[at + 1];
                header[1] = down[at + 2];
                header[2] = down[at + 3] & 0x3F;
                header[3] = (uint8_t)(ENTRY_REPORT | (length - 1));
                used += 4 + length;
                count += length;
            }
            continue;
        }
        // A picture: its three bytes go to its description or, for data, to where the last ones ended.
        uint8_t *into = 0;
        if (op == OP_POPUP) {                    // a new one: whatever is on screen goes
            state->popup_frames = state->popup_at = 0;
            state->popup_offset = 0;
            state->popup_line = 0;
            into = state->popup;
        } else if (op == OP_POPUP_DATA) {
            unsigned to = state->popup_at;
            state->popup_at = (uint16_t)(to + 3);
            if (to + 3 > AGENT_POPUP_BYTES) continue;
            into = POPUP + to;
        } else if (op == OP_POPUP_SHOW) {        // only when every byte of it arrived
            if (state->popup_at == (down[at + 1] | ((unsigned)down[at + 2] << 8)))
                state->popup_frames = (uint16_t)((state->popup[2] & ~POPUP_ICON) << 3);
            continue;
        }
        if (into) {
            into[0] = down[at + 1];
            into[1] = down[at + 2];
            into[2] = down[at + 3];
            continue;
        }
        if (op == OP_RESET) {
            count = used = 0;
        } else if (op == OP_RESYNC) {
            for (unsigned at_entry = 0; at_entry < used; at_entry += 4 + (TABLE[at_entry + 3] & ENTRY_LENGTH) + 1)
                TABLE[at_entry + 3] |= ENTRY_REPORT;
        } else {
            continue;
        }
        // Both start a fresh pass: a flag means "report all of this entry", which a scan resumed
        // in the middle of one would cut short.
        state->at_entry = state->at_ordinal = 0;
        state->at_byte = 0;
    }
    state->count = (uint16_t)count;
    state->used = (uint16_t)used;
}

// Called at the game's first instruction.
void agent_install(void) {
    agent_hook();
}
