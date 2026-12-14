#ifndef NET_E1000_H
#define NET_E1000_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_E1000_VENDOR_INTEL 0x8086u
#define NET_E1000_DEVICE_82540EM 0x100Eu
#define NET_E1000_RING_COUNT 8u
#define NET_E1000_MAX_FRAME 1518u

/* The platform owns BAR mapping and DMA allocation. DMA memory must be
 * physically contiguous per allocation, coherent, and usable by the device. */
struct net_e1000_platform_ops {
    bool (*mmio_read32)(void *context, uint32_t offset, uint32_t *value);
    bool (*mmio_write32)(void *context, uint32_t offset, uint32_t value);
    bool (*dma_alloc)(void *context, size_t size, size_t alignment,
                      void **virtual_address, uint64_t *physical_address);
    void (*dma_free)(void *context, void *virtual_address,
                     uint64_t physical_address, size_t size);
};

enum net_e1000_rx_result {
    NET_E1000_RX_ERROR = -1,
    NET_E1000_RX_EMPTY = 0,
    NET_E1000_RX_PACKET = 1,
    NET_E1000_RX_BUFFER_TOO_SMALL = 2,
    NET_E1000_RX_DROPPED = 3
};

/* Caller supplies suitably aligned opaque storage of the reported size. */
size_t net_e1000_state_size(void);
size_t net_e1000_state_alignment(void);
bool net_e1000_supported(uint16_t vendor_id, uint16_t device_id);

/* Preconditions: PCI memory-space and bus-master bits are enabled; BAR0 is
 * mapped uncached; ops provide coherent DMA allocations with stable addresses.
 * Calls on one state must be serialized by the caller. */
bool net_e1000_init(void *state, size_t state_size,
                    const struct net_e1000_platform_ops *ops,
                    void *platform_context, uint16_t vendor_id,
                    uint16_t device_id, size_t mmio_bytes);
/* Returns false and retains DMA storage if the hardware cannot be reset. */
bool net_e1000_destroy(void *state);
bool net_e1000_get_mac(void *state, uint8_t mac_out[6]);
bool net_e1000_link_up(void *state, bool *up);
bool net_e1000_transmit(void *state, const void *frame, size_t length);
enum net_e1000_rx_result net_e1000_receive(void *state, void *buffer,
                                           size_t capacity,
                                           size_t *out_length);

#endif

