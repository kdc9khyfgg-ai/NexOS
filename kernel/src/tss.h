
#ifndef TSS_H
#define TSS_H

#include <stdint.h>

struct tss {
    uint32_t reserved0;

    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;

    uint64_t reserved1;

    uint64_t ist1;
    uint64_t ist2;
    uint64_t ist3;
    uint64_t ist4;
    uint64_t ist5;
    uint64_t ist6;
    uint64_t ist7;

    uint64_t reserved2;

    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed));

#ifdef __cplusplus

static_assert(sizeof(struct tss) == 104,
    "Error: tamaño incorrecto de TSS");

extern "C" {

#else

_Static_assert(sizeof(struct tss) == 104,
    "Error: tamaño incorrecto de TSS");

#endif

void tss_init(void);
struct tss* tss_get(void);

#ifdef __cplusplus
}
#endif

#endif

