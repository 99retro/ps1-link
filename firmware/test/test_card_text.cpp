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

    // the folder and the channel are two commands: in one line the card would only take the channel
    assert(card::select_command("Card1") == "set card 1");
    assert(card::select_command("Card12") == "set card 12");
    assert(card::select_command("SLUS-00594") == "set game SLUS-00594");
    assert(card::select_command("SLUS_005.94") == "set game SLUS_005.94");
    assert(card::select_command("BOOT") == "");
    assert(card::select_command("Card0") == "");
    assert(card::select_command("Card1 ; set mode ps2") == "");      // nothing but the two shapes gets through
    assert(card::select_command("RPGs") == "");
    assert(card::channel_command(8) == "set channel 8" && card::channel_command(9) == "" && card::channel_command(0) == "");
    // the save manager's paths and answers
    assert(card::save_path("Card1/Card1-1.mcd") == "MemoryCards/PS1/Card1/Card1-1.mcd");
    assert(card::save_path("SLUS-00594/SLUS-00594-8.mcd") == "MemoryCards/PS1/SLUS-00594/SLUS-00594-8.mcd");
    assert(card::save_path("BOOT/BootCard-1.mcd") == "MemoryCards/PS1/BOOT/BootCard-1.mcd");
    for (const char *bad : {"", "Card1-1.mcd", "/Card1-1.mcd", "Card1/", "Card1/a/b.mcd", "../x/y.mcd", "Card1/..mcd", "Card1/Card1-1.mcd.new",
                            "Card1/Card1-1.ini", "Card 1/Card1-1.mcd", "Card1/Card1-1.mcd;rm"})
        assert(card::save_path(bad).empty());
    {
        std::string text;
        assert(card::file_answer("get MemoryCards/PS1/Card1/Card1-1.mcd 0 4\r\n!F 0 4d430000\r\n> ", text) && text == "0 4d430000");
        assert(card::file_answer("!L 000000\r\nadopt x\r\n!F queued\r\n> ", text) && text == "queued");
        assert(!card::file_answer("put x 128 00\r\n!E bad size\r\n> ", text) && text == "bad size");
        assert(!card::file_answer("get x 0 4\r\nUnknown command. Type 'help' for available commands.\r\n> ", text) && text.empty());
        assert(card::file_answer("> !F ok\r\n> ", text) && text == "ok");
    }
    return 0;
}
