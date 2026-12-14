#include <stdio.h>
#include "../src/mouse/hid.h"

/* Windows-host test shim; built with panic=abort, so this is never called. */
void rust_eh_personality(void) {}

int main(void) {
    const uint8_t packet[] = {0xff, 0xff, 1, 0xfe};
    struct mouse_hid_report report;
    if (!mouse_hid_boot_decode(packet, sizeof(packet), &report) ||
        report.buttons != 7 || report.x != -1 || report.y != 1 || report.wheel != -2) return 1;
    const uint8_t no_wheel[] = {5, 127, 128};
    if (!mouse_hid_boot_decode(no_wheel, sizeof(no_wheel), &report) ||
        report.buttons != 5 || report.x != 127 || report.y != -128 || report.wheel != 0) return 2;
    if (mouse_hid_boot_decode(packet, 2, &report) ||
        mouse_hid_boot_decode(packet, 5, &report) ||
        mouse_hid_boot_decode(NULL, 3, &report) ||
        mouse_hid_boot_decode(packet, 3, NULL)) return 3;
    puts("Mouse HID Rust ABI tests passed");
    return 0;
}
