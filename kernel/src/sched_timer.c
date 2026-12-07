#include "sched.h"
#include "idt.h"

// Unico archivo del planificador que conoce a la IDT: engancha sched_tick
// al IRQ 0. idt.c lo llama despues de mandar el EOI al PIC.
void sched_start_preemption(void) {
    idt_timer_hook = sched_tick;
}