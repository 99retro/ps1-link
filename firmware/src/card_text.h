// Pure text helpers for the sd2psXtd serial console (no hardware): what to send and how to read the answers.
#pragma once
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

namespace card {

// What the card printed for one command: drops the echoed command line and the "> " prompt.
inline std::string reply(const std::string &raw) {
    std::string text;
    for (char c : raw) if (c != '\r') text += c;
    size_t first = text.find('\n');
    text = first == std::string::npos ? "" : text.substr(first + 1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '>' || text.back() == '\n')) text.pop_back();
    return text;
}

// True once the card is back at its prompt.
inline bool at_prompt(const std::string &raw) {
    return raw.size() >= 3 && raw.compare(raw.size() - 3, 3, "\n> ") == 0;
}

// "Key: value" lines of the version command.
inline std::string field(const std::string &text, const char *key) {
    std::string k = std::string(key) + ": ";
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        if (text.compare(at, k.size(), k) == 0) return text.substr(at + k.size(), end - at - k.size());
        at = end + 1;
    }
    return "";
}

struct Entry {
    bool dir;
    std::string name;
};

// Lines of ls: "D name" and "F size name". False when the card did not list a directory.
inline bool listing(const std::string &text, std::vector<Entry> &out) {
    bool total = false;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.compare(0, 2, "D ") == 0) out.push_back({true, line.substr(2)});
        else if (line.compare(0, 2, "F ") == 0) {
            size_t sp = line.find(' ', 2);
            if (sp != std::string::npos) out.push_back({false, line.substr(sp + 1)});
        } else if (line.compare(0, 7, "Total: ") == 0) total = true;
    }
    return total;
}

// Channel of a card image inside its folder: "<folder>-<n>.mcd" (BootCard-<n>.mcd in BOOT), 0 if it is not one.
inline int channel_of(const std::string &folder, const std::string &file) {
    std::string stem = folder == "BOOT" ? "BootCard" : folder;
    if (file.size() < stem.size() + 6 || file.compare(0, stem.size(), stem) != 0 || file[stem.size()] != '-') return 0;
    size_t dot = file.rfind(".mcd");
    if (dot == std::string::npos || dot + 4 != file.size()) return 0;
    std::string n = file.substr(stem.size() + 1, dot - stem.size() - 1);
    if (n.empty() || n.size() > 2) return 0;
    for (char c : n) if (c < '0' || c > '9') return 0;
    int v = atoi(n.c_str());
    return v >= 1 && v <= 8 ? v : 0;
}

// The command that makes the card use this folder, "" when the name is not one the serial console
// can select (BOOT and free-named folders only change with the card's own buttons). The channel is
// a second command, channel_command, sent once the card has taken this one: sd2psXtd 1.5.2 keeps
// one pending change, so its "set card N channel M" in one line changes the channel and not the card.
inline std::string select_command(const std::string &name) {
    const char *tail = "";
    if (name.size() >= 5 && name.size() <= 9 && name.compare(0, 4, "Card") == 0) {
        for (size_t i = 4; i < name.size(); i++) if (name[i] < '0' || name[i] > '9') return "";
        if (name[4] == '0') return "";
        return "set card " + name.substr(4) + tail;
    }
    // game IDs: four capitals, - or _, digits, optionally .NN (SLUS-00594, SLUS_005.94)
    if (name.size() < 8 || name.size() > 12) return "";
    for (int i = 0; i < 4; i++) if (name[i] < 'A' || name[i] > 'Z') return "";
    if (name[4] != '-' && name[4] != '_') return "";
    for (size_t i = 5; i < name.size(); i++) if (!((name[i] >= '0' && name[i] <= '9') || name[i] == '.')) return "";
    return "set game " + name + tail;
}
inline std::string channel_command(int channel) {
    return channel < 1 || channel > 8 ? "" : "set channel " + std::to_string(channel);
}

// ---- the save manager: card images read and replaced through the card's console (get, put, adopt,
// retire: card firmware 1.5.2-link3 and later)

// "Card1/Card1-1.mcd" as the page names a card image, to the path the card wants; "" when it is
// anything but a folder and an .mcd file made of plain characters.
inline std::string save_path(const std::string &name) {
    size_t slash = name.find('/');
    if (slash == std::string::npos || slash == 0 || slash > 32 || name.find('/', slash + 1) != std::string::npos) return "";
    if (name.size() < slash + 6 || name.size() > slash + 48 || name.compare(name.size() - 4, 4, ".mcd") != 0) return "";
    if (name.find("..") != std::string::npos) return "";
    for (char ch : name)
        if (!(isalnum((unsigned char)ch) || ch == '_' || ch == '-' || ch == '.' || ch == '/')) return "";
    return "MemoryCards/PS1/" + name;
}

// What the card answered to one of those commands: the text after "!F " (true), or the reason after
// "!E " (false). A console that does not know the command answers neither: "" and false.
inline bool file_answer(const std::string &raw, std::string &text) {
    text.clear();
    for (size_t at = 0; at < raw.size();) {
        size_t end = raw.find('\n', at);
        if (end == std::string::npos) end = raw.size();
        std::string line = raw.substr(at, end - at);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t mark = line.find("!F ");
        if (mark == std::string::npos) mark = line.find("!E ");
        // The line itself, not its echo: the echo has the command before it, never the mark at its start.
        if (mark == 0 || (mark == 2 && line.compare(0, 2, "> ") == 0)) {
            text = line.substr(mark + 3);
            return line[mark + 1] == 'F';
        }
        at = end + 1;
    }
    return false;
}

}  // namespace card
