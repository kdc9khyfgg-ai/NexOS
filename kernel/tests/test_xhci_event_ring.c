#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/usb/usb.h"

void rust_eh_personality(void) {}

static void set_event(struct usb_xhci_trb *trb, uint64_t parameter,
                      uint32_t status, uint32_t type, uint32_t cycle) {
    trb->parameter = parameter;
    trb->status = status;
    trb->control = (type << 10) | (cycle & 1u);
}

int main(void) {
    static _Alignas(16) uint8_t state[128];
    static _Alignas(64) struct usb_xhci_trb trbs[16];
    if (usb_xhci_event_ring_state_size() > sizeof(state) ||
        (uintptr_t)state % usb_xhci_event_ring_state_alignment() != 0) return 1;
    if (!usb_xhci_event_ring_init(state, sizeof(state), trbs, sizeof(trbs),
                                  0x45678000, 16)) return 2;

    struct usb_xhci_trb event = { .parameter = 0xaaaaaaaaaaaaaaaaULL,
        .status = 0xbbbbbbbb, .control = 0xcccccccc };
    struct usb_xhci_trb before = event;
    uint64_t erdp = UINT64_MAX;
    if (usb_xhci_event_ring_pop(state, &event, &erdp) ||
        memcmp(&event, &before, sizeof(event)) || erdp != UINT64_MAX) return 3;

    for (unsigned i = 0; i < 16; ++i) {
        set_event(&trbs[i], 0x123456789abcdef0ULL + i, 0x1234 + i, 32 + (i % 3), 1);
    }
    for (unsigned i = 0; i < 16; ++i) {
        if (!usb_xhci_event_ring_pop(state, &event, &erdp) ||
            event.parameter != trbs[i].parameter || event.status != trbs[i].status ||
            event.control != trbs[i].control) return 4;
        uint64_t expected = 0x45678000 + i * 16;
        if (erdp != expected) return 5;
    }

    /* After wrap CCS toggles to 0; an old-cycle TRB is not consumed. */
    if (usb_xhci_event_ring_pop(state, &event, &erdp)) return 6;
    set_event(&trbs[0], 0x0fedcba987654321ULL, 0xdef0, 32, 0);
    if (!usb_xhci_event_ring_pop(state, &event, &erdp) ||
        event.parameter != 0x0fedcba987654321ULL || erdp != 0x45678000) return 7;

    if (usb_xhci_event_ring_init(state, sizeof(state), trbs, sizeof(trbs) - 1,
                                 0x45678000, 16)) return 8;
    if (usb_xhci_event_ring_init(state, sizeof(state), trbs, sizeof(trbs),
                                 0x45678000, 15)) return 9;
    puts("xHCI event ring tests passed");
    return 0;
}
