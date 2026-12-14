#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/net/e1000.h"

void rust_eh_personality(void) {}

#define REG_BYTES 0x6000u
#define MAX_ALLOCS 32u
struct allocation { void *raw, *virt; size_t size; uint64_t phys; };
struct mock {
    uint32_t regs[REG_BYTES / 4];
    struct allocation allocations[MAX_ALLOCS];
    size_t alloc_count, free_count;
    bool fail_reset;
    uint64_t next_phys;
    size_t fail_at;
};

static bool mmio_read(void *ctx, uint32_t off, uint32_t *value) {
    struct mock *m=ctx;
    if (!value || (off&3) || off+4>REG_BYTES) return false;
    *value=m->regs[off/4]; return true;
}
static bool mmio_write(void *ctx, uint32_t off, uint32_t value) {
    struct mock *m=ctx;
    if ((off&3) || off+4>REG_BYTES) return false;
    if (off==0 && (value&(1u<<26)) && !m->fail_reset) value &= ~(1u<<26);
    m->regs[off/4]=value; return true;
}
static bool dma_alloc(void *ctx, size_t size, size_t alignment, void **virt, uint64_t *phys) {
    struct mock *m=ctx;
    if (m->alloc_count==m->fail_at || m->alloc_count>=MAX_ALLOCS || !alignment) return false;
    void *raw=malloc(size+alignment);
    if (!raw) return false;
    uintptr_t aligned=((uintptr_t)raw+alignment-1)&~(uintptr_t)(alignment-1);
    uint64_t pa=(m->next_phys+alignment-1)&~(uint64_t)(alignment-1);
    m->next_phys=pa+size+0x100;
    m->allocations[m->alloc_count++]=(struct allocation){raw,(void*)aligned,size,pa};
    *virt=(void*)aligned; *phys=pa; return true;
}
static void dma_free(void *ctx, void *virt, uint64_t phys, size_t size) {
    struct mock *m=ctx;
    for(size_t i=0;i<m->alloc_count;i++) if(m->allocations[i].virt==virt && m->allocations[i].phys==phys && m->allocations[i].size==size) {
        free(m->allocations[i].raw); m->allocations[i].raw=NULL; ++m->free_count; return;
    }
}

struct rx_desc { uint64_t address; uint16_t length,checksum; uint8_t status,errors; uint16_t special; };

int main(void) {
    if (!net_e1000_supported(NET_E1000_VENDOR_INTEL,NET_E1000_DEVICE_82540EM) || net_e1000_supported(0x1234,0x100e)) return 1;
    _Alignas(16) unsigned char state[4096];
    if (net_e1000_state_size()>sizeof(state) || (uintptr_t)state%net_e1000_state_alignment()) return 2;
    struct net_e1000_platform_ops ops={mmio_read,mmio_write,dma_alloc,dma_free};
    struct mock m={0}; m.next_phys=0x100000; m.fail_at=SIZE_MAX;
    m.regs[0x5400/4]=0x33221100; m.regs[0x5404/4]=0x80005544; m.regs[0x8/4]=2;
    if (net_e1000_init(state,sizeof(state),&ops,&m,0x1234,0x100e,REG_BYTES)) return 3;
    if (!net_e1000_init(state,sizeof(state),&ops,&m,0x8086,0x100e,REG_BYTES)) return 4;
    if (m.alloc_count!=18 || !(m.regs[0x100/4]&2) || !(m.regs[0x400/4]&2)) return 5;
    uint8_t mac[6]; bool link=false;
    if (!net_e1000_get_mac(state,mac) || memcmp(mac,(uint8_t[]){0,0x11,0x22,0x33,0x44,0x55},6)) return 6;
    if (!net_e1000_link_up(state,&link) || !link) return 7;
    const uint8_t frame[60]={0};
    if (!net_e1000_transmit(state,frame,sizeof(frame)) || m.regs[0x3818/4]!=1) return 8;
    if (net_e1000_transmit(state,frame,0) || net_e1000_transmit(state,frame,NET_E1000_MAX_FRAME+1)) return 9;

    uint8_t output[64]; size_t out_len=999;
    if (net_e1000_receive(state,output,sizeof(output),&out_len)!=NET_E1000_RX_EMPTY || out_len!=0) return 10;
    struct rx_desc *ring=(struct rx_desc*)m.allocations[1].virt;
    uint8_t *rxbuf=m.allocations[2].virt;
    for(size_t i=0;i<60;i++) rxbuf[i]=(uint8_t)i;
    ring[0].length=60; ring[0].status=1;
    if (net_e1000_receive(state,output,16,&out_len)!=NET_E1000_RX_BUFFER_TOO_SMALL || out_len!=60 || m.regs[0x2818/4]!=0) return 11;
    uint8_t *rxbuf1=m.allocations[4].virt;
    for(size_t i=0;i<60;i++) rxbuf1[i]=(uint8_t)(0xa0+i);
    ring[1].length=60; ring[1].status=1;
    if (net_e1000_receive(state,output,sizeof(output),&out_len)!=NET_E1000_RX_PACKET || out_len!=60 || output[0]!=0xa0 || output[59]!=(uint8_t)(0xa0+59)) return 12;
    if (m.regs[0x2818/4]!=1) return 13;
    net_e1000_destroy(state);
    if (m.free_count!=18 || m.regs[0x100/4]!=0 || m.regs[0x400/4]!=0) return 14;

    struct mock fail={0}; fail.next_phys=0x300000; fail.fail_at=3;
    fail.regs[0x5400/4]=0x33221100; fail.regs[0x5404/4]=0x80005544;
    if (net_e1000_init(state,sizeof(state),&ops,&fail,0x8086,0x100e,REG_BYTES)) return 17;
    if (fail.free_count!=3) return 18;
    puts("E1000 driver mock tests passed");
    return 0;
}


