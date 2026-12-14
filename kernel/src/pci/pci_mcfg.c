#include "pci.h"
#include "../acpi/acpi.h"

#define MCFG_FIXED_LENGTH 44u
#define MCFG_ENTRY_LENGTH 16u
#define ECAM_BUS_BYTES (1ull << 20)

static uint16_t load16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t load32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t load64(const uint8_t *p) {
    return (uint64_t)load32(p) | ((uint64_t)load32(p + 4) << 32);
}
static bool zero_bytes(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i) if (p[i] != 0) return false;
    return true;
}
static bool region_bytes(const struct pci_ecam_region *r, uint64_t *bytes) {
    if (r == NULL || bytes == NULL || r->start_bus > r->end_bus ||
        (r->base_address & (ECAM_BUS_BYTES - 1)) != 0) return false;
    *bytes = ((uint64_t)r->end_bus - r->start_bus + 1) * ECAM_BUS_BYTES;
    return r->base_address <= UINT64_MAX - *bytes;
}

bool pci_mcfg_parse(const struct acpi_sdt_header *mcfg,
                    struct pci_ecam_region *regions, size_t capacity,
                    size_t *region_count) {
    if (region_count == NULL) return false;
    *region_count = 0;
    if (mcfg == NULL || mcfg->length < MCFG_FIXED_LENGTH ||
        mcfg->length > ACPI_MAX_SDT_LENGTH ||
        mcfg->signature[0] != 'M' || mcfg->signature[1] != 'C' ||
        mcfg->signature[2] != 'F' || mcfg->signature[3] != 'G' ||
        !acpi_sdt_validate(mcfg, mcfg->length)) return false;
    const uint8_t *bytes = (const uint8_t *)mcfg;
    if (!zero_bytes(bytes + ACPI_SDT_HEADER_SIZE, 8)) return false;
    size_t payload = (size_t)mcfg->length - MCFG_FIXED_LENGTH;
    if (payload == 0 || payload % MCFG_ENTRY_LENGTH != 0) return false;
    size_t count = payload / MCFG_ENTRY_LENGTH;
    if (regions == NULL || count > capacity) return false;

    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = bytes + MCFG_FIXED_LENGTH + i * MCFG_ENTRY_LENGTH;
        struct pci_ecam_region r = {
            .base_address = load64(p), .segment_group = load16(p + 8),
            .start_bus = p[10], .end_bus = p[11]
        };
        uint64_t span;
        if (!region_bytes(&r, &span) || !zero_bytes(p + 12, 4)) return false;
        uint64_t end = r.base_address + span;
        for (size_t j = 0; j < i; ++j) {
            uint64_t old_span;
            if (!region_bytes(&regions[j], &old_span)) return false;
            uint64_t old_end = regions[j].base_address + old_span;
            bool bus_overlap = r.segment_group == regions[j].segment_group &&
                r.start_bus <= regions[j].end_bus &&
                regions[j].start_bus <= r.end_bus;
            bool addr_overlap = r.base_address < old_end &&
                regions[j].base_address < end;
            if (bus_overlap || addr_overlap) return false;
        }
        regions[i] = r;
    }
    *region_count = count;
    return true;
}

const struct pci_ecam_region *pci_mcfg_find_region(
    const struct pci_ecam_region *regions, size_t count,
    uint16_t segment, uint8_t bus) {
    if (regions == NULL) return NULL;
    for (size_t i = 0; i < count; ++i) {
        const struct pci_ecam_region *r = &regions[i];
        if (r->segment_group == segment && bus >= r->start_bus &&
            bus <= r->end_bus) return r;
    }
    return NULL;
}
