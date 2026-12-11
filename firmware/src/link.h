// What main.cpp offers to the part that follows a game (live.cpp): frames from the PlayStation as
// they come out of the memory card, and a way to queue bytes for the agent. See link_core.h.
#pragma once
#include <stdint.h>
#include <string>

struct LinkFrame {
    uint8_t length;
    uint8_t data[96];
};

bool link_take(LinkFrame &frame, uint32_t wait_ms);   // false: nothing arrived in that time
bool link_send(const std::string &bytes);             // whole 4-byte commands
bool link_card_present();
bool link_card_batches();                             // the card's console takes several lines at once (see POPUP_BATCH)
uint32_t link_lock_ms();                               // total time link_send waited for the card to be free
uint32_t link_frames_dropped();                       // frames lost here because live.cpp fell behind
