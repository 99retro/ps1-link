// Host check: c++ -std=c++17 -Isrc test/test_link_core.cpp -o /tmp/l && /tmp/l
// The Mirror against a model of the agent (same rules as picostation-menu/link/agent.c), over a
// link that loses frames and commands.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "link_core.h"

using namespace ps1link;

struct Agent {
    struct Entry {
        uint32_t address;
        bool report;
        std::vector<uint8_t> shadow;
    };
    std::vector<Entry> table;
    unsigned entry = 0, byte = 0, seq = 0, used = 0;
    bool ranged = true;               // false: the first agent, {1, address} commands and 864 addresses
    uint8_t ram[SCRATCHPAD_END] = {};

    unsigned count() const {
        unsigned n = 0;
        for (auto &e : table) n += e.shadow.size();
        return n;
    }
    void clear() {
        table.clear();
        entry = byte = used = 0;
    }

    // One frame: the report it sends, and the commands it took (at most 8 bytes, as on the console).
    std::string frame(std::string &down, bool delivered) {
        unsigned total = count(), left = total, records = 0, at = entry, i = byte, ordinal = 0;
        for (unsigned e = 0; e < at; e++) ordinal += table[e].shadow.size();
        std::string up = {(char)seq, (char)total, (char)(total >> 8)};
        std::vector<std::pair<uint8_t *, uint8_t>> keep;
        std::vector<Entry *> flagged;
        while (left && records < 12) {
            Entry &e = table[at];
            for (; i < e.shadow.size() && left && records < 12; i++, left--) {
                uint8_t now = ram[(e.address & 0x3FFFFF) + i];
                if (e.report || now != e.shadow[i]) {
                    up += {(char)(ordinal + i), (char)((ordinal + i) >> 8), (char)now};
                    keep.push_back({&e.shadow[i], now});
                    records++;
                }
            }
            if (i < e.shadow.size()) break;
            if (e.report) flagged.push_back(&e);
            ordinal += e.shadow.size();
            i = 0;
            if (++at >= table.size()) at = ordinal = 0;
        }
        if (left) up[2] |= 0x80;                     // more changed than fits
        if (!delivered) return "";                   // the exchange failed: nothing changes on either side
        seq = (seq + 1) & 0x7F;
        entry = at;
        byte = i;
        for (auto &k : keep) *k.first = k.second;
        for (auto e : flagged) e->report = false;
        std::string taken = down.substr(0, down.size() < 8 ? down.size() : 8);
        down.erase(0, taken.size());
        for (size_t c = 0; c + 4 <= taken.size(); c += 4) {
            uint8_t op = taken[c];
            uint32_t a = (uint8_t)taken[c + 1] | ((uint8_t)taken[c + 2] << 8) | ((uint32_t)((uint8_t)taken[c + 3] & 0x3F) << 16);
            if (ranged ? (op & OP_RANGE) != 0 : op == OP_WATCH_V1) {
                unsigned length = ranged ? (op & 0x3F) + 1 : 1, cost = ranged ? 4 + length : 4;
                if (used + cost <= (ranged ? TABLE_BYTES : TABLE_BYTES_V1)) {
                    table.push_back({a, true, std::vector<uint8_t>(length, 0)});
                    used += cost;
                }
            } else if (op == OP_RESET) {
                clear();
            } else if (op == OP_RESYNC) {
                for (auto &e : table) e.report = true;
                entry = byte = 0;
            }
        }
        return up;
    }
};

static unsigned roll(unsigned n) { return (unsigned)rand() % n; }

// The one promise: when frame() says yes, the mirror is the console's watched memory, byte for byte.
static void same(const Mirror &mirror, const Agent &agent) {
    for (size_t i = 0; i < mirror.address.size(); i++) {
        uint8_t value;
        assert(mirror.read(mirror.address[i], value));
        assert(value == agent.ram[mirror.address[i]]);
    }
}

// Runs frames while `churn` watched bytes change in each, until `wanted` of them were whole.
// Returns how many frames that took.
static unsigned run(Mirror &mirror, Agent &agent, std::string &down, uint32_t &now, unsigned lose_up, unsigned lose_down, unsigned churn, unsigned wanted) {
    unsigned frames = 0;
    for (unsigned whole = 0; whole < wanted; frames++, now += 16) {
        assert(frames < 20000);
        for (unsigned i = 0; i < churn; i++) agent.ram[mirror.address[roll(mirror.address.size())]] = (uint8_t)roll(256);
        std::string commands = mirror.commands(now);
        if (!commands.empty() && !(lose_down && roll(lose_down) == 0)) down += commands;
        std::string up = agent.frame(down, true);
        if (lose_up && roll(lose_up) == 0) continue;
        if (mirror.frame((const uint8_t *)up.data(), up.size(), now)) {
            same(mirror, agent);
            whole++;
        }
    }
    return frames;
}

// What the agent does with the popup commands (picostation-menu/link/agent.c).
struct PopupAgent {
    uint8_t picture[POPUP_TABLE_BYTES] = {}, described[3] = {};
    unsigned at = 0, frames = 0;
    void take(const std::string &commands) {
        for (size_t i = 0; i + 4 <= commands.size(); i += 4) {
            uint8_t op = commands[i];
            const uint8_t *three = (const uint8_t *)&commands[i + 1];
            if (op == OP_POPUP) { frames = at = 0; memcpy(described, three, 3); }
            else if (op == OP_POPUP_DATA) { if (at + 3 <= sizeof picture) memcpy(picture + at, three, 3); at += 3; }
            else if (op == OP_POPUP_SHOW) { if (at == (three[0] | three[1] << 8u)) frames = (described[2] & ~POPUP_ICON) << 3; }
        }
    }
};

int main() {
    srand(7);

    // the popup: text the font can draw, a picture and an icon that fit the agent, commands it
    // accepts, and never more on the card than the agent has taken
    {
        assert(popup_text("Caf\xC3\xA9 \xC3\x87" "a va \xE2\x98\x85", 31) == "Cafe Ca va ?");
        assert(popup_text(std::string(50, 'x'), 31).size() == 31);
        std::string picture = popup_picture("CONQUISTA DESBLOQUEADA +5", "Fifteen seconds", true);
        assert(picture.size() == POPUP_BYTES_ACROSS * POPUP_ROWS);
        unsigned top = 0, bottom = 0;
        for (size_t i = 0; i < picture.size(); i++)
            for (int bit = 0; bit < 8; bit++)
                if (picture[i] >> bit & 1) (i / POPUP_BYTES_ACROSS < 9 ? top : bottom)++;
        assert(top > 100 && bottom > 100);                                   // both lines drew something
        for (unsigned x = 0; x < POPUP_BYTES_ACROSS; x++) assert(!picture[x]);   // the first row stays clear
        for (unsigned row = 0; row < POPUP_ROWS; row++)                      // and so does where the icon goes
            assert(!picture[row * POPUP_BYTES_ACROSS] && !picture[row * POPUP_BYTES_ACROSS + 1] && !(picture[row * POPUP_BYTES_ACROSS + 2] & 0xF0));
        assert(popup_picture(std::string(60, 'W'), std::string(60, 'W'), true).size() == picture.size());   // too long a text is cut, not spilled

        // an image of four flat quarters keeps its four colours, each in its corner
        std::vector<uint8_t> image(64 * 64 * 3);
        const uint8_t quarters[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++) memcpy(&image[(y * 64 + x) * 3], quarters[(y >= 32) * 2 + (x >= 32)], 3);
        std::string icon = popup_icon(image.data(), 64, 64);
        assert(icon.size() == POPUP_ICON_BYTES && picture.size() + icon.size() <= POPUP_TABLE_BYTES);
        auto colour = [&](unsigned x, unsigned y) {
            unsigned index = ((uint8_t)icon[32 + (y * 16 + x) / 2] >> (x & 1 ? 0 : 4)) & 15;
            return (uint8_t)icon[2 * index] | (uint8_t)icon[2 * index + 1] << 8;
        };
        assert(colour(0, 0) == 0x001F && colour(15, 0) == 0x03E0 && colour(0, 15) == 0x7C00 && colour(15, 15) == 0x7FFF && colour(7, 7) == 0x001F);
        assert(popup_icon(image.data(), 8, 8).empty());                      // too small to be an image

        Popups popups;
        PopupAgent agent;
        Mirror quiet;                                                        // nothing on its way down, table nearly empty
        quiet.resetting = false;
        Mirror crowded = quiet;                                              // a table that reaches the picture's bytes
        crowded.table_used = TABLE_BYTES - POPUP_TABLE_BYTES + 1;
        Mirror before = quiet;                                               // an agent from before the popups
        before.popups = false;
        std::string card;                                                    // the card's queue
        size_t most = 0;
        popups.add("CONQUISTA DESBLOQUEADA +5", "Fifteen seconds", icon, 0);
        popups.add("CONQUISTA DESBLOQUEADA", "Cross", std::string(), 0);     // one whose icon could not be had
        uint32_t now = 0;
        unsigned shown = 0;
        for (int frame = 0; frame < 2000 && shown < 2; frame++, now += 17) {
            if (rand() % 10) {                                               // some frames the bus is busy: no exchange
                agent.take(card.substr(0, quiet.down));
                card.erase(0, std::min<size_t>(quiet.down, card.size()));
                popups.frame(quiet.down);
            }
            assert(popups.commands(now, crowded).empty() && popups.commands(now, before).empty());
            card += popups.commands(now, quiet);
            most = std::max(most, card.size());
            if (agent.frames) {
                assert(agent.frames == 240 && agent.described[0] == POPUP_BYTES_ACROSS && agent.described[1] == POPUP_ROWS);
                if (!shown) {
                    assert(agent.described[2] & POPUP_ICON);
                    assert(!memcmp(agent.picture, icon.data(), icon.size()) && !memcmp(agent.picture + icon.size(), picture.data(), picture.size()));
                    assert(POPUP_ROWS % 2 == 0);
                    assert(now < 2000);                                      // on screen within two seconds
                } else {
                    assert(!(agent.described[2] & POPUP_ICON) && now >= POPUP_MS);   // the second waited for the first to go
                }
                shown++;
                agent.frames = 0;
            }
        }
        assert(shown == 2 && popups.idle() && most <= 64);

        // a card that takes a batch of lines at once, an agent that takes 16 bytes a frame: under a second
        {
            assert(card_takes_batches("1.5.2-link2") && card_takes_batches("1.6.0-link10") && !card_takes_batches("1.5.2-link1") && !card_takes_batches("nightly") && !card_takes_batches("1.5.2"));
            Popups fast;
            fast.batch = POPUP_BATCH_FAST;
            fast.add("CONQUISTA DESBLOQUEADA +5", "Fifteen seconds", icon, 0);
            std::string queue;
            size_t deepest = 0;
            uint32_t at_ms = 0;
            for (; at_ms < 3000 && !fast.done; at_ms += 17) {
                queue.erase(0, std::min<size_t>(16, queue.size()));
                fast.frame(16);
                queue += fast.commands(at_ms, quiet);
                deepest = std::max(deepest, queue.size());
            }
            assert(fast.done == 1 && at_ms < 1000 && deepest <= POPUP_BATCH_FAST + 16);
        }

        // one added a moment after the clock was read (its icon took a while to fetch) still goes out
        Popups late;
        late.add("CONQUISTA DESBLOQUEADA", "Late", std::string(), 2500);
        for (int i = 0; i < 8; i++) late.frame(8);
        assert(!late.commands(1000, quiet).empty());
        Popups stale;                                                        // and one that waited too long does not
        stale.add("CONQUISTA DESBLOQUEADA", "Stale", std::string(), 1000);
        for (int i = 0; i < 8; i++) stale.frame(8);
        assert(stale.commands(17000, quiet).empty() && stale.idle());
    }

    // text and relay lines apart, whatever the read boundaries
    {
        const char *stream = "> !L 000000\r\nversion\r\nVersion: 1.5.2\r\n!L 010300000007\r\n> !L 80aabb\n! not ours\r\n> ";
        for (size_t cut = 1; cut < strlen(stream); cut++) {
            Splitter splitter;
            std::string text;
            std::vector<std::string> frames;
            auto take = [&](const uint8_t *bytes, size_t n) { frames.push_back(std::string((const char *)bytes, n)); };
            splitter.feed(stream, cut, text, take);
            splitter.feed(stream + cut, strlen(stream) - cut, text, take);
            text += splitter.held;
            assert(text == "> version\r\nVersion: 1.5.2\r\n> ! not ours\r\n> ");
            assert(frames.size() == 3 && frames[0] == std::string("\0\0\0", 3) && frames[1].size() == 6 && (uint8_t)frames[2][0] == 0x80);
        }
    }

    // addresses outside the console and a full table are refused
    {
        Mirror mirror;
        assert(!mirror.want(0x200400) && mirror.want(0x2003FF) && mirror.want(0));
        for (uint32_t a = 0x1000; mirror.want(a); a += 2) {}                 // scattered bytes take 5 of the table each
        assert(mirror.watched() == TABLE_BYTES / 5 && mirror.full && !mirror.want(0x100000) && mirror.refused.count(0x100000));
        assert(mirror.want(0x1001));                                         // a neighbour still fits: it joins two entries into one
        assert(mirror.commands(0) == std::string("\x02\0\0\0", 4));          // first of all, an empty table
        Mirror old;
        old.clear(false);
        for (uint32_t a = 0; a < 864; a++) assert(old.want(a));
        assert(!old.want(864));
    }

    // neighbours asked for in any order end up sharing table entries, and when the table as it
    // stands has no room for something that would fit in a tidy one, it is laid out again
    {
        Mirror mirror;
        Agent agent;
        std::string down;
        uint32_t now = 1000;
        for (auto &b : agent.ram) b = (uint8_t)roll(256);
        for (uint32_t a = 0x2000; a < 0x2000 + 1200; a += 2) mirror.want(a);     // every other byte: 600 entries of one
        run(mirror, agent, down, now, 0, 0, 2, 5);
        assert(mirror.table_used == 3000 && agent.used == 3000 && mirror.repacks == 0);
        for (uint32_t a = 0x2001; a < 0x2000 + 1200; a += 2) assert(mirror.want(a));   // the bytes in between
        run(mirror, agent, down, now, 0, 0, 2, 5);
        assert(mirror.repacks == 1 && mirror.watched() == 1200 && agent.count() == 1200);
        assert(mirror.table_used == 1200 + 4 * 19 && agent.used == mirror.table_used);  // 18 runs of 64 and one of 48
        // a table that fits but grew untidy is laid out again when that frees the room asked for
        {
            Mirror grown;
            Agent console;
            std::string queue;
            uint32_t at = 1000;
            for (uint32_t a = 0x2000; a < 0x2000 + 600; a += 2) grown.want(a);
            run(grown, console, queue, at, 0, 0, 2, 5);
            for (uint32_t a = 0x2001; a < 0x2000 + 600; a += 2) grown.want(a);
            run(grown, console, queue, at, 0, 0, 2, 5);
            assert(grown.table_used == 3000 && grown.repacks == 0 && grown.complete());
            assert(!grown.make_room(400));                                   // there is that much already
            assert(!grown.make_room(4000));                                  // and that much there cannot be
            uint32_t resets = grown.resets;
            assert(grown.make_room(1200) && grown.resets == resets && grown.repacks == 1);
            run(grown, console, queue, at, 0, 0, 2, 5);
            assert(grown.complete() && grown.table_used == 600 + 4 * 10 && console.used == grown.table_used && !grown.make_room(1200));
        }
        // and scattered requests for one 32-bit value, as rc_client makes them, cost 8 and not 20
        Mirror tidy;
        for (uint32_t a : {0x5003u, 0x9000u, 0x5001u, 0x5000u, 0x5002u}) tidy.want(a);
        tidy.commands(0);
        uint8_t empty[3] = {0, 0, 0};
        tidy.frame(empty, 3, 1);
        std::string commands = tidy.commands(2);
        assert(commands == std::string("\x83\x00\x50\x00\x80\x00\x90\x00", 8) && tidy.table_used == 13);
    }

    for (int round = 0; round < 40; round++) {
        Mirror mirror;
        Agent agent;
        mirror.clear(round % 5 != 4);                // every fifth round, a disc with the first agent
        agent.ranged = mirror.ranged;
        std::string down;
        uint32_t now = 1000;
        for (auto &b : agent.ram) b = (uint8_t)roll(256);
        // a table left over from another game, sometimes
        for (unsigned i = roll(2) * roll(50); i; i--) agent.table.push_back({roll(RAM_END - 64), false, std::vector<uint8_t>(1 + roll(agent.ranged ? 8 : 1), 0)});
        // One report in 400 lost, one batch of commands in 1500 lost, or both. A lost report costs a
        // whole new pass over the table (some hundred frames for a big set), so losing them much more
        // often than that would never settle; on the console they are only lost while this side is
        // busy for seconds on end. A lost batch of commands means sending the whole list again; the card
        // hands them over whole or not at all, so that should never happen there.
        unsigned lose_up = round % 4 == 1 || round % 4 == 3 ? 400 : 0, lose_down = round % 4 >= 2 ? 1500 : 0;
        unsigned watched = 20 + roll(400);
        // singles, 16 and 32 bit values and the odd array, as achievement sets read them
        for (unsigned i = 0; i < watched; i++) {
            uint32_t a = i % 7 == 0 ? RAM_END + roll(0x380) : roll(RAM_END - 128);
            for (unsigned n = i % 11 == 0 ? 100 : 1 + roll(4); n; n--) mirror.want(a++);
        }
        watched = mirror.address.size();
        uint8_t value;
        assert(!mirror.read(mirror.address[0], value) && !mirror.complete());
        unsigned frames = run(mirror, agent, down, now, lose_up, lose_down, 0, 1);
        if (!lose_up && !lose_down) assert(frames < watched / 2 + 30 && mirror.resets == 0);   // two commands a frame, twelve values
        if (!lose_up && !lose_down) assert(agent.used == mirror.table_used && agent.count() == watched);

        // a few bytes change every frame: nearly every frame is whole
        frames = run(mirror, agent, down, now, lose_up, 0, 4, 300);
        if (!lose_up) assert(frames < 310);
        // more change than one frame carries: whole frames get rare, but are never wrong
        run(mirror, agent, down, now, lose_up, 0, 11, 20);

        // rc_client finds a pointer and asks for more bytes mid-game
        size_t before = mirror.address.size();
        for (unsigned i = 0; i < 10; i++) mirror.want(roll(RAM_END));
        assert(mirror.complete() == (mirror.address.size() == before));     // unless the table was already full
        run(mirror, agent, down, now, lose_up, lose_down, 2, 50);

        // the console is reset and the game starts again: the agent comes back empty
        agent.clear();
        agent.seq = 0;
        for (auto &b : agent.ram) b = (uint8_t)roll(256);
        run(mirror, agent, down, now, 0, 0, 1, 50);
        assert(mirror.resets >= 1);
    }
    puts("link core tests passed");
    return 0;
}
