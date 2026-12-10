// Finds the CDC interfaces in a USB configuration descriptor: the data interface (class 0x0A) with its
// bulk endpoints, and the control interface (class 0x02) that takes the line state requests.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct CdcEndpoints {
    uint8_t interface, in, out, control;
    uint16_t mps;
};

inline bool cdc_find(const uint8_t *config, size_t length, CdcEndpoints &found) {
    bool inData = false, haveIn = false, haveOut = false;
    uint8_t current = 0;
    found.control = 0;
    for (size_t at = 0; at + 2 <= length && config[at] >= 2 && at + config[at] <= length; at += config[at]) {
        const uint8_t *d = config + at;
        if (d[1] == 4 && d[0] >= 9) {                 // interface
            if (inData && haveIn && haveOut) return true;
            if (d[5] == 0x02) found.control = d[2];
            inData = d[5] == 0x0A;
            haveIn = haveOut = false;
            current = d[2];
            if (inData) found.interface = current;
        } else if (d[1] == 5 && d[0] >= 7 && inData && (d[3] & 3) == 2) {   // bulk endpoint
            if (d[2] & 0x80) {
                found.in = d[2];
                found.mps = (uint16_t)(d[4] | (d[5] << 8));
                haveIn = true;
            } else {
                found.out = d[2];
                haveOut = true;
            }
        }
    }
    return inData && haveIn && haveOut;
}
