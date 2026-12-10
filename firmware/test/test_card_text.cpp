// Host check: c++ -std=c++17 -Isrc test/test_card_text.cpp -o /tmp/c && /tmp/c
#include <assert.h>
#include "card_text.h"

int main() {
    // exactly what the card sent the Mac for "version" (echo, CRLF, lines, prompt)
    std::string raw = "version\r\nVersion: 1.5.2\r\nCommit: dba7a54\r\nBranch: HEAD\r\nHW Variant: SD2PSX\r\nMode: PS1\r\nPS2 Variant: Retail\r\n> ";
    assert(card::at_prompt(raw));
    assert(!card::at_prompt("version\r\nVersion: 1.5.2\r\n"));
    std::string text = card::reply(raw);
    assert(card::field(text, "Version") == "1.5.2");
    assert(card::field(text, "HW Variant") == "SD2PSX");
    assert(card::field(text, "Mode") == "PS1");
    assert(card::field(text, "Nope") == "");

    std::vector<card::Entry> entries;
    assert(card::listing(card::reply("ls MemoryCards/PS1\r\nD Card1\r\nD Card2\r\nF 4096 ._x\r\nTotal: 3\r\n> "), entries));
    assert(entries.size() == 3 && entries[0].dir && entries[0].name == "Card1" && !entries[2].dir && entries[2].name == "._x");
    entries.clear();
    assert(!card::listing(card::reply("ls nope\r\nMissing: nope\r\n> "), entries) && entries.empty());

    assert(card::channel_of("Card1", "Card1-2.mcd") == 2);
    assert(card::channel_of("BOOT", "BootCard-1.mcd") == 1);
    assert(card::channel_of("SLUS-21376", "SLUS-21376-1.mcd") == 1);
    assert(card::channel_of("Card1", "Card1-1.mcd.bak") == 0);
    assert(card::channel_of("Card1", "Card1-9.mcd") == 0);
    assert(card::channel_of("BOOT", "BootCard.ini") == 0);
    assert(card::channel_of("Card1", "._Card1-1.mcd") == 0);

    assert(card::select_command("Card1", 1) == "set card 1 channel 1");
    assert(card::select_command("Card12", 8) == "set card 12 channel 8");
    assert(card::select_command("SLUS-00594", 2) == "set game SLUS-00594 channel 2");
    assert(card::select_command("SLUS_005.94", 1) == "set game SLUS_005.94 channel 1");
    assert(card::select_command("BOOT", 1) == "");
    assert(card::select_command("Card0", 1) == "");
    assert(card::select_command("Card1", 9) == "");
    assert(card::select_command("Card1 ; set mode ps2", 1) == "");   // nothing but the two shapes gets through
    assert(card::select_command("RPGs", 1) == "");
    return 0;
}
