#ifndef ACPI_H
#define ACPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ACPI_RSDP_SIGNATURE "RSD PTR "
#define ACPI_RSDT_SIGNATURE "RSDT"
#define ACPI_XSDT_SIGNATURE "XSDT"
#define ACPI_SDT_HEADER_SIZE 36u
#define ACPI_MAX_RSDP_LENGTH 4096u
#define ACPI_MAX_SDT_LENGTH (1024u * 1024u)

struct acpi_rsdp_v1 {
    char signature[8];
    uint8_t checksum;
    char oem_id[6];
    uint8_t revision;
    uint32_t rsdt_address;
} __attribute__((packed));

struct acpi_rsdp_v2 {
    struct acpi_rsdp_v1 first;
    uint32_t length;
    uint64_t xsdt_address;
    uint8_t extended_checksum;
    uint8_t reserved[3];
} __attribute__((packed));

struct acpi_sdt_header {
    char signature[4];
    uint32_t length;
    uint8_t revision;
    uint8_t checksum;
    char oem_id[6];
    char oem_table_id[8];
    uint32_t oem_revision;
    uint32_t creator_id;
    uint32_t creator_revision;
} __attribute__((packed));

struct acpi_context {
    const struct acpi_sdt_header *root_table;
    uint64_t hhdm_offset;
    bool uses_xsdt;
};

bool acpi_rsdp_validate(const void *rsdp, size_t available_bytes);
bool acpi_sdt_validate(const struct acpi_sdt_header *table,
                       size_t available_bytes);

/* RSDP must be mapped. ACPI table addresses are mapped using hhdm_offset. */
bool acpi_init(struct acpi_context *context, const void *rsdp,
               size_t rsdp_available_bytes, uint64_t hhdm_offset);

/* Signature is exactly four bytes. Returned table is mapped and checksum-valid. */
const struct acpi_sdt_header *acpi_find_table(
    const struct acpi_context *context, const char signature[4]);

/* Initialize and query the context obtained through Limine. */
bool acpi_init_from_limine(uint64_t hhdm_offset);
const struct acpi_context *acpi_limine_context(void);
const struct acpi_sdt_header *acpi_find_limine_table(
    const char signature[4]);

#endif
