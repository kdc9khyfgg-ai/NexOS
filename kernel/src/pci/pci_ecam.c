#include "pci.h"

#define ECAM_BUS_BYTES (1ull << 20)

static uint64_t region_bytes(const struct pci_ecam_region *r) {
    return ((uint64_t)r->end_bus - r->start_bus + 1) * ECAM_BUS_BYTES;
}

static const struct pci_ecam_window *find_window(
    const struct pci_ecam_context *ctx, uint8_t bus) {
    for (size_t i = 0; i < ctx->window_count; ++i) {
        const struct pci_ecam_window *w = &ctx->windows[i];
        if (bus >= w->region.start_bus && bus <= w->region.end_bus) return w;
    }
    return NULL;
}

static bool get_register(const struct pci_ecam_context *ctx,
                         uint8_t bus, uint8_t dev, uint8_t fn,
                         uint16_t offset, uint8_t width,
                         volatile uint8_t **out) {
    if (ctx == NULL || out == NULL || dev >= 32 || fn >= 8 ||
        (width != 1 && width != 2 && width != 4) || offset % width != 0 ||
        offset > PCI_EXT_CONFIG_SPACE_SIZE - width) return false;
    const struct pci_ecam_window *w = find_window(ctx, bus);
    if (w == NULL) return false;
    uint64_t rel = ((uint64_t)(bus - w->region.start_bus) << 20) |
        ((uint64_t)dev << 15) | ((uint64_t)fn << 12) | offset;
    if (rel > w->mapped_bytes || width > w->mapped_bytes - (size_t)rel) {
        return false;
    }
    *out = w->mapped_base + (size_t)rel;
    return true;
}

static bool ecam_read(void *context, uint8_t bus, uint8_t dev, uint8_t fn,
                      uint16_t offset, uint8_t width, uint32_t *value) {
    volatile uint8_t *p;
    if (value == NULL || !get_register(context, bus, dev, fn, offset, width, &p)) {
        return false;
    }
    __asm__ volatile ("" ::: "memory");
    uint32_t result = 0;
    for (uint8_t i = 0; i < width; ++i) result |= (uint32_t)p[i] << (8u * i);
    __asm__ volatile ("" ::: "memory");
    *value = result;
    return true;
}

static bool ecam_write(void *context, uint8_t bus, uint8_t dev, uint8_t fn,
                       uint16_t offset, uint8_t width, uint32_t value) {
    volatile uint8_t *p;
    if (!get_register(context, bus, dev, fn, offset, width, &p)) return false;
    __asm__ volatile ("" ::: "memory");
    for (uint8_t i = 0; i < width; ++i) p[i] = (uint8_t)(value >> (8u * i));
    __asm__ volatile ("" ::: "memory");
    return true;
}

bool pci_ecam_init(struct pci_config_access *access,
                   struct pci_ecam_context *context,
                   const struct pci_ecam_window *windows, size_t count,
                   uint16_t segment) {
    if (access == NULL || context == NULL || windows == NULL || count == 0) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const struct pci_ecam_window *w = &windows[i];
        const struct pci_ecam_region *r = &w->region;
        if (w->mapped_base == NULL || r->segment_group != segment ||
            r->start_bus > r->end_bus ||
            (r->base_address & (ECAM_BUS_BYTES - 1)) != 0 ||
            r->base_address > UINT64_MAX - region_bytes(r) ||
            w->mapped_bytes < region_bytes(r)) return false;
        for (size_t j = 0; j < i; ++j) {
            const struct pci_ecam_region *o = &windows[j].region;
            bool bus_overlap = r->start_bus <= o->end_bus &&
                o->start_bus <= r->end_bus;
            bool addr_overlap = r->base_address < o->base_address + region_bytes(o) &&
                o->base_address < r->base_address + region_bytes(r);
            if (bus_overlap || addr_overlap) return false;
        }
    }
    context->windows = windows;
    context->window_count = count;
    context->segment_group = segment;
    access->read = ecam_read;
    access->write = ecam_write;
    access->context = context;
    access->config_space_size = PCI_EXT_CONFIG_SPACE_SIZE;
    access->segment_group = segment;
    return true;
}

