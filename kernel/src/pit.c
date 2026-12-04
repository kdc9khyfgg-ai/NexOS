#include "pit.h"

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile (
        "outb %0, %1"
        :
    : "a"(value), "Nd"(port)
        );
}

void pit_init(uint32_t frequency)
{
    if (frequency == 0)
        return;

    uint32_t divisor = PIT_FREQUENCY / frequency;

    if (divisor == 0)
        divisor = 1;

    if (divisor > 65535)
        divisor = 65535;

    outb(0x43, 0x36);

    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));
}