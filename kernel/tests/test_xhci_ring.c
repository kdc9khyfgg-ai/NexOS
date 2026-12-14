#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/usb/usb.h"

void rust_eh_personality(void) {}

int main(void) {
    static _Alignas(16) uint8_t state[128];
    static _Alignas(64) struct usb_xhci_trb trbs[4];
    if (usb_xhci_ring_state_size() > sizeof(state) ||
        (uintptr_t)state % usb_xhci_ring_state_alignment() != 0) return 1;
    if (!usb_xhci_ring_init(state, sizeof(state), trbs, sizeof(trbs),
                            0x12345000, 4, true)) return 2;
    const uint32_t type_normal = 1u << 10;
    if ((trbs[3].control & (0x3fu << 10)) != (6u << 10) ||
        (trbs[3].control & 1u) != 0 || (trbs[3].control & 2u) == 0 ||
        trbs[3].parameter != 0x12345000) return 3;

    struct usb_xhci_trb request = {
        .parameter = 0xabcdef0123456789ULL,
        .status = 0x12345678,
        .control = type_normal | 0x55u
    };
    uint64_t physical = 0;
    for (uint64_t i = 0; i < 3; ++i) {
        if (!usb_xhci_ring_enqueue(state, &request, &physical) ||
            physical != 0x12345000 + i * 16) return 4;
        if ((trbs[i].control & 1u) != 1u || trbs[i].parameter != request.parameter ||
            trbs[i].status != request.status) return 5;
    }
    if (usb_xhci_ring_used(state) != 3 || usb_xhci_ring_enqueue(state, &request, NULL)) return 6;
    if ((trbs[3].control & 1u) != 1u) return 7; /* first traversal PCS */

    if (!usb_xhci_ring_reclaim(state, 2) || usb_xhci_ring_used(state) != 1) return 8;
    if (!usb_xhci_ring_enqueue(state, &request, NULL) ||
        !usb_xhci_ring_enqueue(state, &request, NULL)) return 9;
    if (usb_xhci_ring_used(state) != 3) return 10;
    if (!usb_xhci_ring_reclaim(state, 1) || !usb_xhci_ring_enqueue(state, &request, NULL)) return 11;
    if ((trbs[3].control & 1u) != 0u || (trbs[3].control & 2u) == 0) return 12;
    if (usb_xhci_ring_reclaim(state, 4) || !usb_xhci_ring_reclaim(state, 3) ||
        usb_xhci_ring_used(state) != 0) return 13;

    struct usb_xhci_trb forbidden_link = { .control = 6u << 10 };
    if (usb_xhci_ring_enqueue(state, &forbidden_link, NULL)) return 14;
    puts("xHCI producer ring tests passed");
    return 0;
}
