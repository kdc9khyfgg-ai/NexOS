#ifndef NET_ETHERNET_H
#define NET_ETHERNET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_ETHERNET_HEADER_SIZE 14u
#define NET_ETHERNET_MAX_VLAN_TAGS 2u
#define NET_ETHERTYPE_VLAN 0x8100u
#define NET_ETHERTYPE_PROVIDER_VLAN 0x88A8u

/* Parsed metadata; packet storage remains owned by the caller. */
struct net_ethernet_frame_info {
    uint8_t destination[6];
    uint8_t source[6];
    uint16_t ether_type; /* Host byte order, after VLAN tags. */
    size_t payload_offset;
    size_t payload_length;
    uint8_t vlan_count;
    uint16_t vlan_tci[NET_ETHERNET_MAX_VLAN_TAGS];
};

/* Parse Ethernet II headers and up to two 802.1Q/802.1ad tags. */
bool net_ethernet_parse(const void *frame, size_t length,
                        struct net_ethernet_frame_info *out);

#endif
