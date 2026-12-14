#include <stdint.h>
#include <stddef.h>

#include "uvm.h"
#include "uvm_selftest.h"
#include "pmm.h"

static unsigned failed_step = 0;

#define FAIL(n) do { failed_step = (n); return false; } while (0)

unsigned uvm_selftest_failed_step(void) {
    return failed_step;
}

// Mientras el CR3 es el de la prueba, ninguna interrupcion debe ejecutarse.
static inline uint64_t irq_save(void) {
    uint64_t flags;
    __asm__ volatile ("pushfq\n\tpopq %0\n\tcli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void irq_restore(uint64_t flags) {
    if (flags & (1ULL << 9)) {
        __asm__ volatile ("sti" : : : "memory");
    }
}

static inline uint64_t read_cr3(void) {
    uint64_t value;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(value));
    return value;
}

// Variable del kernel que se toca mientras el CR3 de usuario esta cargado:
// demuestra que la mitad alta (kernel) se comparte bien.
static volatile uint32_t kernel_probe = 0;

bool uvm_selftest_run(void) {
    failed_step = 0;

    if (!uvm_kernel_init()) {
        FAIL(1);
    }

    uint64_t free_before = pmm_get_free_memory();

    uint64_t cr3 = uvm_create();

    if (cr3 == 0) {
        FAIL(2);
    }

    if (!uvm_map_new(cr3, 0x400000, UVM_PROT_WRITE) ||
        !uvm_map_new(cr3, 0x401000, UVM_PROT_WRITE) ||
        !uvm_map_new(cr3, 0x402000, UVM_PROT_EXEC)) {
        FAIL(3);
    }

    struct uvm_mapping m;

    if (!uvm_translate(cr3, 0x400000, &m) || !m.writable) {
        FAIL(4);
    }

    // Con NX activo, una pagina de datos no puede ser ejecutable.
    if (uvm_nx_active() && m.executable) {
        FAIL(5);
    }

    if (!uvm_translate(cr3, 0x402000, &m) || m.writable || !m.executable) {
        FAIL(6);
    }

    // 16 bytes que cruzan el limite entre dos paginas (0x401000).
    static const uint8_t pattern[16] = {
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
        0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xF0, 0x0F
    };

    if (!uvm_copy_to_user(cr3, 0x400FF8, pattern, sizeof(pattern))) {
        FAIL(7);
    }

    uint8_t back[16];

    if (!uvm_copy_from_user(cr3, back, 0x400FF8, sizeof(back))) {
        FAIL(8);
    }

    for (size_t i = 0; i < sizeof(back); i++) {
        if (back[i] != pattern[i]) {
            FAIL(9);
        }
    }

    // No se puede escribir en una pagina de solo lectura ni tocar el kernel.
    if (uvm_copy_to_user(cr3, 0x402000, pattern, 4)) {
        FAIL(10);
    }

    if (uvm_range_ok(cr3, 0xFFFF800000000000ULL, 8, false)) {
        FAIL(11);
    }

    // Cambio real de CR3: el kernel tiene que seguir funcionando y la
    // direccion de usuario tiene que verse a traves del mapeo nuevo.
    uint32_t seen;
    uint64_t flags = irq_save();
    uint64_t old_cr3 = read_cr3();

    uvm_switch(cr3);

    kernel_probe++;
    seen = *(volatile uint32_t*)0x400FF8;

    uvm_switch(old_cr3);
    irq_restore(flags);

    if (read_cr3() != old_cr3) {
        FAIL(12);
    }

    if (seen != 0x44332211u) {
        FAIL(13);
    }

    // El espacio cargado no se puede destruir.
    if (uvm_destroy(read_cr3())) {
        FAIL(14);
    }

    if (!uvm_destroy(cr3)) {
        FAIL(15);
    }

    // Sin fugas: todas las paginas volvieron al PMM.
    if (pmm_get_free_memory() != free_before) {
        FAIL(16);
    }

    return true;
}
