
#ifndef PIC_H
#define PIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

	void pic_init(void);
	void pic_send_eoi(uint8_t irq);
	void pic_set_mask(uint8_t irq);
	void pic_clear_mask(uint8_t irq);

#ifdef __cplusplus
}
#endif

#endif
