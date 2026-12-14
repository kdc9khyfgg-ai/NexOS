#include <stdio.h>
#include <string.h>
#include "../src/pci/pci.h"

#define MOCK_REGISTERS (PCI_EXT_CONFIG_SPACE_SIZE / 4)
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    ++failures; } } while (0)

static unsigned failures;
struct mock_config { uint32_t registers[MOCK_REGISTERS]; };

static bool mock_read(void *context, uint8_t bus, uint8_t device,
                      uint8_t function, uint16_t offset, uint8_t width,
                      uint32_t *value) {
    (void)bus; (void)device; (void)function;
    struct mock_config *mock = context;
    uint32_t reg = mock->registers[offset / 4];
    uint8_t shift = (uint8_t)((offset & 3u) * 8u);
    *value = width == 4 ? reg : width == 2
        ? ((reg >> shift) & 0xffffu) : ((reg >> shift) & 0xffu);
    return true;
}
static bool mock_write(void *context, uint8_t bus, uint8_t device,
                       uint8_t function, uint16_t offset, uint8_t width,
                       uint32_t value) {
    (void)bus; (void)device; (void)function;
    struct mock_config *mock = context;
    uint32_t *reg = &mock->registers[offset / 4];
    uint8_t shift = (uint8_t)((offset & 3u) * 8u);
    uint32_t mask = width == 4 ? 0xffffffffu
        : width == 2 ? 0xffffu << shift : 0xffu << shift;
    *reg = (*reg & ~mask) | ((value << shift) & mask);
    return true;
}
static struct pci_config_access make_access(struct mock_config *mock,
                                            uint16_t size) {
    struct pci_config_access access = {
        .read = mock_read, .write = mock_write, .context = mock,
        .config_space_size = size
    };
    return access;
}

struct cap_results { unsigned count; uint16_t ids[8]; uint16_t offsets[8]; };
static bool collect_cap(const struct pci_capability *cap, void *context) {
    struct cap_results *result = context;
    if (result->count >= 8) return false;
    result->ids[result->count] = cap->id;
    result->offsets[result->count] = cap->offset;
    ++result->count;
    return true;
}

static void test_bar_decode(void) {
    struct pci_device device = {.bar_count = 6};
    device.bars[0] = 0x1234500cu; /* 64-bit, prefetchable */
    device.bars[1] = 1;
    device.bars[2] = 0xfebc0008u; /* 32-bit memory */
    device.bars[3] = 0xc001u;     /* I/O */
    device.bars[4] = 0x000ff002u; /* 20-bit memory */
    struct pci_bar bar;
    CHECK(pci_bar_decode(&device, 0, &bar));
    CHECK(bar.kind == PCI_BAR_MEMORY && bar.is_64bit && bar.prefetchable);
    CHECK(bar.base_address == 0x112345000ull && bar.assigned);
    CHECK(!pci_bar_decode(&device, 1, &bar));
    CHECK(pci_bar_decode(&device, 2, &bar));
    CHECK(bar.kind == PCI_BAR_MEMORY && !bar.is_64bit);
    CHECK(bar.base_address == 0xfebc0000u && bar.prefetchable);
    CHECK(pci_bar_decode(&device, 3, &bar));
    CHECK(bar.kind == PCI_BAR_IO && bar.base_address == 0xc000u);
    CHECK(pci_bar_decode(&device, 4, &bar));
    CHECK(bar.base_address == 0xff000u);

    device.bars[0] = 0x00000006u; /* reserved memory type */
    CHECK(!pci_bar_decode(&device, 0, &bar));
    device.bar_count = 1;
    device.bars[0] = 0x1004u; /* 64-bit BAR without its high half */
    CHECK(!pci_bar_decode(&device, 0, &bar));
}

static void test_standard_capability_chain(void) {
    struct mock_config mock = {0};
    struct pci_config_access access = make_access(&mock, PCI_CONFIG_SPACE_SIZE);
    struct pci_device device = {.bus = 0, .device = 2, .function = 0,
                                .status = 1u << 4};
    mock.registers[0x34 / 4] = 0x40u;
    mock.registers[0x40 / 4] = 5u | (0x48u << 8);
    mock.registers[0x48 / 4] = 0x11u;
    struct cap_results result = {0};
    CHECK(pci_walk_capabilities(&access, &device, collect_cap, &result));
    CHECK(result.count == 2 && result.ids[0] == 5 && result.ids[1] == 0x11);
    CHECK(result.offsets[0] == 0x40 && result.offsets[1] == 0x48);

    mock.registers[0x48 / 4] = 0x11u | (0x40u << 8);
    result = (struct cap_results){0};
    CHECK(!pci_walk_capabilities(&access, &device, collect_cap, &result));
    mock.registers[0x34 / 4] = 0x42u;
    CHECK(!pci_walk_capabilities(&access, &device, NULL, NULL));

    device.status = 0;
    CHECK(pci_walk_capabilities(&access, &device, NULL, NULL));
}

static void test_extended_capability_chain(void) {
    struct mock_config mock = {0};
    struct pci_config_access access = make_access(
        &mock, PCI_EXT_CONFIG_SPACE_SIZE);
    struct pci_device device = {.bus = 0, .device = 0, .function = 0};
    mock.registers[0x100 / 4] = 1u | (1u << 16) | (0x120u << 20);
    mock.registers[0x120 / 4] = 0x10u | (3u << 16);
    struct cap_results result = {0};
    CHECK(pci_walk_extended_capabilities(&access, &device,
                                         collect_cap, &result));
    CHECK(result.count == 2 && result.ids[0] == 1 && result.ids[1] == 0x10);
    CHECK(result.offsets[1] == 0x120);

    mock.registers[0x120 / 4] = 0x10u | (0x100u << 20);
    result = (struct cap_results){0};
    CHECK(!pci_walk_extended_capabilities(&access, &device,
                                          collect_cap, &result));
    access.config_space_size = PCI_CONFIG_SPACE_SIZE;
    CHECK(!pci_walk_extended_capabilities(&access, &device, NULL, NULL));
}

int main(void) {
    test_bar_decode();
    test_standard_capability_chain();
    test_extended_capability_chain();
    if (failures != 0) return 1;
    puts("PCI BAR and capability tests passed");
    return 0;
}

