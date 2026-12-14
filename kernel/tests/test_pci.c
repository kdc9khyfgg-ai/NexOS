#include <stdio.h>
#include <string.h>
#include "../src/pci/pci.h"

#define MOCK_FUNCTIONS 16u
#define MOCK_REGISTERS 64u
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    ++failures; } } while (0)

static unsigned failures;

struct mock_function {
    uint8_t bus, device, function;
    uint32_t registers[MOCK_REGISTERS];
    bool present;
};

struct mock_bus {
    struct mock_function functions[MOCK_FUNCTIONS];
    size_t count;
    bool fail_reads;
};

static struct mock_function *mock_find(struct mock_bus *mock,
                                       uint8_t bus, uint8_t device,
                                       uint8_t function) {
    for (size_t i = 0; i < mock->count; ++i) {
        struct mock_function *f = &mock->functions[i];
        if (f->present && f->bus == bus && f->device == device &&
            f->function == function) return f;
    }
    return NULL;
}

static bool mock_read(void *context, uint8_t bus, uint8_t device,
                      uint8_t function, uint16_t offset, uint8_t width,
                      uint32_t *value) {
    struct mock_bus *mock = context;
    if (mock->fail_reads) return false;
    struct mock_function *f = mock_find(mock, bus, device, function);
    if (f == NULL) {
        *value = width == 1 ? 0xffu : width == 2 ? 0xffffu : 0xffffffffu;
        return true;
    }
    uint32_t reg = f->registers[offset / 4];
    uint8_t shift = (uint8_t)((offset & 3u) * 8u);
    *value = width == 4 ? reg : width == 2
        ? ((reg >> shift) & 0xffffu) : ((reg >> shift) & 0xffu);
    return true;
}

static bool mock_write(void *context, uint8_t bus, uint8_t device,
                       uint8_t function, uint16_t offset, uint8_t width,
                       uint32_t value) {
    struct mock_bus *mock = context;
    struct mock_function *f = mock_find(mock, bus, device, function);
    if (f == NULL) return false;
    uint32_t *reg = &f->registers[offset / 4];
    uint8_t shift = (uint8_t)((offset & 3u) * 8u);
    uint32_t mask = width == 4 ? 0xffffffffu
        : width == 2 ? (0xffffu << shift) : (0xffu << shift);
    *reg = (*reg & ~mask) | ((value << shift) & mask);
    return true;
}

static struct pci_config_access mock_access(struct mock_bus *mock) {
    struct pci_config_access access = {
        .read = mock_read, .write = mock_write, .context = mock,
        .config_space_size = PCI_CONFIG_SPACE_SIZE
    };
    return access;
}

static struct mock_function *mock_add(struct mock_bus *mock,
                                      uint8_t bus, uint8_t device,
                                      uint8_t function, uint16_t vendor,
                                      uint16_t product, uint8_t class_code,
                                      uint8_t subclass, uint8_t header_type,
                                      bool multifunction) {
    struct mock_function *f = &mock->functions[mock->count++];
    memset(f, 0, sizeof(*f));
    f->present = true;
    f->bus = bus; f->device = device; f->function = function;
    f->registers[0] = (uint32_t)vendor | ((uint32_t)product << 16);
    f->registers[1] = 0x00000007u | (0x0010u << 16);
    f->registers[2] = ((uint32_t)class_code << 24) |
        ((uint32_t)subclass << 16) | 0x00000201u;
    f->registers[3] = (uint32_t)(header_type | (multifunction ? 0x80u : 0u)) << 16;
    return f;
}

struct visit_state { unsigned count; bool seen_bus1; bool seen_function1; };
static bool visit_device(const struct pci_device *device, void *context) {
    struct visit_state *state = context;
    ++state->count;
    if (device->bus == 1) state->seen_bus1 = true;
    if (device->bus == 0 && device->device == 2 && device->function == 1) {
        state->seen_function1 = true;
    }
    return true;
}

static void test_config_access_validation(void) {
    struct mock_bus mock = {0};
    struct pci_config_access access = mock_access(&mock);
    uint32_t value;
    CHECK(!pci_config_read(&access, 0, 32, 0, 0, 4, &value));
    CHECK(!pci_config_read(&access, 0, 0, 8, 0, 4, &value));
    CHECK(!pci_config_read(&access, 0, 0, 0, 3, 2, &value));
    CHECK(!pci_config_read(&access, 0, 0, 0, 0xff, 4, &value));
    CHECK(!pci_config_read(&access, 0, 0, 0, 0x100, 4, &value));
}

static void test_width_access(void) {
    struct mock_bus mock = {0};
    struct mock_function *f = mock_add(&mock, 0, 0, 0, 0x1234, 0xabcd,
                                       0x06, 0x00, 0, false);
    struct pci_config_access access = mock_access(&mock);
    uint32_t value;
    CHECK(pci_config_read(&access, 0, 0, 0, 0, 2, &value));
    CHECK(value == 0x1234);
    CHECK(pci_config_read(&access, 0, 0, 0, 2, 2, &value));
    CHECK(value == 0xabcd);
    CHECK(pci_config_write(&access, 0, 0, 0, 4, 2, 0x55aa));
    CHECK((f->registers[1] & 0xffffu) == 0x55aau);
}

static void test_enumeration_and_bridge_walk(void) {
    struct mock_bus mock = {0};
    mock_add(&mock, 0, 0, 0, 0x8086, 0x1237, 0x06, 0x00, 0, false);
    struct mock_function *bridge = mock_add(
        &mock, 0, 1, 0, 0x8086, 0x2448, 0x06, 0x04, 1, false);
    bridge->registers[6] = (uint32_t)0 | (uint32_t)1 << 8 | (uint32_t)1 << 16;
    mock_add(&mock, 0, 2, 0, 0x1234, 0x0001, 0x03, 0x00, 0, true);
    mock_add(&mock, 0, 2, 1, 0x1234, 0x0002, 0x04, 0x01, 0, false);
    struct mock_function *e1000 = mock_add(
        &mock, 1, 0, 0, 0x8086, 0x100e, 0x02, 0x00, 0, false);
    e1000->registers[4] = 0xfebc0000u;

    struct pci_config_access access = mock_access(&mock);
    struct visit_state state = {0};
    CHECK(pci_enumerate(&access, visit_device, &state));
    CHECK(state.count == 5);
    CHECK(state.seen_bus1);
    CHECK(state.seen_function1);
    state = (struct visit_state){0};
    CHECK(pci_enumerate_from(&access, 1, visit_device, &state));
    CHECK(state.count == 1 && state.seen_bus1);
}

static void test_cycles_and_backend_error(void) {
    struct mock_bus mock = {0};
    struct mock_function *bridge = mock_add(
        &mock, 0, 1, 0, 0x8086, 0x2448, 0x06, 0x04, 1, false);
    bridge->registers[6] = (uint32_t)0 | (uint32_t)1 << 8 | (uint32_t)1 << 16;
    struct mock_function *back = mock_add(
        &mock, 1, 1, 0, 0x8086, 0x2448, 0x06, 0x04, 1, false);
    back->registers[6] = (uint32_t)1 | (uint32_t)0 << 8 | (uint32_t)1 << 16;
    struct pci_config_access access = mock_access(&mock);
    struct visit_state state = {0};
    CHECK(pci_enumerate(&access, visit_device, &state));
    CHECK(state.count == 2);
    mock.fail_reads = true;
    CHECK(!pci_enumerate(&access, visit_device, &state));
}

int main(void) {
    test_config_access_validation();
    test_width_access();
    test_enumeration_and_bridge_walk();
    test_cycles_and_backend_error();
    if (failures != 0) return 1;
    puts("PCI config and enumeration tests passed");
    return 0;
}


