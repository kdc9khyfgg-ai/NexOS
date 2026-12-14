// Pruebas del nucleo de uvm en el PC, con un "hardware" simulado:
// la memoria fisica es un arreglo y el CR3 es una variable.
#include <stdio.h>
#include "uvm.h"

static int failures = 0, checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { failures++; printf("FALLO linea %d: %s\n", __LINE__, #cond); } \
} while (0)

// ---- Memoria fisica simulada ------------------------------------------------
#define ARENA_PAGES  512
#define PHYS_BASE    0x100000ULL

static uint8_t arena_storage[512 * 4096] __attribute__((aligned(16)));
static uint8_t* arena = arena_storage;
static uint8_t  used[ARENA_PAGES];
static int      pages_in_use;
static int      alloc_limit;          // para simular falta de memoria
static uint64_t fake_cr3;
static int      invlpg_calls;
static uint64_t last_invlpg;

static uint64_t t_alloc(void) {
    if (pages_in_use >= alloc_limit) return 0;
    for (int i = 0; i < ARENA_PAGES; i++) {
        if (!used[i]) {
            used[i] = 1;
            pages_in_use++;
            // Se ensucia a proposito: uvm tiene que poner todo en cero.
            for (int b = 0; b < 4096; b++) arena[i * 4096 + b] = 0xAB;
            return PHYS_BASE + (uint64_t)i * 4096;
        }
    }
    return 0;
}
static void t_free(uint64_t phys) {
    int i = (int)((phys - PHYS_BASE) / 4096);
    CHECK(i >= 0 && i < ARENA_PAGES);
    CHECK(used[i] == 1);                       // sin doble liberacion
    used[i] = 0;
    pages_in_use--;
}
static void* t_ptr(uint64_t phys) { return arena + (phys - PHYS_BASE); }
static uint64_t t_read_cr3(void) { return fake_cr3; }
static void t_write_cr3(uint64_t v) { fake_cr3 = v; }
static void t_invlpg(uint64_t v) { invlpg_calls++; last_invlpg = v; }

static const struct uvm_backend backend = {
    t_alloc, t_free, t_ptr, t_read_cr3, t_write_cr3, t_invlpg
};

static uint64_t kernel_pml4;

static void setup(bool nx) {
    for (int i = 0; i < ARENA_PAGES; i++) used[i] = 0;
    pages_in_use = 0;
    alloc_limit = ARENA_PAGES;
    invlpg_calls = 0;

    kernel_pml4 = t_alloc();
    uint64_t* k = t_ptr(kernel_pml4);
    for (int i = 0; i < 512; i++) k[i] = 0;
    k[0]   = 0xDEAD000ULL | 3;                  // mitad baja del kernel: NO se copia
    for (int i = 256; i < 512; i++) k[i] = ((uint64_t)(i + 1) << 12) | 3;   // mitad alta: SI

    CHECK(uvm_init(&backend, kernel_pml4, nx));
    fake_cr3 = kernel_pml4;
}

int main(void) {
    // ---- init ----
    {
        struct uvm_backend bad = backend;
        bad.invlpg = NULL;
        CHECK(!uvm_init(NULL, 0x1000, true));
        CHECK(!uvm_init(&bad, 0x1000, true));
        CHECK(!uvm_init(&backend, 0, true));
    }

    setup(true);
    CHECK(uvm_nx_active());
    int base = pages_in_use;

    // ---- create ----
    uint64_t a = uvm_create();
    CHECK(a != 0 && (a & 0xFFF) == 0 && a != kernel_pml4);
    {
        uint64_t* p = t_ptr(a);
        uint64_t* k = t_ptr(kernel_pml4);
        int lower_zero = 1, upper_same = 1;
        for (int i = 0; i < 256; i++) if (p[i] != 0) lower_zero = 0;
        for (int i = 256; i < 512; i++) if (p[i] != k[i]) upper_same = 0;
        CHECK(lower_zero);
        CHECK(upper_same);
    }

    // ---- map_new y permisos ----
    struct uvm_mapping m;
    CHECK(uvm_map_new(a, 0x400000, UVM_PROT_WRITE));
    CHECK(uvm_map_new(a, 0x401000, UVM_PROT_WRITE));
    CHECK(uvm_map_new(a, 0x402000, UVM_PROT_EXEC));
    CHECK(uvm_map_new(a, 0x403000, 0));
    CHECK(uvm_translate(a, 0x400000, &m) && m.writable && !m.executable);
    CHECK(uvm_translate(a, 0x402000, &m) && !m.writable && m.executable);
    CHECK(uvm_translate(a, 0x403000, &m) && !m.writable && !m.executable);
    CHECK(uvm_translate(a, 0x400123, &m));            // direccion no alineada: ok para traducir
    CHECK(!uvm_translate(a, 0x404000, &m));           // sin mapear
    CHECK(!uvm_translate(a, 0x7000000000, &m));       // otra rama de tablas, sin mapear

    // Las paginas nuevas vienen en cero (el arena se ensucio con 0xAB).
    {
        uvm_translate(a, 0x400000, &m);
        uint8_t* d = t_ptr(m.phys);
        int zero = 1;
        for (int i = 0; i < 4096; i++) if (d[i] != 0) zero = 0;
        CHECK(zero);
    }

    // ---- validaciones de map ----
    CHECK(!uvm_map_new(a, 0x400000, UVM_PROT_WRITE));           // ya mapeada
    CHECK(!uvm_map_new(a, 0x404001, UVM_PROT_WRITE));           // desalineada
    CHECK(!uvm_map_new(a, UVM_USER_END, UVM_PROT_WRITE));       // mitad alta
    CHECK(!uvm_map_new(a, 0xFFFF800000000000ULL, UVM_PROT_WRITE));
    CHECK(!uvm_map_new(a, 0x0001000000000000ULL, UVM_PROT_WRITE)); // no canonica
    CHECK(!uvm_map_new(a, 0x404000, 0x8));                      // flag desconocido
    CHECK(!uvm_map_new(kernel_pml4, 0x404000, 0));              // nunca sobre el kernel
    CHECK(!uvm_map_new(0, 0x404000, 0));
    CHECK(!uvm_map(a, 0x404000, 0x12345, 0));                   // phys desalineada

    // La ultima pagina de usuario sirve.
    CHECK(uvm_map_new(a, UVM_USER_END - 4096, UVM_PROT_WRITE));

    // ---- copias entre paginas ----
    {
        uint8_t src[100], dst[100];
        for (int i = 0; i < 100; i++) src[i] = (uint8_t)(i + 1);

        CHECK(uvm_copy_to_user(a, 0x400FD0, src, 100));         // cruza 0x401000
        for (int i = 0; i < 100; i++) dst[i] = 0;
        CHECK(uvm_copy_from_user(a, dst, 0x400FD0, 100));
        int same = 1;
        for (int i = 0; i < 100; i++) if (dst[i] != src[i]) same = 0;
        CHECK(same);

        // Permisos y rangos
        CHECK(!uvm_copy_to_user(a, 0x402000, src, 4));          // pagina sin escritura
        CHECK(uvm_copy_from_user(a, dst, 0x402000, 4));         // leer si se puede
        CHECK(!uvm_copy_to_user(a, 0x401FF0, src, 100));        // cruza a 0x402000: nada se copia
        CHECK(!uvm_copy_from_user(a, dst, 0x404000, 4));        // sin mapear
        CHECK(!uvm_copy_to_user(a, UVM_USER_END - 4, src, 8));  // se sale del espacio
        CHECK(!uvm_copy_to_user(a, 0xFFFF800000000000ULL, src, 4));
        CHECK(!uvm_copy_to_user(a, ~0ULL - 2, src, 8));         // desborde
        CHECK(uvm_copy_to_user(a, 0x400000, NULL, 0));          // longitud 0
        CHECK(!uvm_copy_to_user(a, 0x400000, NULL, 4));

        // La copia fallida no escribio nada: los 16 ultimos bytes de 0x401FF0 siguen en cero
        uint8_t tail[16];
        CHECK(uvm_copy_from_user(a, tail, 0x401FF0, 16));
        int zero = 1;
        for (int i = 0; i < 16; i++) if (tail[i] != 0) zero = 0;
        CHECK(zero);
    }

    // ---- range_ok ----
    CHECK(uvm_range_ok(a, 0x400000, 0x2000, true));
    CHECK(!uvm_range_ok(a, 0x400000, 0x3000, true));            // incluye 0x402000 (solo lectura)
    CHECK(uvm_range_ok(a, 0x400000, 0x4000, false));
    CHECK(!uvm_range_ok(a, 0x400000, 0x5000, false));           // llega a 0x404000
    CHECK(uvm_range_ok(a, 0x123, 0, true));                     // vacio
    CHECK(!uvm_range_ok(a, 0x400000, ~0ULL, false));            // desborde

    // ---- prestadas: el marco NO se libera ----
    uint64_t frame = t_alloc();
    CHECK(uvm_map(a, 0x500000, frame, UVM_PROT_WRITE));
    CHECK(uvm_translate(a, 0x500000, &m) && m.phys == frame);

    // ---- unmap ----
    {
        int before = pages_in_use;
        CHECK(uvm_unmap(a, 0x403000));                          // propia: libera el marco
        CHECK(pages_in_use == before - 1);
        CHECK(!uvm_translate(a, 0x403000, &m));
        CHECK(!uvm_unmap(a, 0x403000));                         // ya no estaba
        CHECK(invlpg_calls == 0);                               // no es el CR3 activo

        before = pages_in_use;
        CHECK(uvm_unmap(a, 0x500000));                          // prestada: no libera
        CHECK(pages_in_use == before);
        CHECK(used[(frame - PHYS_BASE) / 4096] == 1);

        CHECK(!uvm_unmap(a, 0x401001));                         // desalineada
        CHECK(!uvm_unmap(a, UVM_USER_END));
        CHECK(!uvm_unmap(kernel_pml4, 0x400000));

        // Con el espacio activo, hay que invalidar la TLB.
        fake_cr3 = a;
        CHECK(uvm_unmap(a, 0x402000));
        CHECK(invlpg_calls == 1 && last_invlpg == 0x402000);
        fake_cr3 = kernel_pml4;
    }

    // ---- switch ----
    uvm_switch(a);
    CHECK(fake_cr3 == a);
    uvm_switch(0);
    CHECK(fake_cr3 == a);                                       // 0 se ignora

    // ---- destroy ----
    CHECK(!uvm_destroy(a));                                     // esta cargado
    uvm_switch(kernel_pml4);
    CHECK(!uvm_destroy(kernel_pml4));
    CHECK(!uvm_destroy(0));
    CHECK(uvm_destroy(a));
    CHECK(used[(frame - PHYS_BASE) / 4096] == 1);               // la prestada sigue viva
    t_free(frame);
    CHECK(pages_in_use == base);                                // sin fugas

    // ---- dos espacios independientes ----
    {
        uint64_t x = uvm_create(), y = uvm_create();
        CHECK(x && y && x != y);
        CHECK(uvm_map_new(x, 0x400000, UVM_PROT_WRITE));
        CHECK(uvm_map_new(y, 0x400000, UVM_PROT_WRITE));
        struct uvm_mapping mx, my;
        CHECK(uvm_translate(x, 0x400000, &mx) && uvm_translate(y, 0x400000, &my));
        CHECK(mx.phys != my.phys);
        uint32_t vx = 111, vy = 222, rx = 0, ry = 0;
        CHECK(uvm_copy_to_user(x, 0x400000, &vx, 4) && uvm_copy_to_user(y, 0x400000, &vy, 4));
        CHECK(uvm_copy_from_user(x, &rx, 0x400000, 4) && uvm_copy_from_user(y, &ry, 0x400000, 4));
        CHECK(rx == 111 && ry == 222);
        CHECK(uvm_destroy(x) && uvm_destroy(y));
        CHECK(pages_in_use == base);
    }

    // ---- tablas en ramas distintas: sin fugas ----
    {
        uint64_t c = uvm_create();
        uint64_t addrs[] = { 0x1000, 0x200000, 0x40000000ULL, 0x8000000000ULL,
                             0x7FFFFFFFF000ULL, 0x123456789000ULL };
        for (int i = 0; i < 6; i++) CHECK(uvm_map_new(c, addrs[i], UVM_PROT_WRITE | UVM_PROT_EXEC));
        for (int i = 0; i < 6; i++) CHECK(uvm_translate(c, addrs[i], &m) && m.writable && m.executable);
        CHECK(uvm_destroy(c));
        CHECK(pages_in_use == base);
    }

    // ---- falta de memoria ----
    {
        alloc_limit = pages_in_use + 3;                         // PML4 + 2 mas
        uint64_t d = uvm_create();
        CHECK(d != 0);
        CHECK(!uvm_map_new(d, 0x400000, UVM_PROT_WRITE));       // necesita 3 tablas + 1 marco
        alloc_limit = ARENA_PAGES;
        CHECK(uvm_destroy(d));
        CHECK(pages_in_use == base);

        alloc_limit = pages_in_use;                             // ni el PML4
        CHECK(uvm_create() == 0);
        alloc_limit = ARENA_PAGES;
    }

    // ---- llenar toda la memoria y limpiar ----
    {
        uint64_t e = uvm_create();
        int ok = 0;
        for (uint64_t v = 0x400000; ; v += 4096) {
            if (!uvm_map_new(e, v, UVM_PROT_WRITE)) break;
            ok++;
        }
        CHECK(ok > 400);
        CHECK(uvm_destroy(e));
        CHECK(pages_in_use == base);
    }

    // ---- sin NX ----
    setup(false);
    CHECK(!uvm_nx_active());
    {
        uint64_t f = uvm_create();
        CHECK(uvm_map_new(f, 0x400000, 0));
        CHECK(uvm_translate(f, 0x400000, &m) && !m.writable && m.executable);   // no se puede negar ejecucion
        CHECK(uvm_destroy(f));
    }

    printf("%d comprobaciones, %d fallos\n", checks, failures);
    return failures ? 1 : 0;
}
