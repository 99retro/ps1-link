// The controller and memory card bus (SIO0), as the agent and the installer use it: one byte at a
// time, polling, with everything bounded so a card that is not there costs well under a millisecond.
#pragma once
#include <stdint.h>

#define JOY_DATA (*(volatile uint8_t  *)0x1F801040)
#define JOY_STAT (*(volatile uint16_t *)0x1F801044)
#define JOY_MODE (*(volatile uint16_t *)0x1F801048)
#define JOY_CTRL (*(volatile uint16_t *)0x1F80104A)
#define JOY_BAUD (*(volatile uint16_t *)0x1F80104E)
#define I_STAT   (*(volatile uint32_t *)0x1F801070)
#define I_MASK   (*(volatile uint32_t *)0x1F801074)

#define CTRL_TX_ENABLE   0x0001
#define CTRL_SELECT      0x0002
#define CTRL_ACKNOWLEDGE 0x0010
#define CTRL_ACK_IRQ     0x1000
#define STAT_RX_READY    0x0002
#define STAT_ACK_SEEN    0x0200

// Loop counts, not time: about 0.3 us per turn on the console. A byte takes 32 us on the wire and
// the card answers within a few more; these are several times that so a slow card still passes,
// and short enough that a missing card costs the game well under a millisecond.
#define SELECT_SETTLE 200
#define BYTE_TIMEOUT  600
#define ACK_TIMEOUT   1500

// What makes an exchange give up at once, besides a card that stops answering: nothing, unless the
// file that includes this says otherwise (the agent does: see agent.c).
#ifndef YIELD
#define YIELD 0
#endif

// One byte each way; -1 when the card stops answering or YIELD says to leave, which is looked at
// between bytes (a byte is 32 us). No acknowledge follows the last byte, so the last byte is never
// abandoned: the card acts on it.
__attribute__((noinline, unused)) static int exchange(uint8_t out, uint16_t control, int last) {
    JOY_DATA = out;
    int turns = BYTE_TIMEOUT;
    while (!(JOY_STAT & STAT_RX_READY))
        if (--turns == 0) return -1;
    int in = JOY_DATA;
    if (!last) {
        turns = ACK_TIMEOUT;
        do {                                                  // YIELD at least once per byte
            if (--turns == 0 || (YIELD)) return -1;
        } while (!(JOY_STAT & STAT_ACK_SEEN));
        JOY_CTRL = control | CTRL_ACKNOWLEDGE;
    }
    return in;
}

