#ifndef APIC_H
#define APIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../acpi/acpi.h"

#define APIC_MAX_PROCESSORS 256u
#define APIC_MAX_IOAPICS 16u
#define APIC_MAX_ISOS 32u

struct apic_processor {
    uint32_t processor_uid;
    uint32_t apic_id;
    uint32_t flags;
    bool x2apic;
};

struct apic_ioapic {
    uint8_t id;
    uint32_t address;
    uint32_t gsi_base;
};

struct apic_interrupt_override {
    uint8_t bus;
    uint8_t source_irq;
    uint32_t gsi;
    uint16_t flags;
};

struct apic_topology {
    uint64_t local_apic_address;
    uint32_t madt_flags;
    size_t processor_count;
    struct apic_processor processors[APIC_MAX_PROCESSORS];
    size_t ioapic_count;
    struct apic_ioapic ioapics[APIC_MAX_IOAPICS];
    size_t interrupt_override_count;
    struct apic_interrupt_override interrupt_overrides[APIC_MAX_ISOS];
};

/* Parse a validated-or-untrusted MADT into a bounded topology result. */
bool apic_madt_parse(const struct acpi_sdt_header *madt,
                     struct apic_topology *topology);

/* Parse the APIC/MADT table from the initialized ACPI Limine context. */
bool apic_madt_init_from_acpi(struct apic_topology *topology);

#endif
