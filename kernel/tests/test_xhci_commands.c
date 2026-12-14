#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/usb/usb.h"

void rust_eh_personality(void) {}

static int is_trb(const struct usb_xhci_trb *trb, uint64_t parameter,
                  uint32_t status, uint32_t control) {
    return trb->parameter == parameter && trb->status == status &&
           trb->control == control;
}

int main(void) {
    struct usb_xhci_trb trb = { UINT64_MAX, UINT32_MAX, UINT32_MAX };
    if (!usb_xhci_build_noop_command(&trb) ||
        !is_trb(&trb, 0, 0, 23u << 10)) return 1;

    if (!usb_xhci_build_enable_slot_command(0, &trb) ||
        !is_trb(&trb, 0, 0, 9u << 10)) return 2;
    if (!usb_xhci_build_enable_slot_command(31, &trb) ||
        !is_trb(&trb, 0, 0, (9u << 10) | (31u << 16))) return 3;

    if (!usb_xhci_build_disable_slot_command(1, &trb) ||
        !is_trb(&trb, 0, 0, (10u << 10) | (1u << 24))) return 4;
    if (!usb_xhci_build_disable_slot_command(255, &trb) ||
        !is_trb(&trb, 0, 0, (10u << 10) | (255u << 24))) return 5;

    struct usb_xhci_trb before = trb;
    if (usb_xhci_build_disable_slot_command(0, &trb) ||
        memcmp(&trb, &before, sizeof(trb))) return 6;
    if (usb_xhci_build_noop_command(NULL) ||
        usb_xhci_build_enable_slot_command(1, NULL) ||
        usb_xhci_build_disable_slot_command(1, NULL)) return 7;

    struct usb_xhci_trb completion = {
        .parameter = 0x123450000,
        .status = 1u << 24,
        .control = (33u << 10) | (7u << 24) | 1u,
    };
    uint64_t command_physical = UINT64_MAX;
    uint8_t completion_code = UINT8_MAX;
    uint8_t slot_id = UINT8_MAX;
    if (!usb_xhci_decode_command_completion(&completion, &command_physical,
                                            &completion_code, &slot_id) ||
        command_physical != completion.parameter || completion_code != 1 ||
        slot_id != 7) return 8;
    command_physical = UINT64_MAX;
    completion_code = UINT8_MAX;
    slot_id = UINT8_MAX;
    completion.control = (32u << 10) | (33u << 24);
    if (usb_xhci_decode_command_completion(&completion, &command_physical,
                                           &completion_code, &slot_id) ||
        command_physical != UINT64_MAX || completion_code != UINT8_MAX ||
        slot_id != UINT8_MAX) return 9;
    completion.control = (33u << 10);
    completion.parameter |= 1;
    if (usb_xhci_decode_command_completion(&completion, &command_physical,
                                          &completion_code, &slot_id)) return 10;
    if (usb_xhci_decode_command_completion(NULL, &command_physical,
                                          &completion_code, &slot_id) ||
        usb_xhci_decode_command_completion(&completion, NULL,
                                          &completion_code, &slot_id)) return 11;

    puts("xHCI command TRB tests passed");
    return 0;
}
