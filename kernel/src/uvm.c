#include "uvm.h"

// ---- Bits de las entradas de tabla de paginas ----------------------------

#define PTE_PRESENT   (1ULL << 0)
#define PTE_WRITABLE  (1ULL << 1)
#define PTE_USER      (1ULL << 2)
#define PTE_HUGE      (1ULL << 7)     // PS: pagina grande (no las creamos nosotros)
#define PTE_OWNED     (1ULL << 9)     // bit libre para el SO: el marco es de este espacio
#define PTE_NX        (1ULL << 63)
#define PTE_ADDR      0x000FFFFFFFFFF000ULL

// ---- Estado ------------------------------------------------------------------

static struct uvm_backend be;
static bool     ready = false;
static bool     nx_on = false;
static uint64_t k_cr3 = 0;

// ---- Piezas internas ---------------------------------------------------------

static uint64_t* table(uint64_t phys) {
    return (uint64_t*)be.phys_to_ptr(phys);
}

// Pagina nueva de tabla o de datos, siempre en cero.
static uint64_t alloc_zeroed(void) {
    uint64_t phys = be.alloc_page();

    if (phys == 0 || (phys & (UVM_PAGE_SIZE - 1)) != 0) {
        return 0;
    }

    uint64_t* p = table(phys);

    for (size_t i = 0; i < UVM_PAGE_SIZE / sizeof(uint64_t); i++) {
        p[i] = 0;
    }

    return phys;
}

static bool aligned(uint64_t v) {
    return (v & (UVM_PAGE_SIZE - 1)) == 0;
}

// Recorre las 4 tablas. Devuelve un puntero a la entrada final (nivel 0) o NULL.
// Con create=true crea las tablas que falten. Si eff_* no son NULL, acumula
// los permisos efectivos de todos los niveles.
static uint64_t* walk(
    uint64_t cr3, uint64_t virt, bool create,
    bool* eff_user, bool* eff_write, bool* eff_nx
) {
    uint64_t tab = cr3 & PTE_ADDR;

    bool user = true, write = true, nx = false;

    for (int level = 3; level > 0; level--) {
        uint64_t idx = (virt >> (12 + 9 * level)) & 0x1FF;
        uint64_t* e = &table(tab)[idx];

        if (!(*e & PTE_PRESENT)) {
            if (!create) {
                return NULL;
            }

            uint64_t t = alloc_zeroed();

            if (t == 0) {
                return NULL;
            }

            *e = t | PTE_PRESENT | PTE_WRITABLE | PTE_USER;
        } else if (*e & PTE_HUGE) {
            return NULL;               // nunca hay paginas grandes en la mitad baja
        }

        user  = user  && (*e & PTE_USER);
        write = write && (*e & PTE_WRITABLE);
        nx    = nx    || (*e & PTE_NX);

        tab = *e & PTE_ADDR;
    }

    uint64_t* leaf = &table(tab)[(virt >> 12) & 0x1FF];

    if (eff_user)  *eff_user  = user;
    if (eff_write) *eff_write = write;
    if (eff_nx)    *eff_nx    = nx;

    return leaf;
}

static bool is_active(uint64_t cr3) {
    return (be.read_cr3() & PTE_ADDR) == (cr3 & PTE_ADDR);
}

static bool map_internal(uint64_t cr3, uint64_t virt, uint64_t phys,
                         uint64_t prot, uint64_t extra) {
    if (!ready || cr3 == 0 || (cr3 & PTE_ADDR) == k_cr3) {
        return false;
    }

    if (!aligned(virt) || !aligned(phys) || virt >= UVM_USER_END) {
        return false;
    }

    if (prot & ~(UVM_PROT_WRITE | UVM_PROT_EXEC)) {
        return false;
    }

    uint64_t* leaf = walk(cr3, virt, true, NULL, NULL, NULL);

    if (leaf == NULL || (*leaf & PTE_PRESENT)) {
        return false;
    }

    uint64_t entry = (phys & PTE_ADDR) | PTE_PRESENT | PTE_USER | extra;

    if (prot & UVM_PROT_WRITE) {
        entry |= PTE_WRITABLE;
    }

    if (!(prot & UVM_PROT_EXEC) && nx_on) {
        entry |= PTE_NX;
    }

    *leaf = entry;
    return true;
}

// Libera una tabla y todo lo que cuelga de ella. level 3 = PML4, 0 = PT.
static void free_tree(uint64_t phys, int level) {
    uint64_t* t = table(phys);
    uint64_t count = (level == 3) ? 256 : 512;      // del PML4 solo la mitad baja

    for (uint64_t i = 0; i < count; i++) {
        uint64_t e = t[i];

        if (!(e & PTE_PRESENT) || (e & PTE_HUGE)) {
            continue;
        }

        if (level == 0) {
            if (e & PTE_OWNED) {
                be.free_page(e & PTE_ADDR);
            }
        } else {
            free_tree(e & PTE_ADDR, level - 1);
        }
    }

    be.free_page(phys);
}

// ---- API ---------------------------------------------------------------------

bool uvm_init(const struct uvm_backend* backend, uint64_t kernel_cr3, bool nx_enabled) {
    if (backend == NULL || backend->alloc_page == NULL || backend->free_page == NULL ||
        backend->phys_to_ptr == NULL || backend->read_cr3 == NULL ||
        backend->write_cr3 == NULL || backend->invlpg == NULL) {
        return false;
    }

    if ((kernel_cr3 & PTE_ADDR) == 0) {
        return false;
    }

    be = *backend;
    k_cr3 = kernel_cr3 & PTE_ADDR;
    nx_on = nx_enabled;
    ready = true;
    return true;
}

bool uvm_nx_active(void) {
    return ready && nx_on;
}

uint64_t uvm_kernel_cr3(void) {
    return k_cr3;
}

uint64_t uvm_create(void) {
    if (!ready) {
        return 0;
    }

    uint64_t pml4 = alloc_zeroed();

    if (pml4 == 0) {
        return 0;
    }

    uint64_t* dst = table(pml4);
    const uint64_t* src = table(k_cr3);

    // Mitad alta compartida con el kernel; la baja queda vacia.
    for (size_t i = 256; i < 512; i++) {
        dst[i] = src[i];
    }

    return pml4;
}

bool uvm_destroy(uint64_t cr3) {
    if (!ready || cr3 == 0 || (cr3 & PTE_ADDR) == k_cr3 || is_active(cr3)) {
        return false;
    }

    free_tree(cr3 & PTE_ADDR, 3);
    return true;
}

bool uvm_map(uint64_t cr3, uint64_t virt, uint64_t phys, uint64_t prot) {
    return map_internal(cr3, virt, phys, prot, 0);
}

bool uvm_map_new(uint64_t cr3, uint64_t virt, uint64_t prot) {
    if (!ready) {
        return false;
    }

    uint64_t frame = alloc_zeroed();

    if (frame == 0) {
        return false;
    }

    if (!map_internal(cr3, virt, frame, prot, PTE_OWNED)) {
        be.free_page(frame);
        return false;
    }

    return true;
}

bool uvm_unmap(uint64_t cr3, uint64_t virt) {
    if (!ready || cr3 == 0 || (cr3 & PTE_ADDR) == k_cr3) {
        return false;
    }

    if (!aligned(virt) || virt >= UVM_USER_END) {
        return false;
    }

    uint64_t* leaf = walk(cr3, virt, false, NULL, NULL, NULL);

    if (leaf == NULL || !(*leaf & PTE_PRESENT)) {
        return false;
    }

    uint64_t entry = *leaf;
    *leaf = 0;

    if (is_active(cr3)) {
        be.invlpg(virt);
    }

    if (entry & PTE_OWNED) {
        be.free_page(entry & PTE_ADDR);
    }

    return true;
}

bool uvm_translate(uint64_t cr3, uint64_t virt, struct uvm_mapping* out) {
    if (!ready || cr3 == 0 || out == NULL || virt >= UVM_USER_END) {
        return false;
    }

    bool user, write, nx;
    uint64_t* leaf = walk(cr3, virt & ~(UVM_PAGE_SIZE - 1), false, &user, &write, &nx);

    if (leaf == NULL || !(*leaf & PTE_PRESENT)) {
        return false;
    }

    user  = user  && (*leaf & PTE_USER);
    write = write && (*leaf & PTE_WRITABLE);
    nx    = nx    || (*leaf & PTE_NX);

    if (!user) {
        return false;
    }

    out->phys = *leaf & PTE_ADDR;
    out->writable = write;
    out->executable = !nx;
    return true;
}

// Mira que el rango no se salga del espacio de usuario ni de vuelta.
static bool range_in_user(uint64_t virt, uint64_t len) {
    return virt <= UVM_USER_END && len <= UVM_USER_END - virt;
}

bool uvm_range_ok(uint64_t cr3, uint64_t virt, uint64_t len, bool write) {
    if (!ready || !range_in_user(virt, len)) {
        return false;
    }

    if (len == 0) {
        return true;
    }

    uint64_t page = virt & ~(UVM_PAGE_SIZE - 1);
    uint64_t last = (virt + len - 1) & ~(UVM_PAGE_SIZE - 1);

    for (;; page += UVM_PAGE_SIZE) {
        struct uvm_mapping m;

        if (!uvm_translate(cr3, page, &m) || (write && !m.writable)) {
            return false;
        }

        if (page == last) {
            return true;
        }
    }
}

bool uvm_copy_to_user(uint64_t cr3, uint64_t dst, const void* src, size_t len) {
    if (src == NULL && len != 0) {
        return false;
    }

    // Se comprueba todo el rango antes de copiar nada.
    if (!uvm_range_ok(cr3, dst, len, true)) {
        return false;
    }

    const uint8_t* s = (const uint8_t*)src;

    while (len > 0) {
        struct uvm_mapping m;

        if (!uvm_translate(cr3, dst, &m)) {
            return false;
        }

        uint64_t off = dst & (UVM_PAGE_SIZE - 1);
        size_t chunk = UVM_PAGE_SIZE - off;

        if (chunk > len) {
            chunk = len;
        }

        uint8_t* d = (uint8_t*)be.phys_to_ptr(m.phys) + off;

        for (size_t i = 0; i < chunk; i++) {
            d[i] = s[i];
        }

        s += chunk;
        dst += chunk;
        len -= chunk;
    }

    return true;
}

bool uvm_copy_from_user(uint64_t cr3, void* dst, uint64_t src, size_t len) {
    if (dst == NULL && len != 0) {
        return false;
    }

    if (!uvm_range_ok(cr3, src, len, false)) {
        return false;
    }

    uint8_t* d = (uint8_t*)dst;

    while (len > 0) {
        struct uvm_mapping m;

        if (!uvm_translate(cr3, src, &m)) {
            return false;
        }

        uint64_t off = src & (UVM_PAGE_SIZE - 1);
        size_t chunk = UVM_PAGE_SIZE - off;

        if (chunk > len) {
            chunk = len;
        }

        const uint8_t* s = (const uint8_t*)be.phys_to_ptr(m.phys) + off;

        for (size_t i = 0; i < chunk; i++) {
            d[i] = s[i];
        }

        d += chunk;
        src += chunk;
        len -= chunk;
    }

    return true;
}

void uvm_switch(uint64_t cr3) {
    if (ready && cr3 != 0) {
        be.write_cr3(cr3);
    }
}
