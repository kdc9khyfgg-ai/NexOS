
#include "vmm.h"
#include "pmm.h"

#define VMM_PRESENT (1ULL << 0)
#define VMM_HUGE    (1ULL << 7)

#define VMM_ADDRESS_MASK 0x000FFFFFFFFFF000ULL

static uint64_t vmm_hhdm_offset = 0;
static bool vmm_initialized = false;

// Lee el registro CR3
uint64_t vmm_get_cr3(void)
{
    uint64_t cr3;

    __asm__ volatile (
        "mov %%cr3, %0"
        : "=r"(cr3)
        );

    return cr3;
}

// Convierte una direccion fisica en un puntero HHDM
static volatile uint64_t* vmm_get_table(uint64_t physical_address)
{
    if (physical_address > UINT64_MAX - vmm_hhdm_offset)
        return 0;

    return (volatile uint64_t*)
        (uintptr_t)(physical_address + vmm_hhdm_offset);
}


// Comprueba si una direccion es canonica de 48 bits
static bool vmm_is_canonical(uint64_t address)
{
    uint64_t upper = address >> 48;
    uint64_t sign = (address >> 47) & 1ULL;

    if (sign)
        return upper == 0xFFFF;

    return upper == 0;

}

// Crea una tabla de paginas nueva
static volatile uint64_t* vmm_create_table(
    uint64_t* physical_address
) {
    uint64_t physical = pmm_alloc_page();

    if (physical == 0)
        return 0;

    volatile uint64_t* table = vmm_get_table(physical);


    if (table == 0) {
        pmm_free_page(physical);
        return 0;
    }


    for (size_t i = 0; i < 512; i++) {
        table[i] = 0;
    }


    *physical_address = physical;

    return table;
}


// Obtiene una tabla existente o crea una nueva
static volatile uint64_t* vmm_get_or_create_table(
    volatile uint64_t* parent,
    uint64_t index,
    uint64_t flags
) {
    uint64_t entry = parent[index];


    if (entry & VMM_PRESENT) {
        if (entry & VMM_HUGE)
            return 0;

        // Actualizamos los permisos del nivel superior
        entry |= VMM_PRESENT | VMM_FLAG_WRITABLE;

        if (flags & VMM_FLAG_USER)
            entry |= VMM_FLAG_USER;

        parent[index] = entry;

        return vmm_get_table(entry & VMM_ADDRESS_MASK);
    }

    uint64_t physical;

    volatile uint64_t* table =
        vmm_create_table(&physical);

    if (table == 0)
        return 0;

    uint64_t parent_flags =
        VMM_PRESENT | VMM_FLAG_WRITABLE;

    
    if (flags & VMM_FLAG_USER)
        parent_flags |= VMM_FLAG_USER;


    parent[index] = physical | parent_flags;

    return table;
}

// Inicializa el administrador de memoria virtual
void vmm_init(uint64_t hhdm_offset)
{
    vmm_hhdm_offset = hhdm_offset;
    vmm_initialized = true;
}

// Comprueba si el VMM fue inicializado
bool vmm_is_initialized(void)
{
    return vmm_initialized;
}

// Devuelve el desplazamiento HHDM
uint64_t vmm_get_hhdm_offset(void)
{
    return vmm_hhdm_offset;
}

// Traduce una direccion virtual a una direccion fisica
bool vmm_translate(
    uint64_t virtual_address,
    uint64_t* physical_address
) {
    if (!vmm_initialized || physical_address == 0)
        return false;

    // Por ahora trabajamos con tablas de cuatro niveles
    uint64_t cr4;

    __asm__ volatile (
        "mov %%cr4, %0"
        : "=r"(cr4)
        );

    // LA57 utiliza cinco niveles
    if (cr4 & (1ULL << 12))
        return false;

    // Obtenemos la tabla PML4 desde CR3
    uint64_t cr3 = vmm_get_cr3();

    uint64_t pml4_address =
        cr3 & VMM_ADDRESS_MASK;

    volatile uint64_t* pml4 =
        vmm_get_table(pml4_address);

    if (pml4 == 0)
        return false;

    // Indices de los cuatro niveles
    uint64_t pml4_index =
        (virtual_address >> 39) & 0x1FF;

    uint64_t pdpt_index =
        (virtual_address >> 30) & 0x1FF;

    uint64_t pd_index =
        (virtual_address >> 21) & 0x1FF;

    uint64_t pt_index =
        (virtual_address >> 12) & 0x1FF;

    // Nivel 4: PML4
    uint64_t pml4_entry = pml4[pml4_index];

    if (!(pml4_entry & VMM_PRESENT))
        return false;

    volatile uint64_t* pdpt =
        vmm_get_table(pml4_entry & VMM_ADDRESS_MASK);

    if (pdpt == 0)
        return false;

    // Nivel 3: PDPT
    uint64_t pdpt_entry = pdpt[pdpt_index];

    if (!(pdpt_entry & VMM_PRESENT))
        return false;

    // Pagina enorme de 1 GiB
    if (pdpt_entry & VMM_HUGE) {
        *physical_address =
            (pdpt_entry & 0x000FFFFFC0000000ULL) |
            (virtual_address & 0x3FFFFFFFULL);

        return true;
    }

    volatile uint64_t* pd =
        vmm_get_table(pdpt_entry & VMM_ADDRESS_MASK);

    if (pd == 0)
        return false;

    // Nivel 2: Page Directory
    uint64_t pd_entry = pd[pd_index];

    if (!(pd_entry & VMM_PRESENT))
        return false;

    // Pagina enorme de 2 MiB
    if (pd_entry & VMM_HUGE) {
        *physical_address =
            (pd_entry & 0x000FFFFFFFE00000ULL) |
            (virtual_address & 0x1FFFFFULL);

        return true;
    }

    volatile uint64_t* pt =
        vmm_get_table(pd_entry & VMM_ADDRESS_MASK);

    if (pt == 0)
        return false;

    // Nivel 1: Page Table
    uint64_t pt_entry = pt[pt_index];

    if (!(pt_entry & VMM_PRESENT))
        return false;

    // Obtenemos la direccion fisica final
    *physical_address =
        (pt_entry & VMM_ADDRESS_MASK) |
        (virtual_address & 0xFFFULL);

    return true;
}




// Crea un mapeo entre una direccion virtual y una fisica
bool vmm_map_page(
    uint64_t virtual_address,
    uint64_t physical_address,
    uint64_t flags
) {
    if (!vmm_initialized)
        return false;

    // Comprobamos las direcciones
    if (!vmm_is_canonical(virtual_address))
        return false;

    if ((virtual_address & 0xFFFULL) != 0)
        return false;

    if ((physical_address & 0xFFFULL) != 0)
        return false;

    if (physical_address & ~VMM_ADDRESS_MASK)
        return false;

    // Comprobamos los permisos permitidos
    uint64_t allowed_flags =
        VMM_FLAG_WRITABLE |
        VMM_FLAG_USER |
        VMM_FLAG_NX;

    if (flags & ~allowed_flags)
        return false;

    // Comprobamos si NX esta habilitado en el procesador
    if (flags & VMM_FLAG_NX) {
        uint32_t low;
        uint32_t high;

        __asm__ volatile (
            "rdmsr"
            : "=a"(low), "=d"(high)
            : "c"(0xC0000080)
            );

        uint64_t efer =
            ((uint64_t)high << 32) | low;

        if (!(efer & (1ULL << 11)))
            return false;
    }

    // Comprobamos que se utilicen cuatro niveles
    uint64_t cr4;

    __asm__ volatile (
        "mov %%cr4, %0"
        : "=r"(cr4)
        );

    if (cr4 & (1ULL << 12))
        return false;

    uint64_t cr3 = vmm_get_cr3();

    volatile uint64_t* pml4 =
        vmm_get_table(cr3 & VMM_ADDRESS_MASK);

    if (pml4 == 0)
        return false;

    // Calculamos los indices
    uint64_t pml4_index =
        (virtual_address >> 39) & 0x1FF;

    uint64_t pdpt_index =
        (virtual_address >> 30) & 0x1FF;

    uint64_t pd_index =
        (virtual_address >> 21) & 0x1FF;

    uint64_t pt_index =
        (virtual_address >> 12) & 0x1FF;

    // Obtenemos o creamos las tablas intermedias
    volatile uint64_t* pdpt =
        vmm_get_or_create_table(
            pml4,
            pml4_index,
            flags
        );

    if (pdpt == 0)
        return false;

    volatile uint64_t* pd =
        vmm_get_or_create_table(
            pdpt,
            pdpt_index,
            flags
        );

    if (pd == 0)
        return false;

    volatile uint64_t* pt =
        vmm_get_or_create_table(
            pd,
            pd_index,
            flags
        );

    if (pt == 0)
        return false;

    // No sobrescribimos una pagina existente
    if (pt[pt_index] & VMM_PRESENT)
        return false;

    // Creamos la entrada final
    pt[pt_index] =
        physical_address |
        VMM_PRESENT |
        (flags & allowed_flags);

    // Invalidamos la traduccion anterior en la TLB
    __asm__ volatile (
        "invlpg (%0)"
        :
    : "r"(virtual_address)
        : "memory"
        );

    return true;
}
