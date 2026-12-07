#include <stdio.h>
#include <string.h>
#include "../src/acpi/acpi.h"

static unsigned failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    ++failures; } } while (0)

static uint8_t checksum(const void *data, size_t length) {
    const uint8_t *p = data;
    uint8_t sum = 0;
    for (size_t i = 0; i < length; ++i) sum = (uint8_t)(sum + p[i]);
    return (uint8_t)(0u - sum);
}

struct test_table {
    struct acpi_sdt_header header;
    uint64_t entries[2];
} __attribute__((packed));

static void test_rsdp_v1(void) {
    struct acpi_rsdp_v1 rsdp = {0};
    memcpy(rsdp.signature, ACPI_RSDP_SIGNATURE, 8);
    memcpy(rsdp.oem_id, "NEXOS ", 6);
    rsdp.checksum = checksum(&rsdp, sizeof(rsdp));
    CHECK(acpi_rsdp_validate(&rsdp, sizeof(rsdp)));
    CHECK(!acpi_rsdp_validate(&rsdp, sizeof(rsdp) - 1));
    rsdp.signature[0] ^= 1;
    CHECK(!acpi_rsdp_validate(&rsdp, sizeof(rsdp)));
}

static void test_rsdp_v2(void) {
    struct acpi_rsdp_v2 rsdp = {0};
    memcpy(rsdp.first.signature, ACPI_RSDP_SIGNATURE, 8);
    rsdp.first.revision = 2;
    rsdp.length = sizeof(rsdp);
    rsdp.first.checksum = checksum(&rsdp.first, sizeof(rsdp.first));
    rsdp.extended_checksum = checksum(&rsdp, sizeof(rsdp));
    CHECK(acpi_rsdp_validate(&rsdp, sizeof(rsdp)));
    CHECK(!acpi_rsdp_validate(&rsdp, sizeof(rsdp) - 1));
    rsdp.length++;
    CHECK(!acpi_rsdp_validate(&rsdp, sizeof(rsdp)));
}

static void set_table(struct acpi_sdt_header *table, const char signature[4],
                      uint32_t length) {
    memset(table, 0, length);
    memcpy(table->signature, signature, 4);
    table->length = length;
    table->revision = 1;
    table->checksum = checksum(table, length);
}

static void make_rsdp_v2(struct acpi_rsdp_v2 *rsdp, uint64_t xsdt_address) {
    memset(rsdp, 0, sizeof(*rsdp));
    memcpy(rsdp->first.signature, ACPI_RSDP_SIGNATURE, 8);
    rsdp->first.revision = 2;
    rsdp->length = sizeof(*rsdp);
    rsdp->xsdt_address = xsdt_address;
    rsdp->first.checksum = checksum(&rsdp->first, sizeof(rsdp->first));
    rsdp->extended_checksum = checksum(rsdp, sizeof(*rsdp));
}

static void test_xsdt_lookup(void) {
    struct acpi_sdt_header child;
    set_table(&child, "TEST", sizeof(child));
    struct test_table root = {0};
    memcpy(root.header.signature, ACPI_XSDT_SIGNATURE, 4);
    root.header.length = sizeof(root.header) + sizeof(uint64_t);
    root.entries[0] = (uint64_t)(uintptr_t)&child;
    root.header.checksum = checksum(&root, root.header.length);
    struct acpi_rsdp_v2 rsdp;
    make_rsdp_v2(&rsdp, (uint64_t)(uintptr_t)&root);

    struct acpi_context context = {0};
    CHECK(acpi_init(&context, &rsdp, sizeof(rsdp), 0));
    CHECK(context.uses_xsdt);
    CHECK(acpi_find_table(&context, "TEST") == &child);
    CHECK(acpi_find_table(&context, "APIC") == NULL);
    CHECK(!acpi_sdt_validate(&child, sizeof(child) - 1));
}

static void test_malformed_root_rejected(void) {
    struct test_table root = {0};
    memcpy(root.header.signature, ACPI_XSDT_SIGNATURE, 4);
    root.header.length = sizeof(root.header) + 1;
    root.header.checksum = checksum(&root, root.header.length);
    struct acpi_rsdp_v2 rsdp;
    make_rsdp_v2(&rsdp, (uint64_t)(uintptr_t)&root);
    struct acpi_context context = {0};
    CHECK(!acpi_init(&context, &rsdp, sizeof(rsdp), 0));
}

int main(void) {
    test_rsdp_v1();
    test_rsdp_v2();
    test_xsdt_lookup();
    test_malformed_root_rejected();
    if (failures != 0) return 1;
    puts("ACPI validation and root-table tests passed");
    return 0;
}
