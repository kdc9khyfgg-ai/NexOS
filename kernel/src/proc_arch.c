#include <stdint.h>

#include "proc_arch.h"
#include "tss.h"
#include "uvm.h"

#define CR3_ADDR_MASK  0x000FFFFFFFFFF000ULL

uint64_t syscall_kernel_rsp = 0;

static inline uint64_t read_cr3(void) {
    uint64_t value;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(value));
    return value;
}

void proc_arch_on_switch(struct task* next) {
    // Las tareas con pila propia (los hilos) usan su pila como pila de kernel
    // cuando vienen de Ring 3. kmain no tiene pila registrada: no se toca.
    if (next->kstack_base != NULL) {
        uint64_t top = ((uint64_t)(uintptr_t)next->kstack_base + next->kstack_size)
                       & ~(uint64_t)15;

        tss_get()->rsp0 = top;
        syscall_kernel_rsp = top;
    }

    // Los hilos de kernel (cr3 == 0) corren con el CR3 del kernel.
    uint64_t want = next->cr3 != 0 ? next->cr3 : uvm_kernel_cr3();

    if (want != 0 && (read_cr3() & CR3_ADDR_MASK) != (want & CR3_ADDR_MASK)) {
        uvm_switch(want);
    }
}

void proc_arch_on_reap(struct task* z) {
    if (z->cr3 != 0) {
        // Esta tarea ya no corre, asi que su CR3 no esta cargado.
        uvm_destroy(z->cr3);
        z->cr3 = 0;
    }
}
