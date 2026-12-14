#include "pci.h"
#include <stddef.h>

#define PCI_CONFIG_ADDRESS_PORT 0x0cf8u
#define PCI_CONFIG_DATA_PORT    0x0cfcu
#define PCI_CONFIG_ENABLE       0x80000000u
#define PCI_CLASS_BRIDGE        0x06u
#define PCI_SUBCLASS_PCI_BRIDGE 0x04u

static bool valid_access(const struct pci_config_access *access,
                         uint8_t bus, uint8_t device, uint8_t function,
                         uint16_t offset, uint8_t width) {
    if (access == NULL || access->read == NULL || access->write == NULL ||
        (access->config_space_size != PCI_CONFIG_SPACE_SIZE &&
         access->config_space_size != PCI_EXT_CONFIG_SPACE_SIZE) ||
        device >= 32 || function >= 8 ||
        (width != 1 && width != 2 && width != 4) ||
        (offset % width) != 0 || offset > access->config_space_size - width) {
        return false;
    }
    (void)bus;
    return true;
}

bool pci_config_read(const struct pci_config_access *access,
                     uint8_t bus, uint8_t device, uint8_t function,
                     uint16_t offset, uint8_t width, uint32_t *value) {
    if (value == NULL || !valid_access(access, bus, device, function,
                                       offset, width)) return false;
    return access->read(access->context, bus, device, function,
                        offset, width, value);
}

bool pci_config_write(const struct pci_config_access *access,
                      uint8_t bus, uint8_t device, uint8_t function,
                      uint16_t offset, uint8_t width, uint32_t value) {
    if (!valid_access(access, bus, device, function, offset, width)) {
        return false;
    }
    return access->write(access->context, bus, device, function,
                         offset, width, value);
}

static uint32_t make_config_address(uint8_t bus, uint8_t device,
                                    uint8_t function, uint16_t offset) {
    return PCI_CONFIG_ENABLE |
        ((uint32_t)bus << 16) |
        ((uint32_t)device << 11) |
        ((uint32_t)function << 8) |
        ((uint32_t)offset & 0xfcu);
}

static uint8_t pci_mech1_busy;

static uint64_t mech1_lock(void) {
    uint64_t flags;
    __asm__ volatile ("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    while (__atomic_test_and_set(&pci_mech1_busy, __ATOMIC_ACQUIRE)) {
        __asm__ volatile ("pause");
    }
    return flags;
}

static void mech1_unlock(uint64_t flags) {
    __atomic_clear(&pci_mech1_busy, __ATOMIC_RELEASE);
    if (flags & (1ULL << 9)) __asm__ volatile ("sti" ::: "memory");
}


static uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint16_t inw(uint16_t port) {
    uint16_t value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static uint32_t inl(uint16_t port) {
    uint32_t value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" :: "a"(value), "Nd"(port));
}

static void outw(uint16_t port, uint16_t value) {
    __asm__ volatile ("outw %0, %1" :: "a"(value), "Nd"(port));
}

static void outl(uint16_t port, uint32_t value) {
    __asm__ volatile ("outl %0, %1" :: "a"(value), "Nd"(port));
}

static bool mech1_read(void *context, uint8_t bus, uint8_t device,
                       uint8_t function, uint16_t offset, uint8_t width,
                       uint32_t *value) {
    (void)context;
    uint64_t flags = mech1_lock();
    outl(PCI_CONFIG_ADDRESS_PORT,
         make_config_address(bus, device, function, offset));
    uint16_t port = (uint16_t)(PCI_CONFIG_DATA_PORT + (offset & 3u));
    if (width == 1) *value = inb(port);
    else if (width == 2) *value = inw(port);
    else *value = inl(port);
    mech1_unlock(flags);
    return true;
}

static bool mech1_write(void *context, uint8_t bus, uint8_t device,
                        uint8_t function, uint16_t offset, uint8_t width,
                        uint32_t value) {
    (void)context;
    uint64_t flags = mech1_lock();
    outl(PCI_CONFIG_ADDRESS_PORT,
         make_config_address(bus, device, function, offset));
    uint16_t port = (uint16_t)(PCI_CONFIG_DATA_PORT + (offset & 3u));
    if (width == 1) outb(port, (uint8_t)value);
    else if (width == 2) outw(port, (uint16_t)value);
    else outl(port, value);
    mech1_unlock(flags);
    return true;
}

bool pci_mech1_init(struct pci_config_access *access) {
    if (access == NULL) return false;
    access->read = mech1_read;
    access->write = mech1_write;
    access->context = NULL;
    access->config_space_size = PCI_CONFIG_SPACE_SIZE;
    access->segment_group = 0;
    return true;
}

static bool read_register(const struct pci_config_access *access,
                          uint8_t bus, uint8_t device, uint8_t function,
                          uint16_t offset, uint32_t *value) {
    return pci_config_read(access, bus, device, function, offset, 4, value);
}

static bool read_device(const struct pci_config_access *access,
                        uint8_t bus, uint8_t device, uint8_t function,
                        struct pci_device *out, bool *present) {
    uint32_t id, command_status, class_revision, header;
    if (!read_register(access, bus, device, function, 0x00, &id)) return false;
    if ((id & 0xffffu) == PCI_VENDOR_ID_NONE) {
        *present = false;
        return true;
    }
    if (!read_register(access, bus, device, function, 0x04, &command_status) ||
        !read_register(access, bus, device, function, 0x08, &class_revision) ||
        !read_register(access, bus, device, function, 0x0c, &header)) {
        return false;
    }

    out->segment_group = access->segment_group;
    out->bus = bus;
    out->device = device;
    out->function = function;
    out->vendor_id = (uint16_t)id;
    out->device_id = (uint16_t)(id >> 16);
    out->command = (uint16_t)command_status;
    out->status = (uint16_t)(command_status >> 16);
    out->revision = (uint8_t)class_revision;
    out->programming_interface = (uint8_t)(class_revision >> 8);
    out->subclass = (uint8_t)(class_revision >> 16);
    out->class_code = (uint8_t)(class_revision >> 24);
    out->header_type = (uint8_t)(header >> 16) & 0x7fu;
    out->bar_count = 0;
    out->secondary_bus = 0;
    out->subordinate_bus = 0;

    if (out->header_type == 0) out->bar_count = 6;
    else if (out->header_type == 1) out->bar_count = 2;
    else if (out->header_type == 2) out->bar_count = 1;

    for (uint8_t i = 0; i < out->bar_count; ++i) {
        if (!read_register(access, bus, device, function,
                           (uint16_t)(0x10u + 4u * i), &out->bars[i])) {
            return false;
        }
    }
    for (uint8_t i = out->bar_count; i < PCI_MAX_BARS; ++i) out->bars[i] = 0;

    if (out->class_code == PCI_CLASS_BRIDGE &&
        out->subclass == PCI_SUBCLASS_PCI_BRIDGE) {
        uint32_t buses;
        if (!read_register(access, bus, device, function, 0x18, &buses)) {
            return false;
        }
        out->secondary_bus = (uint8_t)(buses >> 8);
        out->subordinate_bus = (uint8_t)(buses >> 16);
    }
    *present = true;
    return true;
}

static bool enqueue_bus(uint8_t bus, uint8_t queue[256],
                        size_t *tail, bool seen[256]) {
    if (seen[bus]) return true;
    if (*tail >= 256) return false;
    seen[bus] = true;
    queue[(*tail)++] = bus;
    return true;
}

bool pci_enumerate_from(const struct pci_config_access *access,
                   uint8_t root_bus,
                   pci_device_visitor visitor, void *context) {
    if (access == NULL || access->read == NULL || access->write == NULL) {
        return false;
    }
    uint8_t queue[256];
    bool seen[256] = {false};
    size_t head = 0, tail = 0;
    if (!enqueue_bus(root_bus, queue, &tail, seen)) return false;

    while (head < tail) {
        uint8_t bus = queue[head++];
        for (uint8_t device = 0; device < 32; ++device) {
            struct pci_device function0 = {0};
            bool present;
            if (!read_device(access, bus, device, 0, &function0, &present)) {
                return false;
            }
            if (!present) continue;

            uint32_t header_register;
            if (!read_register(access, bus, device, 0, 0x0c,
                               &header_register)) return false;
            bool multifunction = ((header_register >> 23) & 1u) != 0;
            uint8_t function_count = multifunction ? 8 : 1;

            for (uint8_t function = 0; function < function_count; ++function) {
                struct pci_device found = {0};
                if (function == 0) found = function0;
                else {
                    if (!read_device(access, bus, device, function,
                                     &found, &present)) return false;
                    if (!present) continue;
                }
                if (visitor != NULL && !visitor(&found, context)) return false;

                if (found.class_code == PCI_CLASS_BRIDGE &&
                    found.subclass == PCI_SUBCLASS_PCI_BRIDGE &&
                    found.secondary_bus != 0 &&
                    found.secondary_bus <= found.subordinate_bus &&
                    !enqueue_bus(found.secondary_bus, queue, &tail, seen)) {
                    return false;
                }
            }
        }
    }
    return true;
}





bool pci_bar_decode(const struct pci_device *device, uint8_t index,
                    struct pci_bar *bar) {
    if (device == NULL || bar == NULL || index >= device->bar_count ||
        index >= PCI_MAX_BARS) return false;

    for (uint8_t i = 0; i < index;) {
        uint32_t prior = device->bars[i];
        if ((prior & 1u) != 0) {
            ++i;
        } else if (((prior >> 1) & 3u) == 2u) {
            if (i + 1 >= device->bar_count) return false;
            if (i + 1 == index) return false;
            i = (uint8_t)(i + 2);
        } else {
            ++i;
        }
    }

    uint32_t raw = device->bars[index];
    struct pci_bar result = {0};
    if (raw & 1u) {
        result.kind = PCI_BAR_IO;
        result.base_address = raw & ~3u;
    } else {
        uint8_t memory_type = (uint8_t)((raw >> 1) & 3u);
        result.kind = PCI_BAR_MEMORY;
        result.prefetchable = (raw & 8u) != 0;
        if (memory_type == 0) {
            result.base_address = raw & 0xfffffff0u;
        } else if (memory_type == 1) {
            result.base_address = raw & 0x000ffff0u;
        } else if (memory_type == 2) {
            if ((unsigned)index + 1u >= device->bar_count ||
                (unsigned)index + 1u >= PCI_MAX_BARS) {
                return false;
            }
            result.base_address = ((uint64_t)device->bars[index + 1] << 32) |
                (raw & 0xfffffff0u);
            result.is_64bit = true;
        } else {
            return false;
        }
    }
    result.assigned = result.base_address != 0;
    *bar = result;
    return true;
}

bool pci_walk_capabilities(const struct pci_config_access *access,
                           const struct pci_device *device,
                           pci_capability_visitor visitor, void *context) {
    if (access == NULL || device == NULL) return false;
    if ((device->status & (1u << 4)) == 0) return true;

    uint32_t pointer_value;
    if (!pci_config_read(access, device->bus, device->device,
                         device->function, 0x34, 1, &pointer_value)) return false;
    uint8_t offset = (uint8_t)pointer_value;
    bool seen[PCI_CONFIG_SPACE_SIZE / 4] = {false};
    while (offset != 0) {
        if (offset < 0x40 || (offset & 3u) != 0 || offset > 0xfcu) return false;
        size_t slot = offset / 4;
        if (seen[slot]) return false;
        seen[slot] = true;

        uint32_t header;
        if (!pci_config_read(access, device->bus, device->device,
                             device->function, offset, 4, &header)) return false;
        struct pci_capability capability = {
            .id = (uint16_t)(header & 0xffu),
            .offset = offset,
            .version = 0,
            .extended = false
        };
        if (visitor != NULL && !visitor(&capability, context)) return false;
        offset = (uint8_t)(header >> 8);
    }
    return true;
}

bool pci_walk_extended_capabilities(
    const struct pci_config_access *access, const struct pci_device *device,
    pci_capability_visitor visitor, void *context) {
    if (access == NULL || device == NULL ||
        access->config_space_size < PCI_EXT_CONFIG_SPACE_SIZE) return false;

    bool seen[PCI_EXT_CONFIG_SPACE_SIZE / 4] = {false};
    uint16_t offset = 0x100;
    while (offset != 0) {
        if (offset < 0x100 || (offset & 3u) != 0 ||
            offset > PCI_EXT_CONFIG_SPACE_SIZE - 4) return false;
        size_t slot = offset / 4;
        if (seen[slot]) return false;
        seen[slot] = true;

        uint32_t header;
        if (!pci_config_read(access, device->bus, device->device,
                             device->function, offset, 4, &header)) return false;
        uint16_t id = (uint16_t)header;
        if (id == 0 || id == 0xffffu) return true;
        uint16_t next = (uint16_t)((header >> 20) & 0xfffu);
        struct pci_capability capability = {
            .id = id,
            .offset = offset,
            .version = (uint8_t)((header >> 16) & 0x0fu),
            .extended = true
        };
        if (visitor != NULL && !visitor(&capability, context)) return false;
        if (next != 0 && (next < 0x100 || (next & 3u) != 0 ||
                          next > PCI_EXT_CONFIG_SPACE_SIZE - 4)) return false;
        offset = next;
    }
    return true;
}



bool pci_enumerate(const struct pci_config_access *access,
                   pci_device_visitor visitor, void *context) {
    return pci_enumerate_from(access, 0, visitor, context);
}

