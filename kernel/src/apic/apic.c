#include "apic.h"

#define MADT_FIXED_SIZE (ACPI_SDT_HEADER_SIZE + 8u)
#define MADT_TYPE_LOCAL_APIC 0u
#define MADT_TYPE_IO_APIC 1u
#define MADT_TYPE_INTERRUPT_OVERRIDE 2u
#define MADT_TYPE_LOCAL_APIC_OVERRIDE 5u
#define MADT_TYPE_LOCAL_X2APIC 9u

static uint32_t read_u32(const uint8_t *p) {
    return (uint32_t)p[0] |
        ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) |
        ((uint32_t)p[3] << 24);
}

static uint64_t read_u64(const uint8_t *p) {
    return (uint64_t)read_u32(p) | ((uint64_t)read_u32(p + 4) << 32);
}

static uint16_t read_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static bool sig_is_madt(const char signature[4]) {
    return signature[0] == 'A' && signature[1] == 'P' &&
        signature[2] == 'I' && signature[3] == 'C';
}

static bool is_page_aligned(uint64_t address) {
    return address != 0 && (address & 0xfffu) == 0;
}

static bool append_processor(struct apic_topology *topology,
                             uint32_t uid, uint32_t apic_id,
                             uint32_t flags, bool x2apic) {
    /* Retain enabled and online-capable processors; skip permanently offline. */
    if ((flags & 3u) == 0) return true;
    if (topology->processor_count == APIC_MAX_PROCESSORS) return false;
    for (size_t i = 0; i < topology->processor_count; ++i) {
        if (topology->processors[i].apic_id == apic_id ||
            topology->processors[i].processor_uid == uid) {
            return false;
        }
    }
    struct apic_processor *processor =
        &topology->processors[topology->processor_count++];
    processor->processor_uid = uid;
    processor->apic_id = apic_id;
    processor->flags = flags;
    processor->x2apic = x2apic;
    return true;
}

static bool append_ioapic(struct apic_topology *topology,
                          uint8_t id, uint32_t address, uint32_t gsi_base) {
    if (!is_page_aligned(address) ||
        topology->ioapic_count == APIC_MAX_IOAPICS) return false;
    for (size_t i = 0; i < topology->ioapic_count; ++i) {
        if (topology->ioapics[i].id == id ||
            topology->ioapics[i].address == address ||
            topology->ioapics[i].gsi_base == gsi_base) return false;
    }
    struct apic_ioapic *ioapic = &topology->ioapics[topology->ioapic_count++];
    ioapic->id = id;
    ioapic->address = address;
    ioapic->gsi_base = gsi_base;
    return true;
}

static bool append_override(struct apic_topology *topology,
                            uint8_t bus, uint8_t source, uint32_t gsi,
                            uint16_t flags) {
    if (topology->interrupt_override_count == APIC_MAX_ISOS) return false;
    for (size_t i = 0; i < topology->interrupt_override_count; ++i) {
        const struct apic_interrupt_override *iso =
            &topology->interrupt_overrides[i];
        if (iso->bus == bus && iso->source_irq == source) return false;
    }
    struct apic_interrupt_override *iso =
        &topology->interrupt_overrides[topology->interrupt_override_count++];
    iso->bus = bus;
    iso->source_irq = source;
    iso->gsi = gsi;
    iso->flags = flags;
    return true;
}

bool apic_madt_parse(const struct acpi_sdt_header *madt,
                     struct apic_topology *topology) {
    if (madt == NULL || topology == NULL ||
        madt->length < MADT_FIXED_SIZE ||
        madt->length > ACPI_MAX_SDT_LENGTH ||
        !sig_is_madt(madt->signature) ||
        !acpi_sdt_validate(madt, madt->length)) return false;

    const uint8_t *bytes = (const uint8_t *)madt;
    struct apic_topology parsed = {0};
    parsed.local_apic_address = read_u32(bytes + ACPI_SDT_HEADER_SIZE);
    parsed.madt_flags = read_u32(bytes + ACPI_SDT_HEADER_SIZE + 4);
    bool has_address_override = false;

    size_t offset = MADT_FIXED_SIZE;
    while (offset < madt->length) {
        size_t remaining = (size_t)madt->length - offset;
        if (remaining < 2) return false;
        uint8_t type = bytes[offset];
        uint8_t length = bytes[offset + 1];
        if (length < 2 || length > remaining) return false;
        const uint8_t *entry = bytes + offset;

        switch (type) {
        case MADT_TYPE_LOCAL_APIC:
            if (length < 8 || !append_processor(
                    &parsed, entry[2], entry[3], read_u32(entry + 4), false)) {
                return false;
            }
            break;
        case MADT_TYPE_IO_APIC:
            if (length < 12 || !append_ioapic(
                    &parsed, entry[2], read_u32(entry + 4),
                    read_u32(entry + 8))) return false;
            break;
        case MADT_TYPE_INTERRUPT_OVERRIDE:
            if (length < 10 || !append_override(
                    &parsed, entry[2], entry[3], read_u32(entry + 4),
                    read_u16(entry + 8))) return false;
            break;
        case MADT_TYPE_LOCAL_APIC_OVERRIDE:
            if (length < 12 || has_address_override) return false;
            parsed.local_apic_address = read_u64(entry + 4);
            has_address_override = true;
            break;
        case MADT_TYPE_LOCAL_X2APIC:
            if (length < 16 || !append_processor(
                    &parsed, read_u32(entry + 12), read_u32(entry + 4),
                    read_u32(entry + 8), true)) return false;
            break;
        default:
            /* Unknown MADT records can be skipped using their length field. */
            break;
        }
        offset += length;
    }

    if (offset != madt->length || !is_page_aligned(parsed.local_apic_address)) {
        return false;
    }
    *topology = parsed;
    return true;
}

bool apic_madt_init_from_acpi(struct apic_topology *topology) {
    const struct acpi_sdt_header *madt = acpi_find_limine_table("APIC");
    return madt != NULL && apic_madt_parse(madt, topology);
}
