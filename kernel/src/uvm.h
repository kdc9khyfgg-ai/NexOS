#ifndef PROC_UVM_H
#define PROC_UVM_H

// NexOS - Isla de procesos y multitarea
// Fase 5: espacios de direcciones de usuario (uvm = user virtual memory).
//
// Cada proceso tiene su propia mitad baja (direcciones < 0x0000800000000000);
// la mitad alta (kernel + HHDM) se comparte copiando las entradas 256..511
// del PML4 del kernel. Este modulo SOLO gestiona la mitad baja.
//
// No usa ni modifica vmm.c: recorre las tablas por su cuenta. Toda la
// dependencia de hardware, PMM y HHDM entra por la estructura uvm_backend,
// asi el nucleo se prueba en el PC. uvm_kernel.c conecta el backend real.
//
// Reglas:
//   - Solo paginas de 4 KiB, siempre con el bit USER.
//   - Paginas "propias" (uvm_map_new): se liberan al desmapear o al destruir.
//   - Paginas "prestadas" (uvm_map): el marco NO se libera nunca desde aqui.
//   - Las tablas intermedias se liberan al destruir el espacio.
//   - Si se agrega una entrada nueva en la mitad alta del PML4 del kernel
//     DESPUES de crear espacios, esos espacios no la veran.
//   - Sin bloqueo: usar con las interrupciones desactivadas si hay concurrencia.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UVM_PAGE_SIZE   4096ULL
#define UVM_USER_END    0x0000800000000000ULL   // primer byte fuera del espacio de usuario

#define UVM_PROT_WRITE  (1ULL << 0)
#define UVM_PROT_EXEC   (1ULL << 1)             // lectura siempre permitida

struct uvm_backend {
    uint64_t (*alloc_page)(void);               // direccion fisica o 0 (no hace falta que venga en cero)
    void     (*free_page)(uint64_t phys);
    void*    (*phys_to_ptr)(uint64_t phys);     // puntero que el kernel puede usar (HHDM)
    uint64_t (*read_cr3)(void);
    void     (*write_cr3)(uint64_t cr3);
    void     (*invlpg)(uint64_t virt);
};

struct uvm_mapping {
    uint64_t phys;          // marco de la pagina (alineado a 4 KiB)
    bool     writable;      // permiso efectivo de escritura desde usuario
    bool     executable;    // permiso efectivo de ejecucion desde usuario
};

// nx_enabled: true si EFER.NXE esta activo. Si es false, el bit NX no se usa
// y todo lo mapeado es ejecutable (se informa con uvm_nx_active()).
bool uvm_init(const struct uvm_backend* backend, uint64_t kernel_cr3, bool nx_enabled);
bool uvm_nx_active(void);
uint64_t uvm_kernel_cr3(void);

// Crea un espacio nuevo. Devuelve su CR3 (direccion fisica del PML4) o 0.
uint64_t uvm_create(void);

// Libera tablas y paginas propias. Devuelve false (sin hacer nada) si cr3 es el
// del kernel, el que esta cargado ahora, o 0.
bool uvm_destroy(uint64_t cr3);

// Mapea un marco existente (prestado). virt y phys alineados a 4 KiB.
bool uvm_map(uint64_t cr3, uint64_t virt, uint64_t phys, uint64_t prot);

// Reserva un marco nuevo en cero y lo mapea (propio).
bool uvm_map_new(uint64_t cr3, uint64_t virt, uint64_t prot);

// Desmapea una pagina. Si era propia, libera el marco.
bool uvm_unmap(uint64_t cr3, uint64_t virt);

// Permisos efectivos (el bit USER tiene que estar en todos los niveles).
bool uvm_translate(uint64_t cr3, uint64_t virt, struct uvm_mapping* out);

// Todo el rango [virt, virt+len) esta mapeado, es de usuario y (si write) escribible.
bool uvm_range_ok(uint64_t cr3, uint64_t virt, uint64_t len, bool write);

// Copias entre el kernel y un espacio de usuario (aunque no este cargado).
bool uvm_copy_to_user(uint64_t cr3, uint64_t dst, const void* src, size_t len);
bool uvm_copy_from_user(uint64_t cr3, void* dst, uint64_t src, size_t len);

// Carga el CR3 indicado.
void uvm_switch(uint64_t cr3);

// Conecta el backend real del kernel (uvm_kernel.c): PMM, HHDM, CR3 y NX.
bool uvm_kernel_init(void);

#endif
