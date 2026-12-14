#ifndef USB_H
#define USB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_DESCRIPTOR_CONFIGURATION 2u
#define USB_DESCRIPTOR_INTERFACE 4u
#define USB_DESCRIPTOR_ENDPOINT 5u
#define USB_CONFIG_MAX_INTERFACES 32u
#define USB_CONFIG_MAX_ENDPOINTS 64u
#define USB_XHCI_EXT_CAP_SUPPORTED_PROTOCOL 2u

/* A non-owning view into a caller-provided descriptor buffer. */
struct usb_descriptor_view {
    const uint8_t *bytes;
    uint8_t length;
    uint8_t type;
};

struct usb_descriptor_iter {
    const uint8_t *bytes;
    size_t length;
    size_t offset;
};

struct usb_interface_info {
    uint8_t number;
    uint8_t alternate_setting;
    uint8_t class_code;
    uint8_t subclass;
    uint8_t protocol;
    uint8_t declared_endpoints;
    uint8_t endpoint_count;
};

struct usb_endpoint_info {
    uint8_t interface_index;
    uint8_t address;
    uint8_t attributes;
    uint16_t max_packet_size;
    uint8_t interval;
};

struct usb_configuration_info {
    uint8_t value;
    uint8_t declared_interfaces;
    uint8_t interface_count; /* Distinct interface numbers, not alternates. */
    uint8_t attributes;
    uint8_t max_power_2ma;
    size_t total_length;
    size_t interface_alt_count;
    size_t endpoint_count;
    struct usb_interface_info interfaces[USB_CONFIG_MAX_INTERFACES];
    struct usb_endpoint_info endpoints[USB_CONFIG_MAX_ENDPOINTS];
};

/* xHCI fixed capability register snapshot. Offsets are relative to mapped BAR. */
struct usb_xhci_capabilities {
    uint16_t version;
    uint8_t capability_length;
    uint8_t context_size;
    uint8_t max_device_slots;
    uint16_t max_interrupters;
    uint8_t max_ports;
    uint8_t address_64bit;
    uint32_t operational_offset;
    uint32_t doorbell_offset;
    uint32_t runtime_offset;
    uint32_t extended_capabilities_offset;
};

struct usb_xhci_extended_capability {
    uint8_t capability_id;
    uint8_t reserved[3];
    uint32_t offset;
    uint32_t next_offset;
    uint32_t header;
};

struct usb_xhci_supported_protocol {
    uint8_t major_revision;
    uint8_t minor_revision;
    uint32_t name_string;
    uint8_t compatible_port_offset;
    uint8_t compatible_port_count;
    uint16_t protocol_defined;
    uint8_t slot_type;
    uint8_t psi_count;
};

struct usb_xhci_trb {
    uint64_t parameter;
    uint32_t status;
    uint32_t control;
};

/* Minimal command TRB constructors; ring_enqueue supplies the Cycle bit. */
bool usb_xhci_build_noop_command(struct usb_xhci_trb *out);
bool usb_xhci_build_enable_slot_command(uint8_t slot_type,
                                        struct usb_xhci_trb *out);
bool usb_xhci_build_disable_slot_command(uint8_t slot_id,
                                         struct usb_xhci_trb *out);
/* Decodes a Command Completion Event. Outputs stay untouched for other TRB types. */
bool usb_xhci_decode_command_completion(const struct usb_xhci_trb *event,
                                        uint64_t *out_command_physical,
                                        uint8_t *out_completion_code,
                                        uint8_t *out_slot_id);

/* Iterate a complete byte range. A malformed/truncated descriptor returns false. */
void usb_descriptor_iter_init(struct usb_descriptor_iter *iter,
                              const void *bytes, size_t length);
bool usb_descriptor_next(struct usb_descriptor_iter *iter,
                         struct usb_descriptor_view *out);

/* Parse one complete configuration descriptor block. Unknown descriptor types
 * are skipped. Returns false for malformed data or bounded-array overflow. */
bool usb_parse_configuration(const void *bytes, size_t length,
                             struct usb_configuration_info *out);

/* Read-only, bounds-checked xHCI capability discovery from a mapped MMIO BAR. */
bool usb_xhci_parse_capabilities(const volatile void *mmio, size_t mmio_length,
                                 struct usb_xhci_capabilities *out);
/* Extended capability offsets are byte offsets from the MMIO BAR base. */
bool usb_xhci_read_extended_capability(
    const volatile void *mmio, size_t mmio_length, uint32_t offset,
    struct usb_xhci_extended_capability *out);
bool usb_xhci_parse_supported_protocol(
    const volatile void *mmio, size_t mmio_length, uint32_t offset,
    uint8_t max_ports, struct usb_xhci_supported_protocol *out);

/* Caller supplies stable, 64-byte-aligned DMA memory for a single-segment
 * producer ring. One TRB is reserved for the Link TRB; access must be serialized. */
size_t usb_xhci_ring_state_size(void);
size_t usb_xhci_ring_state_alignment(void);
bool usb_xhci_ring_init(void *state_storage, size_t state_storage_size,
                        void *trb_buffer, size_t trb_buffer_size,
                        uint64_t physical_base, size_t trb_count,
                        bool initial_cycle);
bool usb_xhci_ring_enqueue(void *ring, const struct usb_xhci_trb *trb,
                           uint64_t *out_trb_physical);
bool usb_xhci_ring_reclaim(void *ring, size_t completed_count);
size_t usb_xhci_ring_used(void *ring);

struct usb_xhci_erst_entry {
    uint64_t segment_base;
    uint16_t segment_size;
    uint16_t reserved0;
    uint32_t reserved1;
};

/* Builds one ERST entry in a 64-byte-aligned/padded DMA table. */
bool usb_xhci_erst_init_single(void *table_buffer, size_t table_buffer_size,
                               uint64_t table_physical, uint64_t segment_physical,
                               size_t segment_trb_count);

/* Event Ring segment count must be 16..4096; its buffer is 64-byte aligned
 * and rounded up to a 64-byte size. The consumer starts with CCS=1. pop() leaves an
 * event untouched when the next slot's Cycle bit does not match CCS. After
 * processing it, the caller writes the returned event address to ERDP. */
size_t usb_xhci_event_ring_state_size(void);
size_t usb_xhci_event_ring_state_alignment(void);
bool usb_xhci_event_ring_init(void *state_storage, size_t state_storage_size,
                              void *trb_buffer, size_t trb_buffer_size,
                              uint64_t physical_base, size_t trb_count);
bool usb_xhci_event_ring_pop(void *ring, struct usb_xhci_trb *out_event,
                             uint64_t *out_erdp);

#endif
