#include <stdio.h>
#include <string.h>
#include "../src/apic/apic.h"

static unsigned failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    ++failures; } } while (0)

/* Host tests exercise the parser without a bootloader-provided ACPI context. */
const struct acpi_sdt_header *acpi_find_limine_table(
    const char signature[4]) {
    (void)signature;
    return NULL;
}

#define MADT_BYTES 512u
#define MADT_HEADER_SIZE 44u

static uint8_t madt[MADT_BYTES] __attribute__((aligned(8)));
static size_t madt_length;

static void write_u16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void write_u32(uint8_t *p, uint32_t value) {
    for (size_t i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (i * 8));
}

static void write_u64(uint8_t *p, uint64_t value) {
    write_u32(p, (uint32_t)value);
    write_u32(p + 4, (uint32_t)(value >> 32));
}

static uint8_t checksum(const uint8_t *p, size_t length) {
    uint8_t sum = 0;
    for (size_t i = 0; i < length; ++i) sum = (uint8_t)(sum + p[i]);
    return (uint8_t)(0u - sum);
}

static void madt_begin(void) {
    memset(madt, 0, sizeof(madt));
    memcpy(madt, "APIC", 4);
    write_u32(madt + 36, 0xfee00000u);
    write_u32(madt + 40, 1u);
    madt_length = MADT_HEADER_SIZE;
}

static uint8_t *madt_append(uint8_t type, uint8_t length) {
    if (madt_length + length > sizeof(madt)) return NULL;
    uint8_t *entry = madt + madt_length;
    memset(entry, 0, length);
    entry[0] = type;
    entry[1] = length;
    madt_length += length;
    return entry;
}

static struct acpi_sdt_header *madt_finish(void) {
    write_u32(madt + 4, (uint32_t)madt_length);
    madt[8] = 5;
    madt[9] = 0;
    madt[9] = checksum(madt, madt_length);
    return (struct acpi_sdt_header *)madt;
}

static void test_valid_topology(void) {
    madt_begin();
    uint8_t *cpu = madt_append(0, 8);
    cpu[2] = 0; cpu[3] = 2; write_u32(cpu + 4, 1);
    uint8_t *offline = madt_append(0, 8);
    offline[2] = 1; offline[3] = 3; write_u32(offline + 4, 0);
    uint8_t *ioapic = madt_append(1, 12);
    ioapic[2] = 4; write_u32(ioapic + 4, 0xfec00000u);
    write_u32(ioapic + 8, 0);
    uint8_t *iso = madt_append(2, 10);
    iso[2] = 0; iso[3] = 0; write_u32(iso + 4, 2); write_u16(iso + 8, 0);
    uint8_t *x2cpu = madt_append(9, 16);
    write_u32(x2cpu + 4, 300); write_u32(x2cpu + 8, 3);
    write_u32(x2cpu + 12, 2);
    uint8_t *override = madt_append(5, 12);
    write_u64(override + 4, 0xfee01000u);

    struct apic_topology topology;
    CHECK(apic_madt_parse(madt_finish(), &topology));
    CHECK(topology.local_apic_address == 0xfee01000u);
    CHECK(topology.madt_flags == 1);
    CHECK(topology.processor_count == 2);
    CHECK(topology.processors[0].apic_id == 2);
    CHECK(!topology.processors[0].x2apic);
    CHECK(topology.processors[1].apic_id == 300);
    CHECK(topology.processors[1].processor_uid == 2);
    CHECK(topology.processors[1].x2apic);
    CHECK(topology.ioapic_count == 1);
    CHECK(topology.ioapics[0].address == 0xfec00000u);
    CHECK(topology.interrupt_override_count == 1);
    CHECK(topology.interrupt_overrides[0].gsi == 2);
}

static void test_rejects_bad_tables(void) {
    struct apic_topology topology;
    madt_begin();
    struct acpi_sdt_header *table = madt_finish();
    table->checksum++;
    CHECK(!apic_madt_parse(table, &topology));

    madt_begin();
    uint8_t *bad_entry = madt_append(0, 1);
    CHECK(bad_entry != NULL);
    CHECK(!apic_madt_parse(madt_finish(), &topology));

    madt_begin();
    uint8_t *truncated = madt_append(1, 8);
    CHECK(truncated != NULL);
    CHECK(!apic_madt_parse(madt_finish(), &topology));
}

static void test_rejects_duplicate_and_unaligned_records(void) {
    struct apic_topology topology;
    madt_begin();
    uint8_t *first = madt_append(0, 8);
    first[2] = 1; first[3] = 7; write_u32(first + 4, 1);
    uint8_t *duplicate = madt_append(9, 16);
    write_u32(duplicate + 4, 7); write_u32(duplicate + 8, 1);
    write_u32(duplicate + 12, 9);
    CHECK(!apic_madt_parse(madt_finish(), &topology));

    madt_begin();
    uint8_t *ioapic = madt_append(1, 12);
    ioapic[2] = 1; write_u32(ioapic + 4, 0xfec00001u);
    CHECK(!apic_madt_parse(madt_finish(), &topology));
}

int main(void) {
    test_valid_topology();
    test_rejects_bad_tables();
    test_rejects_duplicate_and_unaligned_records();
    if (failures != 0) return 1;
    puts("APIC MADT parser tests passed");
    return 0;
}


