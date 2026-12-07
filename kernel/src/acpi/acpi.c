#include "acpi.h"

static void copy_bytes(void *destination, const void *source, size_t length) {
    uint8_t *dst = (uint8_t *)destination;
    const uint8_t *src = (const uint8_t *)source;
    for (size_t i = 0; i < length; ++i) dst[i] = src[i];
}

static bool checksum_is_zero(const uint8_t *bytes, size_t length) {
    uint8_t sum = 0;
    for (size_t i = 0; i < length; ++i) sum = (uint8_t)(sum + bytes[i]);
    return sum == 0;
}

bool acpi_rsdp_validate(const void *rsdp, size_t available_bytes) {
    if (rsdp == NULL || available_bytes < sizeof(struct acpi_rsdp_v1)) {
        return false;
    }
    const struct acpi_rsdp_v1 *v1 = (const struct acpi_rsdp_v1 *)rsdp;
    static const uint8_t signature[8] = {
        0x52, 0x53, 0x44, 0x20, 0x50, 0x54, 0x52, 0x20
    };
    for (size_t i = 0; i < sizeof(signature); ++i) {
        if ((uint8_t)v1->signature[i] != signature[i]) return false;
    }
    if (!checksum_is_zero((const uint8_t *)rsdp, sizeof(*v1))) return false;
    if (v1->revision < 2) return true;

    if (available_bytes < sizeof(struct acpi_rsdp_v2)) return false;
    const struct acpi_rsdp_v2 *v2 = (const struct acpi_rsdp_v2 *)rsdp;
    if (v2->length < sizeof(*v2) || v2->length > ACPI_MAX_RSDP_LENGTH ||
        v2->length > available_bytes) return false;
    return checksum_is_zero((const uint8_t *)rsdp, v2->length);
}

bool acpi_sdt_validate(const struct acpi_sdt_header *table,
                       size_t available_bytes) {
    if (table == NULL || available_bytes < sizeof(*table)) return false;
    if (table->length < sizeof(*table) ||
        table->length > ACPI_MAX_SDT_LENGTH ||
        table->length > available_bytes) {
        return false;
    }
    return checksum_is_zero((const uint8_t *)table, table->length);
}

static const struct acpi_sdt_header *physical_to_virtual(
    uint64_t physical_address, uint64_t hhdm_offset) {
    if (physical_address == 0 || physical_address > UINT64_MAX - hhdm_offset) {
        return NULL;
    }
    return (const struct acpi_sdt_header *)(uintptr_t)(
        physical_address + hhdm_offset);
}

static bool signature_equals(const char actual[4], const char expected[4]) {
    for (size_t i = 0; i < 4; ++i) {
        if (actual[i] != expected[i]) return false;
    }
    return true;
}

bool acpi_init(struct acpi_context *context, const void *rsdp,
               size_t rsdp_available_bytes, uint64_t hhdm_offset) {
    if (context == NULL || !acpi_rsdp_validate(rsdp, rsdp_available_bytes)) {
        return false;
    }
    const struct acpi_rsdp_v1 *v1 = (const struct acpi_rsdp_v1 *)rsdp;
    uint64_t root_address = v1->rsdt_address;
    bool use_xsdt = false;
    if (v1->revision >= 2) {
        const struct acpi_rsdp_v2 *v2 = (const struct acpi_rsdp_v2 *)rsdp;
        if (v2->xsdt_address != 0) {
            root_address = v2->xsdt_address;
            use_xsdt = true;
        }
    }
    if (root_address == 0) return false;

    const struct acpi_sdt_header *root =
        physical_to_virtual(root_address, hhdm_offset);
    if (root == NULL || root->length < sizeof(*root) ||
        !acpi_sdt_validate(root, root->length)) return false;

    const char *expected_signature = use_xsdt
        ? ACPI_XSDT_SIGNATURE : ACPI_RSDT_SIGNATURE;
    if (!signature_equals(root->signature, expected_signature)) return false;

    size_t entry_width = use_xsdt ? sizeof(uint64_t) : sizeof(uint32_t);
    if (((size_t)root->length - sizeof(*root)) % entry_width != 0) return false;
    context->root_table = root;
    context->hhdm_offset = hhdm_offset;
    context->uses_xsdt = use_xsdt;
    return true;
}

const struct acpi_sdt_header *acpi_find_table(
    const struct acpi_context *context, const char signature[4]) {
    if (context == NULL || context->root_table == NULL || signature == NULL) {
        return NULL;
    }
    const struct acpi_sdt_header *root = context->root_table;
    if (root->length < sizeof(*root) ||
        !acpi_sdt_validate(root, root->length)) return NULL;

    size_t entry_width = context->uses_xsdt
        ? sizeof(uint64_t) : sizeof(uint32_t);
    size_t entries_size = (size_t)root->length - sizeof(*root);
    if (entries_size % entry_width != 0) return NULL;
    const uint8_t *entries = (const uint8_t *)root + sizeof(*root);
    size_t count = entries_size / entry_width;

    for (size_t i = 0; i < count; ++i) {
        uint64_t address;
        if (context->uses_xsdt) {
            uint64_t entry;
            copy_bytes(&entry, entries + i * entry_width, sizeof(entry));
            address = entry;
        } else {
            uint32_t entry;
            copy_bytes(&entry, entries + i * entry_width, sizeof(entry));
            address = entry;
        }
        const struct acpi_sdt_header *table =
            physical_to_virtual(address, context->hhdm_offset);
        if (table != NULL && table->length >= sizeof(*table) &&
            acpi_sdt_validate(table, table->length) &&
            signature_equals(table->signature, signature)) return table;
    }
    return NULL;
}


