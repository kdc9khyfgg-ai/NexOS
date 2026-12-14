#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/usb/usb.h"

void rust_eh_personality(void) {}

_Static_assert(sizeof(struct usb_xhci_erst_entry) == 16, "xHCI ERST entry ABI");

int main(void) {
    static _Alignas(64) uint8_t table[64];
    memset(table, 0xa5, sizeof(table));
    if (!usb_xhci_erst_init_single(table, sizeof(table), 0x100000, 0x200000, 16)) return 1;
    const struct usb_xhci_erst_entry *entry = (const void *)table;
    if (entry->segment_base != 0x200000 || entry->segment_size != 16 ||
        entry->reserved0 != 0 || entry->reserved1 != 0) return 2;
    for (size_t i = sizeof(*entry); i < sizeof(table); ++i) {
        if (table[i] != 0) return 3;
    }
    if (usb_xhci_erst_init_single(table, 63, 0x100000, 0x200000, 16)) return 4;
    if (usb_xhci_erst_init_single(table, sizeof(table), 0x100001, 0x200000, 16)) return 5;
    if (usb_xhci_erst_init_single(table, sizeof(table), 0x100000, 0x200010, 16)) return 6;
    if (usb_xhci_erst_init_single(table, sizeof(table), 0x100000, 0x200000, 15)) return 7;
    if (usb_xhci_erst_init_single(table, sizeof(table), 0x100000, 0x200000, 4097)) return 8;
    if (usb_xhci_erst_init_single(table, sizeof(table), 0x100000,
                                  0xffffffffffffffc0ULL, 16)) return 9;
    puts("xHCI ERST entry tests passed");
    return 0;
}
