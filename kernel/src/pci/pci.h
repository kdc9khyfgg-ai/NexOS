#ifndef PCI_H
#define PCI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PCI_CONFIG_SPACE_SIZE 256u
#define PCI_EXT_CONFIG_SPACE_SIZE 4096u
#define PCI_MAX_BARS 6u
#define PCI_VENDOR_ID_NONE 0xffffu

struct acpi_sdt_header;

/* Width-aware config-space transport for one PCI segment. */
struct pci_config_access {
    bool (*read)(void *context, uint8_t bus, uint8_t device,
                 uint8_t function, uint16_t offset, uint8_t width,
                 uint32_t *value);
    bool (*write)(void *context, uint8_t bus, uint8_t device,
                  uint8_t function, uint16_t offset, uint8_t width,
                  uint32_t value);
    void *context;
    uint16_t config_space_size;
    uint16_t segment_group;
};

struct pci_ecam_region {
    uint64_t base_address;
    uint16_t segment_group;
    uint8_t start_bus;
    uint8_t end_bus;
};

/* mapped_base covers the MCFG region and must be mapped as uncached MMIO. */
struct pci_ecam_window {
    struct pci_ecam_region region;
    volatile uint8_t *mapped_base;
    size_t mapped_bytes;
};

struct pci_ecam_context {
    const struct pci_ecam_window *windows;
    size_t window_count;
    uint16_t segment_group;
};

struct pci_device {
    uint16_t segment_group;
    uint8_t bus;
    uint8_t device;
    uint8_t function;
    uint8_t header_type;
    uint8_t revision;
    uint8_t programming_interface;
    uint8_t subclass;
    uint8_t class_code;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t command;
    uint16_t status;
    uint8_t bar_count;
    uint32_t bars[PCI_MAX_BARS];
    uint8_t secondary_bus;
    uint8_t subordinate_bus;
};

enum pci_bar_kind { PCI_BAR_MEMORY, PCI_BAR_IO };
struct pci_bar {
    enum pci_bar_kind kind;
    uint64_t base_address;
    bool is_64bit;
    bool prefetchable;
    bool assigned;
};

struct pci_capability {
    uint16_t id;
    uint16_t offset;
    uint8_t version;
    bool extended;
};

typedef bool (*pci_capability_visitor)(
    const struct pci_capability *capability, void *context);
typedef bool (*pci_device_visitor)(const struct pci_device *device,
                                   void *context);

/* Width is 1, 2, or 4 bytes; naturally aligned within config_space_size. */
bool pci_config_read(const struct pci_config_access *access,
                     uint8_t bus, uint8_t device, uint8_t function,
                     uint16_t offset, uint8_t width, uint32_t *value);
bool pci_config_write(const struct pci_config_access *access,
                      uint8_t bus, uint8_t device, uint8_t function,
                      uint16_t offset, uint8_t width, uint32_t value);

/* Parse ACPI MCFG into caller-owned regions; output is valid on success only. */
bool pci_mcfg_parse(const struct acpi_sdt_header *mcfg,
                    struct pci_ecam_region *regions, size_t capacity,
                    size_t *region_count);
const struct pci_ecam_region *pci_mcfg_find_region(
    const struct pci_ecam_region *regions, size_t region_count,
    uint16_t segment_group, uint8_t bus);

/* Caller maps all windows uncached and keeps windows alive for this access. */
bool pci_ecam_init(struct pci_config_access *access,
                   struct pci_ecam_context *context,
                   const struct pci_ecam_window *windows,
                   size_t window_count, uint16_t segment_group);

/* Configuration Mechanism #1: segment 0, first 256 bytes only. */
bool pci_mech1_init(struct pci_config_access *access);

/* Decode a read BAR without probing or modifying device registers. */
bool pci_bar_decode(const struct pci_device *device, uint8_t index,
                    struct pci_bar *bar);

/* Walk the standard or extended capability chain; malformed chains fail. */
bool pci_walk_capabilities(const struct pci_config_access *access,
                           const struct pci_device *device,
                           pci_capability_visitor visitor, void *context);
bool pci_walk_extended_capabilities(
    const struct pci_config_access *access, const struct pci_device *device,
    pci_capability_visitor visitor, void *context);

/* Walk a selected root bus and buses behind configured bridges. */
bool pci_enumerate_from(const struct pci_config_access *access,
                        uint8_t root_bus, pci_device_visitor visitor,
                        void *context);
/* Convenience: enumerate from bus 0. */
bool pci_enumerate(const struct pci_config_access *access,
                   pci_device_visitor visitor, void *context);

#endif
