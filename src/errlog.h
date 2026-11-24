/* errlog.h - fault log in flash (code + odometer), newest first */
#ifndef ERRLOG_H
#define ERRLOG_H
#include <stdint.h>

#define ERRLOG_SHOW 16

void    errlog_init(void);
void    errlog_add(uint8_t code, uint32_t odo_m);   /* call on every new fault (edge) */
uint8_t errlog_count(void);                         /* entries available, <= ERRLOG_SHOW */
void    errlog_get(uint8_t i, uint8_t *code, uint32_t *odo_m);   /* 0 = newest */
void    errlog_clear(void);

#endif
