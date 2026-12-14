#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/usb/usb.h"

void rust_eh_personality(void) {}

static void put32(uint8_t *mmio, size_t offset, uint32_t value) {
    memcpy(mmio + offset, &value, sizeof(value));
}

static void valid_regs(uint8_t *mmio) {
    memset(mmio, 0, 0x2000);
    put32(mmio, 0x00, 0x01000020); /* xHCI 1.0, CAPLENGTH 0x20 */
    put32(mmio, 0x04, 4u | (3u << 8) | (2u << 24));
    put32(mmio, 0x10, (1u << 2) | 1u); /* 64-byte contexts, 64-bit DMA */
    put32(mmio, 0x14, 0x800);
    put32(mmio, 0x18, 0x900);
}

int main(void) {
    _Alignas(4) uint8_t mmio[0x2000];
    struct usb_xhci_capabilities caps = {0};
    valid_regs(mmio);
    if (!usb_xhci_parse_capabilities(mmio, sizeof(mmio), &caps)) return 1;
    if (caps.version != 0x0100 || caps.capability_length != 0x20 ||
        caps.context_size != 64 || caps.max_device_slots != 4 ||
        caps.max_interrupters != 3 || caps.max_ports != 2 ||
        caps.address_64bit != 1 || caps.operational_offset != 0x20 ||
        caps.doorbell_offset != 0x800 || caps.runtime_offset != 0x900 ||
        caps.extended_capabilities_offset != 0) return 2;

    struct usb_xhci_capabilities before = caps;
    if (usb_xhci_parse_capabilities(mmio, 0x1f, &caps)) return 3;
    if (memcmp(&caps, &before, sizeof(caps)) != 0) return 4;

    put32(mmio, 0x00, 0x0100001c); /* capability bank ends before DBOFF */
    if (usb_xhci_parse_capabilities(mmio, sizeof(mmio), &caps)) return 5;
    valid_regs(mmio);
    put32(mmio, 0x14, 0x1ff0); /* doorbell array cannot fit */
    if (usb_xhci_parse_capabilities(mmio, sizeof(mmio), &caps)) return 6;
    valid_regs(mmio);
    put32(mmio, 0x18, 0x1fe0); /* runtime interrupter sets cannot fit */
    if (usb_xhci_parse_capabilities(mmio, sizeof(mmio), &caps)) return 7;

    valid_regs(mmio);
    put32(mmio, 0x10, (8u << 16) | (1u << 2) | 1u); /* xECP -> 0x20 */
    put32(mmio, 0x20, 0x03000002); /* USB 3.0 Supported Protocol, no next */
    put32(mmio, 0x24, 0x20425355); /* "USB " */
    put32(mmio, 0x28, (1u << 28) | (2u << 8) | 1u); /* PSI=1, ports 1-2 */
    put32(mmio, 0x2c, 7); /* Protocol Slot Type */
    put32(mmio, 0x30, 0x00000004); /* PSI entry */
    if (!usb_xhci_parse_capabilities(mmio, sizeof(mmio), &caps) ||
        caps.extended_capabilities_offset != 0x20) return 8;
    struct usb_xhci_extended_capability ext = {0};
    if (!usb_xhci_read_extended_capability(mmio, sizeof(mmio), 0x20, &ext) ||
        ext.capability_id != USB_XHCI_EXT_CAP_SUPPORTED_PROTOCOL ||
        ext.offset != 0x20 || ext.next_offset != 0 ||
        ext.header != 0x03000002) return 9;
    struct usb_xhci_supported_protocol protocol = {0};
    if (!usb_xhci_parse_supported_protocol(mmio, sizeof(mmio), 0x20, 2,
                                          &protocol) ||
        protocol.major_revision != 3 || protocol.minor_revision != 0 ||
        protocol.name_string != 0x20425355 ||
        protocol.compatible_port_offset != 1 ||
        protocol.compatible_port_count != 2 || protocol.slot_type != 7 ||
        protocol.psi_count != 1) return 10;

    put32(mmio, 0x28, (1u << 28) | (3u << 8) | 1u); /* port range exceeds HCSPARAMS */
    if (usb_xhci_parse_supported_protocol(mmio, sizeof(mmio), 0x20, 2,
                                          &protocol)) return 11;
    put32(mmio, 0x28, (1u << 28) | (2u << 8) | 1u);
    put32(mmio, 0x20, 0x03000102); /* next header overlaps this structure */
    if (usb_xhci_parse_supported_protocol(mmio, sizeof(mmio), 0x20, 2,
                                          &protocol)) return 12;
    put32(mmio, 0x20, 0x03000002);
    put32(mmio, 0x1ffc, 0x00000102); /* next pointer leaves mapped BAR */
    if (usb_xhci_read_extended_capability(mmio, sizeof(mmio), 0x1ffc,
                                          &ext)) return 13;
    put32(mmio, 0x10, 0xffff0005); /* xECP points outside the BAR */
    if (usb_xhci_parse_capabilities(mmio, sizeof(mmio), &caps)) return 14;

    puts("xHCI capability parser tests passed");
    return 0;
}
