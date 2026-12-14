#include <stdio.h>
#include <string.h>
#include "../src/pci/pci.h"
#include "../src/acpi/acpi.h"

#define MCFG_CAPACITY 4u
#define ECAM_BYTES (1u << 20)
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    ++failures; } } while (0)

static unsigned failures;
static uint8_t mcfg_bytes[44 + 2 * 16] __attribute__((aligned(8)));
static uint8_t ecam_memory[ECAM_BYTES] __attribute__((aligned(4096)));

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
    for (size_t i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i));
}
static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32));
}
static uint8_t checksum(const uint8_t *p, size_t n) {
    uint8_t sum = 0;
    for (size_t i = 0; i < n; ++i) sum = (uint8_t)(sum + p[i]);
    return (uint8_t)(0u - sum);
}

static void write_mcfg_entry(uint8_t *p, uint64_t base, uint16_t segment,
                             uint8_t first, uint8_t last) {
    put64(p, base); put16(p + 8, segment); p[10] = first; p[11] = last;
    memset(p + 12, 0, 4);
}

static struct acpi_sdt_header *make_mcfg(unsigned count) {
    memset(mcfg_bytes, 0, sizeof(mcfg_bytes));
    memcpy(mcfg_bytes, "MCFG", 4);
    put32(mcfg_bytes + 4, 44 + count * 16);
    mcfg_bytes[8] = 1;
    if (count > 0) write_mcfg_entry(mcfg_bytes + 44,
                                    0xe0000000u, 0, 0, 63);
    if (count > 1) write_mcfg_entry(mcfg_bytes + 60,
                                    0xe4000000u, 0, 64, 127);
    mcfg_bytes[9] = checksum(mcfg_bytes, 44 + count * 16);
    return (struct acpi_sdt_header *)mcfg_bytes;
}

static void test_mcfg_parse_and_lookup(void) {
    struct pci_ecam_region regions[MCFG_CAPACITY];
    size_t count = 0;
    CHECK(pci_mcfg_parse(make_mcfg(2), regions, MCFG_CAPACITY, &count));
    CHECK(count == 2);
    CHECK(regions[0].base_address == 0xe0000000u);
    CHECK(regions[1].start_bus == 64);
    CHECK(pci_mcfg_find_region(regions, count, 0, 70) == &regions[1]);
    CHECK(pci_mcfg_find_region(regions, count, 1, 70) == NULL);
    CHECK(pci_mcfg_find_region(regions, count, 0, 200) == NULL);
    CHECK(!pci_mcfg_parse(make_mcfg(2), regions, 1, &count));
}

static void test_mcfg_rejects_invalid_records(void) {
    struct pci_ecam_region regions[MCFG_CAPACITY];
    size_t count;
    struct acpi_sdt_header *table = make_mcfg(2);
    write_mcfg_entry(mcfg_bytes + 60, 0xe4000000u, 0, 32, 90);
    mcfg_bytes[9] = 0;
    mcfg_bytes[9] = checksum(mcfg_bytes, table->length);
    CHECK(!pci_mcfg_parse(table, regions, MCFG_CAPACITY, &count));

    table = make_mcfg(1);
    mcfg_bytes[9]++;
    CHECK(!pci_mcfg_parse(table, regions, MCFG_CAPACITY, &count));

    table = make_mcfg(1);
    write_mcfg_entry(mcfg_bytes + 44, 0xe0001000u, 0, 0, 63);
    mcfg_bytes[9] = 0;
    mcfg_bytes[9] = checksum(mcfg_bytes, table->length);
    CHECK(!pci_mcfg_parse(table, regions, MCFG_CAPACITY, &count));
}

static void test_ecam_extended_access(void) {
    memset(ecam_memory, 0, sizeof(ecam_memory));
    struct pci_ecam_window window = {
        .region = { .base_address = 0xe0000000u, .segment_group = 0,
                    .start_bus = 0, .end_bus = 0 },
        .mapped_base = ecam_memory,
        .mapped_bytes = sizeof(ecam_memory)
    };
    struct pci_ecam_context context;
    struct pci_config_access access;
    CHECK(pci_ecam_init(&access, &context, &window, 1, 0));
    CHECK(access.config_space_size == PCI_EXT_CONFIG_SPACE_SIZE);

    uint32_t value = 0;
    CHECK(pci_config_write(&access, 0, 3, 2, 0x300, 4, 0xdeadbeefu));
    CHECK(pci_config_read(&access, 0, 3, 2, 0x300, 4, &value));
    CHECK(value == 0xdeadbeefu);
    CHECK(pci_config_read(&access, 0, 3, 2, 0x302, 2, &value));
    CHECK(value == 0xdead);
    CHECK(pci_config_read(&access, 0, 3, 2, 0x301, 1, &value));
    CHECK(value == 0xbe);
    CHECK(pci_config_read(&access, 0, 3, 2, 0xfff, 1, &value));
    CHECK(!pci_config_read(&access, 0, 3, 2, 0x1000, 1, &value));
    CHECK(!pci_config_read(&access, 1, 3, 2, 0x300, 4, &value));
}

static void test_ecam_rejects_bad_windows(void) {
    struct pci_ecam_context context;
    struct pci_config_access access;
    struct pci_ecam_window bad = {
        .region = { .base_address = 0xe0000000u, .segment_group = 0,
                    .start_bus = 0, .end_bus = 1 },
        .mapped_base = ecam_memory,
        .mapped_bytes = sizeof(ecam_memory)
    };
    CHECK(!pci_ecam_init(&access, &context, &bad, 1, 0));
    bad.region.end_bus = 0;
    bad.region.segment_group = 2;
    CHECK(!pci_ecam_init(&access, &context, &bad, 1, 0));
}

int main(void) {
    test_mcfg_parse_and_lookup();
    test_mcfg_rejects_invalid_records();
    test_ecam_extended_access();
    test_ecam_rejects_bad_windows();
    if (failures != 0) return 1;
    puts("PCI MCFG and ECAM tests passed");
    return 0;
}
