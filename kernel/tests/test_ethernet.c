#include <stdio.h>
#include <string.h>
#include "../src/net/ethernet.h"

/* Windows-host test shim; built with panic=abort, so this is never called. */
void rust_eh_personality(void) {}

int main(void) {
    struct net_ethernet_frame_info info;
    const uint8_t plain[] = {
        0,1,2,3,4,5, 6,7,8,9,10,11, 0x08,0x00, 0xaa,0xbb
    };
    if (!net_ethernet_parse(plain,sizeof(plain),&info) ||
        info.ether_type != 0x0800 || info.payload_offset != 14 ||
        info.payload_length != 2 || info.vlan_count != 0 ||
        info.destination[5] != 5 || info.source[0] != 6) return 1;

    const uint8_t tagged[] = {
        0,1,2,3,4,5, 6,7,8,9,10,11, 0x88,0xa8,
        0x00,0x2a, 0x81,0x00, 0x00,0x07, 0x86,0xdd, 0xcc
    };
    if (!net_ethernet_parse(tagged,sizeof(tagged),&info) ||
        info.ether_type != 0x86dd || info.vlan_count != 2 ||
        info.vlan_tci[0] != 42 || info.vlan_tci[1] != 7 ||
        info.payload_offset != 22 || info.payload_length != 1) return 2;

    if (net_ethernet_parse(plain,13,&info)) return 3;
    const uint8_t truncated_tag[] = {0,1,2,3,4,5,6,7,8,9,10,11,0x81,0x00,0};
    if (net_ethernet_parse(truncated_tag,sizeof(truncated_tag),&info)) return 4;
    const uint8_t third_tag[] = {
        0,1,2,3,4,5,6,7,8,9,10,11,0x81,0, 0,1,0x81,0, 0,2,0x81,0,0,3
    };
    if (net_ethernet_parse(third_tag,sizeof(third_tag),&info)) return 5;
    if (net_ethernet_parse(NULL,14,&info) || net_ethernet_parse(plain,14,NULL)) return 6;
    puts("Ethernet Rust ABI tests passed");
    return 0;
}
