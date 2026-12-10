// Host check: c++ -std=c++17 -Isrc test/test_cdc_find.cpp -o /tmp/c && /tmp/c
#include <assert.h>
#include "cdc_find.h"

int main() {
    // Shape of the pico-sdk stdio_usb configuration: CDC control (notification EP), CDC data, vendor reset.
    const uint8_t pico[] = {
        9, 2, 84, 0, 3, 1, 0, 0x80, 125,
        8, 11, 0, 2, 2, 2, 0, 0,                       // interface association
        9, 4, 0, 0, 1, 2, 2, 0, 0,                     // CDC control
        5, 0x24, 0, 0x20, 1, 5, 0x24, 1, 0, 1, 4, 0x24, 2, 2, 5, 0x24, 6, 0, 1,
        7, 5, 0x81, 3, 8, 0, 16,                       // interrupt IN
        9, 4, 1, 0, 2, 0x0A, 0, 0, 0,                  // CDC data
        7, 5, 0x02, 2, 64, 0, 0,
        7, 5, 0x82, 2, 64, 0, 0,
        9, 4, 2, 0, 0, 0xFF, 0, 1, 0,                  // reset interface
        9, 0x21, 0, 0, 0, 0, 0, 0, 0,
    };
    CdcEndpoints e = {};
    assert(cdc_find(pico, sizeof pico, e));
    assert(e.interface == 1 && e.in == 0x82 && e.out == 0x02 && e.mps == 64);

    const uint8_t hub[] = {9, 2, 25, 0, 1, 1, 0, 0xE0, 50, 9, 4, 0, 0, 1, 9, 0, 0, 0, 7, 5, 0x81, 3, 1, 0, 12};
    assert(!cdc_find(hub, sizeof hub, e));
    const uint8_t broken[] = {9, 2, 20, 0, 1, 1, 0, 0, 0, 9, 4, 0, 0, 2, 0x0A, 0, 0, 0, 0, 5};   // zero-length descriptor
    assert(!cdc_find(broken, sizeof broken, e));
    assert(!cdc_find(pico, 60, e));   // cut before the data endpoints
    return 0;
}
