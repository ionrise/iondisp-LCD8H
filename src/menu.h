#ifndef MENU_H
#define MENU_H
#include <stdint.h>
void    menu_enter(void);
uint8_t menu_handle(uint32_t dt_ms);   /* call every UI tick; returns 0 when the menu closed */
extern volatile uint8_t menu_trip_reset;   /* set by TRIP RESET, cleared by main */
#endif
