// The ESP32's half of the PS1 Link protocol, free of hardware so it can be tested on a computer.
//
// A small agent in the PlayStation's kernel memory (picostation-menu/link/agent.c) keeps a table of
// addresses and, once per video frame, exchanges a few bytes with the memory card (sd2psXtd fork,
// MMCE command 2Ah), which passes them on over USB:
//
//   up, every frame:   seq (0..127), bytes it watches (16 bit; top bit: more bytes changed than
//                      fit), then up to 12 records {which watched byte (16 bit), value} for the
//                      ones that changed
//   down, 4 bytes each: {0x80 | (n - 1), address (24 bit)} watch n more bytes from there;
//                      {2,0,0,0} forget the table; {3,0,0,0} report every value again;
//                      {4, bytes per row, rows, frames / 8 (| 0x80: an icon comes first)}, {5, three
//                      bytes}..., {6, bytes (16 bit)} a picture to show over the game: the popup of
//                      an unlocked achievement
//
// Frames whose first byte is 0x80 or more come from the loader instead: the game about to start.
// 0x83 is the agent described here, which takes 16 bytes down per frame. 0x82 took 8; 0x81 was the
// one before popups, with a larger table; 0x80 the first one, which took one address per command
// ({1, address}) and held 864 of them. Discs made with any of them still work.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "font5x7.h"

namespace ps1link {

// What fits in the agent's corner of kernel memory, in bytes of its table: each run of consecutive
// addresses costs 4 plus one per byte (first agent: 4 per byte, in 3456).
const unsigned TABLE_BYTES = 3440, RANGE_MAX = 64, TABLE_BYTES_V2 = 4096, TABLE_BYTES_V1 = 3456;
const unsigned IN_FLIGHT_MAX = 96;    // watched bytes on their way: at most 96 commands, 384 of the card's 1024 bytes
const unsigned BATCH_BYTES = 24;      // one "link <hex>" line stays inside one USB packet
const uint32_t STALL_MS = 2000;
const uint32_t RAM_END = 0x200000, SCRATCHPAD_END = 0x200400;   // RetroAchievements' PlayStation map
const uint8_t OP_WATCH_V1 = 1, OP_RESET = 2, OP_RESYNC = 3, OP_RANGE = 0x80, FRAME_GAME_V1 = 0x80, FRAME_GAME_V2 = 0x81, FRAME_GAME_V3 = 0x82, FRAME_GAME = 0x83;
const unsigned COUNT_PARTIAL = 0x8000;

struct Mirror {
    // Every byte asked for has a slot, in the order it was asked. The agent knows a watched byte by
    // its ordinal, which it gets when its address is sent: addresses go out sorted, so that
    // neighbours share a table entry however scattered the requests for them were.
    std::unordered_map<uint32_t, uint16_t> index;   // address -> slot
    std::vector<uint32_t> address;                  // slot -> address
    std::vector<uint8_t> value, known;              // per slot
    std::vector<uint16_t> ordinal;                  // ordinal -> slot, for what has been sent
    std::vector<uint16_t> pending;                  // slots still to send
    std::unordered_set<uint32_t> refused;           // console memory that was asked for and does not fit
    bool ranged = true;               // false: the first agent, one address per command
    bool popups = true;               // false: an agent from before them
    unsigned down = 16;               // bytes of commands the agent takes per frame
    bool sorted = true;               // pending is in address order
    unsigned table_used = 0;          // bytes of the agent's table taken by what has been sent
    unsigned sent = 0;                // watched bytes handed to the card since the table was last emptied
    unsigned agent_count = 0;         // watched bytes the agent says it has
    unsigned unknown = 0;             // watched bytes whose value has not arrived yet
    int seq = -1;
    bool resetting = true;            // the agent's table is not ours until it shows up empty after a reset
    bool reset_sent = false, resync = false, full = false;
    uint32_t reset_ms = 0, progress_ms = 0, send_ms = 0;
    uint32_t frames = 0, whole = 0, gaps = 0, resets = 0, repacks = 0;
    size_t tidy_for = SIZE_MAX;       // the list size tidy_cost was worked out for
    unsigned tidy_cost = 0;

    // A new game: nothing is watched.
    void clear(bool with_ranges = true, bool with_popups = true, unsigned down_per_frame = 16) {
        *this = Mirror();
        ranged = with_ranges;
        popups = with_ranges && with_popups;
        down = down_per_frame;
    }

    unsigned capacity() const { return !ranged ? TABLE_BYTES_V1 : popups ? TABLE_BYTES : TABLE_BYTES_V2; }
    size_t watched() const { return address.size(); }

    // Whatever the agent holds is no longer trusted (it restarted, or commands got lost), or its
    // table is to be laid out again: everything goes out anew, in address order.
    void restart() {
        resetting = true;
        reset_sent = false;
        sent = agent_count = table_used = 0;
        seq = -1;
        resets++;
        ordinal.clear();
        pending.resize(address.size());
        for (size_t slot = 0; slot < pending.size(); slot++) pending[slot] = (uint16_t)slot;
        sorted = false;
        forget();
    }

    void forget() {
        for (auto &k : known) k = 0;
        unknown = address.size();
    }

    // Table bytes for every address asked so far (plus one more), laid out as well as can be.
    unsigned packed_with(uint32_t extra) const { return packed(&extra); }
    unsigned packed(const uint32_t *extra = nullptr) const {
        if (!ranged) return 4 * (address.size() + (extra ? 1 : 0));
        std::vector<uint32_t> all(address);
        if (extra) all.push_back(*extra);
        std::sort(all.begin(), all.end());
        unsigned cost = 0, run = 0;
        for (size_t i = 0; i < all.size(); i++) {
            bool joins = i && all[i] == all[i - 1] + 1 && all[i] != RAM_END && run < RANGE_MAX;
            run = joins ? run + 1 : 1;
            cost += joins ? 1 : 5;
        }
        return cost;
    }

    // Addresses that came in over time leave the table less tidy than it could be. When it has no
    // `room` bytes free at its end as it stands and would have laid out again, have the agent start
    // over. True when that was done. The game did not restart, so this is not counted as a reset.
    bool make_room(unsigned room) {
        if (!popups || !complete() || table_used + room <= capacity()) return false;
        if (tidy_for != address.size()) {
            tidy_for = address.size();
            tidy_cost = packed();
        }
        if (tidy_cost + room > capacity()) return false;
        restart();
        resets--;
        repacks++;
        return true;
    }

    // Makes sure a byte is on the list. False when it cannot be: outside the console's memory, or
    // the agent's table has no room for it even after laying it out again.
    bool want(uint32_t a) {
        if (a >= SCRATCHPAD_END) return false;
        if (index.count(a)) return true;
        if (refused.count(a)) return false;
        unsigned alone = ranged ? 5 : 4;
        if (address.size() >= 0xFFFF || (table_used + alone * (pending.size() + 1) > capacity() && packed_with(a) > capacity())) {
            full = true;
            if (refused.size() < 8192) refused.insert(a);
            return false;
        }
        index[a] = (uint16_t)address.size();
        pending.push_back((uint16_t)address.size());
        sorted = false;
        address.push_back(a);
        value.push_back(0);
        known.push_back(0);
        unknown++;
        return true;
    }

    // The byte as of the last frame; false while it has not been reported.
    bool read(uint32_t a, uint8_t &out) const {
        auto found = index.find(a);
        if (found == index.end() || !known[found->second]) return false;
        out = value[found->second];
        return true;
    }

    // Everything on the list is in the agent's table and has a value.
    bool complete() const { return !resetting && unknown == 0 && pending.empty() && agent_count == sent; }

    // One frame from the agent. True when what we hold is now exactly the watched memory as the
    // console had it on that frame, which is the only time achievements may be judged.
    bool frame(const uint8_t *data, size_t length, uint32_t now) {
        if (length < 3 || data[0] >= 0x80) return false;
        unsigned count = data[1] | (data[2] << 8);
        bool partial = count & COUNT_PARTIAL;
        count &= COUNT_PARTIAL - 1;
        if (resetting) {
            if (!reset_sent || count != 0) return false;
            resetting = false;                       // empty, as asked: from here on the table is ours
            progress_ms = now;
        } else if (count > sent || (count < agent_count)) {
            restart();                               // entries we never sent, or it lost some: start over
            return false;
        }
        if (seq >= 0 && data[0] != seq && data[0] != ((seq + 1) & 0x7F)) {
            gaps++;                                  // a report was lost: any value may be stale
            resync = true;
            forget();
        }
        seq = data[0];
        if (count != agent_count) progress_ms = now;
        agent_count = count;
        if (count < sent && now - progress_ms > STALL_MS && now - send_ms > STALL_MS) {
            restart();                               // commands lost on the way down
            return false;
        }
        for (size_t at = 3; at + 3 <= length; at += 3) {
            unsigned which = data[at] | (data[at + 1] << 8);
            if (which >= count || which >= ordinal.size()) continue;
            unsigned slot = ordinal[which];
            if (!known[slot]) {
                known[slot] = 1;
                unknown--;
            }
            value[slot] = data[at + 2];
        }
        frames++;
        if (partial || !complete()) return false;
        whole++;
        return true;
    }

    // What to queue on the card for the agent now ("" for nothing): always whole 4-byte commands.
    std::string commands(uint32_t now) {
        std::string out;
        if (resetting) {
            if (reset_sent && now - reset_ms < STALL_MS) return out;
            reset_sent = true;
            reset_ms = now;
            out.assign({(char)OP_RESET, 0, 0, 0});
            return out;
        }
        if (resync) {
            resync = false;
            out.append({(char)OP_RESYNC, 0, 0, 0});
        }
        if (!sorted) {
            std::sort(pending.begin(), pending.end(), [this](uint16_t a, uint16_t b) { return address[a] < address[b]; });
            sorted = true;
        }
        size_t taken = 0;
        while (taken < pending.size() && sent - agent_count < IN_FLIGHT_MAX && out.size() + 4 <= BATCH_BYTES) {
            uint32_t a = address[pending[taken]];
            unsigned length = 1;
            while (ranged && length < RANGE_MAX && taken + length < pending.size() && address[pending[taken + length]] == a + length &&
                   a + length != RAM_END)
                length++;
            unsigned cost = ranged ? 4 + length : 4;
            if (table_used + cost > capacity()) {
                // Does not fit as the table stands, but want() only lets in what fits once the whole
                // list is laid out in order: have the agent start over.
                repacks++;
                restart();
                return std::string();
            }
            out.append({(char)(ranged ? OP_RANGE | (length - 1) : OP_WATCH_V1), (char)a, (char)(a >> 8), (char)(a >> 16)});
            for (unsigned i = 0; i < length; i++) ordinal.push_back(pending[taken + i]);
            taken += length;
            table_used += cost;
            sent += length;
            send_ms = now;
        }
        pending.erase(pending.begin(), pending.begin() + taken);
        return out;
    }
};

// ---------------------------------------------------------------- the popup of an unlocked achievement

const uint8_t OP_POPUP = 4, OP_POPUP_DATA = 5, OP_POPUP_SHOW = 6, POPUP_ICON = 0x80;
const unsigned POPUP_BYTES_ACROSS = 26, POPUP_ROWS = 18;   // 208 x 18 pixels, one bit each: 468 bytes
const unsigned POPUP_ICON_SIDE = 16, POPUP_ICON_BYTES = 32 + 128;   // sixteen colours, then four bits a pixel
const unsigned POPUP_TABLE_BYTES = 632;                    // the agent keeps both at the end of its table: no popup while the table reaches there
const unsigned POPUP_TEXT_LEFT = 20;                       // the icon sits in the first columns, the text keeps clear of it
// Bytes of commands handed to the card at a time. The card reads its console once per pass of its
// main loop, tens of milliseconds apart, and up to firmware 1.5.2-link1 kept 64 bytes of it: one
// line per pass, about 400 bytes a second whatever is done here (measured on the console: a balloon's
// 848 bytes in 2.5 s; batches of 120 only made the Link wait on the card). From 1.5.2-link2 the card
// keeps 1024 bytes and takes five lines at once.
const unsigned POPUP_BATCH = 48, POPUP_BATCH_FAST = 120;
const unsigned POPUP_FRAMES = 240;                         // four seconds at 60 Hz
const uint32_t POPUP_MS = 5000;                            // by when it is surely gone, even at 50 Hz

// What the font can draw of a UTF-8 text: accented Latin letters lose the accent, anything else
// unknown becomes '?'. Longer than `columns` characters: cut, ending in "..".
inline std::string popup_text(const std::string &utf8, unsigned columns) {
    static const char latin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    std::string out;
    for (size_t i = 0; i < utf8.size(); i++) {
        unsigned char c = utf8[i];
        if (c >= 0x20 && c < 0x7F) out += (char)c;
        else if (c == 0xC3 && i + 1 < utf8.size() && (unsigned char)utf8[i + 1] >= 0x80 && (unsigned char)utf8[i + 1] < 0xC0)
            out += latin1[(unsigned char)utf8[++i] - 0x80];
        else if (c >= 0xC0) {                        // some other character: skip the rest of it
            while (i + 1 < utf8.size() && ((unsigned char)utf8[i + 1] & 0xC0) == 0x80) i++;
            out += '?';
        }
    }
    if (out.size() > columns) out = out.substr(0, columns - 2) + "..";
    return out;
}

// The picture: one bit per pixel, rows of POPUP_BYTES_ACROSS bytes, leftmost pixel in the top bit.
// The heading sits in the rows the agent paints in the heading's colour (its POPUP_HEAD_ROWS), the
// title below; both centred in what the icon, if there is one, leaves free.
inline std::string popup_picture(const std::string &heading, const std::string &title, bool icon = false) {
    std::string picture(POPUP_BYTES_ACROSS * POPUP_ROWS, '\0');
    unsigned left = icon ? POPUP_TEXT_LEFT : 2, room = POPUP_BYTES_ACROSS * 8 - 2 - left;
    auto line = [&](const std::string &raw, unsigned top) {
        std::string text = popup_text(raw, room / 6);
        unsigned x = left + (room - 6 * text.size()) / 2;
        for (char c : text) {
            const uint8_t *glyph = &FONT5X7[(c - 32) * 5];
            for (unsigned column = 0; column < 5; column++, x++)
                for (unsigned row = 0; row < 8 && top + row < POPUP_ROWS; row++)
                    if (glyph[column] >> row & 1) picture[(top + row) * POPUP_BYTES_ACROSS + x / 8] |= (char)(0x80 >> (x & 7));
            x++;
        }
    };
    line(heading, 1);
    line(title, 10);
    return picture;
}

// An image of any size (three bytes a pixel: red, green, blue) as the agent's icon: shrunk to
// 16 x 16 by averaging, in the sixteen colours that suit it best (median cut). The colours come
// first, two bytes each as the PlayStation has them (five bits each of red, green, blue from the
// low bits), then the pixels, four bits each, the left one in the high bits.
inline std::string popup_icon(const uint8_t *rgb, unsigned width, unsigned height) {
    const unsigned side = POPUP_ICON_SIDE, count = side * side;
    if (!rgb || width < side || height < side) return std::string();
    uint8_t small[count][3];
    for (unsigned y = 0; y < side; y++)
        for (unsigned x = 0; x < side; x++) {
            unsigned x0 = x * width / side, x1 = (x + 1) * width / side, y0 = y * height / side, y1 = (y + 1) * height / side;
            unsigned sum[3] = {0, 0, 0}, n = (x1 - x0) * (y1 - y0);
            for (unsigned v = y0; v < y1; v++)
                for (unsigned u = x0; u < x1; u++)
                    for (int c = 0; c < 3; c++) sum[c] += rgb[(v * width + u) * 3 + c];
            for (int c = 0; c < 3; c++) small[y * side + x][c] = (uint8_t)(sum[c] / n);
        }
    std::vector<std::vector<unsigned>> boxes(1);
    for (unsigned i = 0; i < count; i++) boxes[0].push_back(i);
    while (boxes.size() < 16) {
        size_t which = 0;
        int channel = 0, widest = -1;
        for (size_t b = 0; b < boxes.size(); b++)
            for (int c = 0; c < 3 && boxes[b].size() > 1; c++) {
                int low = 255, high = 0;
                for (unsigned i : boxes[b]) {
                    low = std::min<int>(low, small[i][c]);
                    high = std::max<int>(high, small[i][c]);
                }
                if (high - low > widest) {
                    widest = high - low;
                    which = b;
                    channel = c;
                }
            }
        if (widest <= 0) break;                      // every box is one colour already
        std::vector<unsigned> &box = boxes[which];
        std::sort(box.begin(), box.end(), [&](unsigned a, unsigned b) { return small[a][channel] < small[b][channel]; });
        std::vector<unsigned> upper(box.begin() + box.size() / 2, box.end());
        box.resize(box.size() / 2);
        boxes.push_back(upper);
    }
    std::string out(POPUP_ICON_BYTES, '\0');
    for (size_t b = 0; b < boxes.size(); b++) {
        unsigned sum[3] = {0, 0, 0};
        for (unsigned i : boxes[b]) {
            for (int c = 0; c < 3; c++) sum[c] += small[i][c];
            out[32 + i / 2] |= (char)(i & 1 ? b : b << 4);
        }
        unsigned n = boxes[b].size(), colour = (sum[0] / n) >> 3 | ((sum[1] / n) >> 3) << 5 | ((sum[2] / n) >> 3) << 10;
        out[2 * b] = (char)colour;
        out[2 * b + 1] = (char)(colour >> 8);
    }
    return out;
}

// The commands that carry a picture, and the icon when there is one, to the agent. The agent
// paints the icon over the picture's first 16 columns, a row down, and sends the picture two rows
// at a time: its number of rows has to be even.
inline std::string popup_commands(const std::string &picture, const std::string &icon = std::string(),
                                  unsigned across = POPUP_BYTES_ACROSS, unsigned rows = POPUP_ROWS, unsigned frames = POPUP_FRAMES) {
    std::string data = icon + picture;               // the agent wants the icon first
    while (data.size() % 3) data += '\0';
    std::string out = {(char)OP_POPUP, (char)across, (char)rows, (char)(frames / 8 | (icon.empty() ? 0 : POPUP_ICON))};
    for (size_t at = 0; at < data.size(); at += 3) out.append({(char)OP_POPUP_DATA, data[at], data[at + 1], data[at + 2]});
    out.append({(char)OP_POPUP_SHOW, (char)data.size(), (char)(data.size() >> 8), 0});
    return out;
}

// Popups on their way to the agent, one at a time. The card holds what it is given until the agent
// asks, a few bytes per frame, and says nothing when its queue is full: so no more is handed over
// than the frames that came back have made room for.
// Whether a card's firmware version ("1.5.2-link2") is one whose console takes a batch of lines at once.
inline bool card_takes_batches(const std::string &version) {
    size_t at = version.find("-link");
    return at != std::string::npos && atoi(version.c_str() + at + 5) >= 2;
}

struct Popups {
    struct Waiting {
        std::string commands;
        uint32_t since;
    };
    std::vector<Waiting> waiting;
    std::string sending;
    size_t at = 0;
    unsigned credit = 0;
    unsigned batch = POPUP_BATCH;                    // POPUP_BATCH_FAST with a card that takes it
    uint32_t busy_until = 0, began = 0, took = 0;   // took: how long the last one was on its way, in ms
    bool showing = false;
    unsigned done = 0;                               // how many went all the way to the agent

    // icon: what popup_icon() made, or nothing.
    void add(const std::string &heading, const std::string &title, const std::string &icon, uint32_t now) {
        bool with = icon.size() == POPUP_ICON_BYTES;
        if (waiting.size() < 4) waiting.push_back({popup_commands(popup_picture(heading, title, with), with ? icon : std::string()), now});
    }
    void frame(unsigned taken) {                     // an exchange happened: the agent took up to that many bytes
        if (credit < batch) credit += taken;
    }
    bool idle() const { return waiting.empty() && at == sending.size(); }

    // What to queue on the card now ("" for nothing): whole commands, POPUP_BATCH bytes at a time
    // (handing the card anything costs tens of milliseconds, so not a few bytes per frame). Only while
    // the watch list is not on its way down (both share the agent's 8 bytes a frame) and leaves the
    // end of the table free; a game that needs all of the table gets no popups.
    std::string commands(uint32_t now, const Mirror &mirror) {
        if (mirror.resetting || !mirror.pending.empty() || mirror.sent != mirror.agent_count ||
            mirror.table_used + POPUP_TABLE_BYTES > mirror.capacity() || !mirror.popups)
            return std::string();
        if (at == sending.size()) {
            if (showing && (int32_t)(now - busy_until) < 0) return std::string();   // the last one is still on screen
            showing = false;
            // Too late to mean anything. (One added after `now` was read is not old: the difference is signed.)
            while (!waiting.empty() && (int32_t)(now - waiting.front().since) > 15000) waiting.erase(waiting.begin());
            if (waiting.empty()) return std::string();
            sending = waiting.front().commands;
            waiting.erase(waiting.begin());
            at = 0;
            began = now;
        }
        size_t count = std::min<size_t>(batch, sending.size() - at);
        if (credit < count) return std::string();    // not until the agent has made room for all of it
        std::string out = sending.substr(at, count);
        at += count;
        credit -= count;
        if (at == sending.size()) {
            showing = true;
            busy_until = now + POPUP_MS;
            took = now - began;
            done++;
        }
        return out;
    }
};

// Console text with the relay's lines taken out. Feed it everything read from the card: complete
// "!L <hex>" lines come out as frames, the rest is appended to `text`. A line still being received
// is held back until its end arrives.
struct Splitter {
    std::string held;

    template <typename Frame> void feed(const char *data, size_t length, std::string &text, Frame frame) {
        held.append(data, length);
        size_t at = 0;
        for (;;) {
            size_t mark = held.find("!L ", at);
            if (mark == std::string::npos) break;
            size_t end = held.find('\n', mark);
            if (end == std::string::npos) {          // unfinished: keep it for the next read
                text.append(held, at, mark - at);
                held.erase(0, mark);
                if (held.size() > 600) held.clear(); // not a relay line after all
                return;
            }
            text.append(held, at, mark - at);
            uint8_t bytes[255];
            size_t count = 0;
            bool ok = true;
            for (size_t i = mark + 3; i < end && held[i] != '\r'; i += 2) {
                int high = digit(held[i]), low = i + 1 < end ? digit(held[i + 1]) : -1;
                if (high < 0 || low < 0 || count == sizeof bytes) { ok = false; break; }
                bytes[count++] = (uint8_t)(high << 4 | low);
            }
            if (ok && count) frame(bytes, count);
            at = end + 1;
        }
        // A lone "!" or "!L" at the very end may be the start of a line.
        size_t keep = 0;
        if (held.size() - at >= 1 && held.back() == '!') keep = 1;
        else if (held.size() - at >= 2 && held.compare(held.size() - 2, 2, "!L") == 0) keep = 2;
        text.append(held, at, held.size() - at - keep);
        held.erase(0, held.size() - keep);
    }

    static int digit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
};

inline std::string hex(const std::string &bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

}  // namespace ps1link
