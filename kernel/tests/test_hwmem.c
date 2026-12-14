#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/hwmem/hwmem.h"

void rust_eh_personality(void) {}

struct mock {
    _Alignas(4096) uint8_t mmio[8192];
    _Alignas(4096) uint8_t dma[4096];
    uint64_t dma_phys;
    unsigned maps, unmaps, allocs, frees;
    unsigned lock_depth, lock_calls, unlock_calls;
    bool lock_error;
    bool fail_unmap, fail_free;
    uint32_t seen_cache;
};

static void lock_cb(void *ctx) {
    struct mock *m = ctx;
    if (m->lock_depth != 0) m->lock_error = true;
    ++m->lock_depth;
    ++m->lock_calls;
}
static void unlock_cb(void *ctx) {
    struct mock *m = ctx;
    if (m->lock_depth != 1) m->lock_error = true;
    --m->lock_depth;
    ++m->unlock_calls;
}

static bool map_cb(void *ctx, uint64_t phys, size_t size, uint32_t cache, void **out) {
    struct mock *m = ctx;
    if (m->lock_depth != 1) m->lock_error = true;
    if (phys != 0xfee00000 || size != 4096 || cache > HWMEM_CACHE_WB) return false;
    m->seen_cache = cache;
    ++m->maps;
    *out = m->mmio;
    return true;
}

static bool unmap_cb(void *ctx, void *base, size_t size) {
    struct mock *m = ctx;
    if (m->lock_depth != 1) m->lock_error = true;
    if (base != m->mmio || size != 4096) return false;
    ++m->unmaps;
    return !m->fail_unmap;
}

static bool alloc_cb(void *ctx, size_t size, size_t align, uint64_t max,
                     uint64_t boundary, void **out_v, uint64_t *out_p) {
    struct mock *m = ctx;
    if (m->lock_depth != 1) m->lock_error = true;
    (void)align; (void)max; (void)boundary;
    if (size > sizeof(m->dma)) return false;
    ++m->allocs;
    *out_v = m->dma;
    *out_p = m->dma_phys;
    return true;
}

static bool free_cb(void *ctx, void *virt, uint64_t phys, size_t size) {
    struct mock *m = ctx;
    if (m->lock_depth != 1) m->lock_error = true;
    if (virt != m->dma || phys != m->dma_phys || size > sizeof(m->dma)) return false;
    ++m->frees;
    return !m->fail_free;
}

int main(void) {
    static _Alignas(16) uint8_t storage[4096];
    struct mock m = { .dma_phys = 0x2000 };
    const struct hwmem_platform_ops ops = {
        lock_cb, unlock_cb, map_cb, unmap_cb, alloc_cb, free_cb
    };
    if (hwmem_service_state_size() > sizeof(storage) ||
        (uintptr_t)storage % hwmem_service_state_alignment() != 0) return 1;
    if (!hwmem_service_init(storage, sizeof(storage), &ops, &m)) return 2;

    struct hwmem_mmio_region region = {0};
    if (!hwmem_mmio_map(storage, 0xfee00018, 32, HWMEM_CACHE_UC, &region)) return 3;
    if (region.physical_address != 0xfee00018 || region.mapped_physical_base != 0xfee00000 ||
        region.offset != 0x18 || region.mapped_size != 4096 ||
        region.virtual_address != m.mmio + 0x18 || m.seen_cache != HWMEM_CACHE_UC) return 4;
    if (hwmem_mmio_unmap(storage, region.handle + 1000)) return 5;
    m.fail_unmap = true;
    if (hwmem_mmio_unmap(storage, region.handle)) return 6;
    m.fail_unmap = false;
    if (!hwmem_mmio_unmap(storage, region.handle) ||
        hwmem_mmio_unmap(storage, region.handle) || m.unmaps != 2) return 7;

    uint64_t handles[32];
    for (unsigned i = 0; i < 32; ++i) {
        if (!hwmem_mmio_map(storage, 0xfee00000, 4096, HWMEM_CACHE_UC, &region)) return 8;
        handles[i] = region.handle;
    }
    unsigned maps_at_capacity = m.maps;
    if (hwmem_mmio_map(storage, 0xfee00000, 4096, HWMEM_CACHE_UC, &region) ||
        m.maps != maps_at_capacity) return 9;
    for (unsigned i = 0; i < 32; ++i) {
        if (!hwmem_mmio_unmap(storage, handles[i])) return 10;
    }

    if (hwmem_mmio_map(storage, UINT64_MAX - 7, 16, HWMEM_CACHE_UC, &region)) return 11;
    if (hwmem_mmio_map(storage, 0xfee00000, 8, 99, &region)) return 12;

    struct hwmem_dma_buffer dma = {0};
    if (!hwmem_dma_alloc(storage, 1024, 64, UINT64_MAX, 4096, &dma)) return 13;
    if (dma.virtual_address != m.dma || dma.physical_address != m.dma_phys || dma.size != 1024) return 14;
    if (hwmem_dma_free(storage, dma.handle + 1000) || !hwmem_dma_free(storage, dma.handle) ||
        hwmem_dma_free(storage, dma.handle)) return 15;

    m.dma_phys = 0x2ff0;
    if (hwmem_dma_alloc(storage, 32, 16, UINT64_MAX, 4096, &dma) || m.frees != 2) return 16;
    m.fail_free = true;
    if (hwmem_dma_alloc(storage, 32, 16, UINT64_MAX, 4096, &dma)) return 17;
    if (hwmem_retry_cleanup(storage)) return 18;
    m.fail_free = false;
    if (!hwmem_retry_cleanup(storage)) return 19;
    if (hwmem_dma_alloc(storage, 64, 16, 0x2fff, 0, &dma)) return 20;
    if (m.lock_error || m.lock_depth != 0 || m.lock_calls != m.unlock_calls) return 21;

    puts("MMIO/DMA Rust service mock tests passed");
    return 0;
}
