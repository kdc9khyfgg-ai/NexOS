#ifndef NEXOS_HWMEM_H
#define NEXOS_HWMEM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HWMEM_CACHE_UC 0u
#define HWMEM_CACHE_WC 1u
#define HWMEM_CACHE_WT 2u
#define HWMEM_CACHE_WB 3u

/* Backend callbacks must be non-reentrant with respect to this service. A
 * callback returning false must not leave a resource owned by the service.
 * lock/unlock serialize all calls. A successful DMA allocation must be
 * virtually and physically aligned, contiguous, and satisfy the limits. */
struct hwmem_platform_ops {
    void (*lock)(void *context);
    void (*unlock)(void *context);
    bool (*mmio_map)(void *context, uint64_t page_aligned_phys,
                     size_t page_rounded_size, uint32_t cache_policy,
                     void **out_mapping_base);
    bool (*mmio_unmap)(void *context, void *mapping_base, size_t mapped_size);
    bool (*dma_alloc)(void *context, size_t size, size_t alignment,
                      uint64_t max_address_inclusive, uint64_t boundary,
                      void **out_virtual, uint64_t *out_physical);
    bool (*dma_free)(void *context, void *virtual_address,
                     uint64_t physical_address, size_t size);
};

struct hwmem_mmio_region {
    uint64_t handle;
    void *virtual_address; /* mapping_base + offset */
    void *mapping_base;
    uint64_t physical_address; /* exact requested address */
    uint64_t mapped_physical_base;
    size_t requested_size;
    size_t mapped_size;
    size_t offset;
};

struct hwmem_dma_buffer {
    uint64_t handle;
    void *virtual_address;
    uint64_t physical_address;
    size_t size;
};

size_t hwmem_service_state_size(void);
size_t hwmem_service_state_alignment(void);
bool hwmem_service_init(void *storage, size_t storage_size,
                        const struct hwmem_platform_ops *ops, void *context);

/* Cache policy selection is delegated to the backend. Uncached device MMIO
 * should request UC; mapping succeeds only if the backend implements it. */
bool hwmem_mmio_map(void *service, uint64_t physical_address, size_t size,
                    uint32_t cache_policy, struct hwmem_mmio_region *out);
bool hwmem_mmio_unmap(void *service, uint64_t handle);

/* max_address is inclusive; use UINT64_MAX for no address limit.
 * boundary=0 disables boundary restrictions; otherwise it must be a power of
 * two and the allocation must not cross that physical boundary. */
bool hwmem_dma_alloc(void *service, size_t size, size_t alignment,
                     uint64_t max_address, uint64_t boundary,
                     struct hwmem_dma_buffer *out);
bool hwmem_dma_free(void *service, uint64_t handle);

/* Retries cleanup for backend resources whose first cleanup attempt failed. */
bool hwmem_retry_cleanup(void *service);

#endif
