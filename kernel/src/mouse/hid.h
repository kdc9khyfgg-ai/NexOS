#ifndef MOUSE_HID_H
#define MOUSE_HID_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Relative USB HID boot-protocol mouse report. */
struct mouse_hid_report {
    uint8_t buttons; /* Button 1..3 in bits 0..2. */
    int8_t x;
    int8_t y;
    int8_t wheel;
};

/* Decode the 3-byte boot packet or 4-byte signed-wheel extension. */
bool mouse_hid_boot_decode(const void *packet, size_t length,
                           struct mouse_hid_report *out);

#endif
