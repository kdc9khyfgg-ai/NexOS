
#ifndef GDT_H
#define GDT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

	void gdt_init(void);

	uint16_t gdt_read_tr(void);

#ifdef __cplusplus
}
#endif

#endif
