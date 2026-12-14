#include <stdint.h>

#include "uvm.h"
#include "pmm.h"
#include "vmm.h"

// Conecta el nucleo de uvm con el hardware y con los subsistemas del kernel
// (PMM y HHDM). No modifica nada de ellos: solo los usa.

static uint64_t kb_alloc_page(void) {
    return pmm_alloc_page();
}

static void kb_free_page(uint64_t phys) {
    pmm_free_page(phys);
}

// Todo marco fisico es visible a traves del HHDM.
static void* kb_phys_to_ptr(uint64_t phys) {
    return (void*)(uintptr_t)(phys + vmm_get_hhdm_offset());
}

static uint64_t kb_read_cr3(void) {
    uint64_t value;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(value));
    return value;
}

static void kb_write_cr3(uint64_t value) {
    __asm__ volatile ("mov %0, %%cr3" : : "r"(value) : "memory");
}

static void kb_invlpg(uint64_t virt) {
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
}

// Activa EFER.NXE si la CPU lo soporta. Lee el MSR y conserva los demas bits.
static bool enable_nx(void) {
    uint32_t eax, ebx, ecx, edx;

    __asm__ volatile ("cpuid"
                      : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                      : "a"(0x80000000u), "c"(0));

    if (eax < 0x80000001u) {
        return false;
    }

    __asm__ volatile ("cpuid"
                      : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                      : "a"(0x80000001u), "c"(0));

    if (!(edx & (1u << 20))) {
        return false;                     // la CPU no tiene NX
    }

    uint32_t lo, hi;

    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080u));

    if (!(lo & (1u << 11))) {
        lo |= (1u << 11);
        __asm__ volatile ("wrmsr" : : "a"(lo), "d"(hi), "c"(0xC0000080u));
    }

    return true;
}

static const struct uvm_backend kernel_backend = {
    kb_alloc_page,
    kb_free_page,
    kb_phys_to_ptr,
    kb_read_cr3,
    kb_write_cr3,
    kb_invlpg
};

bool uvm_kernel_init(void) {
    if (!vmm_is_initialized()) {
        return false;
    }

    bool nx = enable_nx();

    return uvm_init(&kernel_backend, vmm_get_cr3(), nx);
}
