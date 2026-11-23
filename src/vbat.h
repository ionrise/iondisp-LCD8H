#ifndef VBAT_H
#define VBAT_H
#include <stdint.h>
void vbat_init(void);
uint32_t vbat_mv(void);        /* filtered battery voltage in mV */
uint8_t  vbat_percent(uint32_t mv, uint8_t cells);
#endif
