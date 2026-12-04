#ifndef VMM_H
#define VMM_H

#include <stdint.h>
#include <stdbool.h>

#define VMM_PAGE_SIZE 4096ULL

#define VMM_FLAG_PRESENT  (1ULL << 0)
#define VMM_FLAG_WRITABLE (1ULL << 1)
#define VMM_FLAG_USER     (1ULL << 2)
#define VMM_FLAG_NX       (1ULL << 63)

void vmm_init(uint64_t hhdm_offset);

bool vmm_is_initialized(void);

uint64_t vmm_get_hhdm_offset(void);

uint64_t vmm_get_cr3(void);

bool vmm_translate(
    uint64_t virtual_address,
    uint64_t* physical_address
);

#endif