#ifndef MENU_H
#define MENU_H
#include <stdint.h>
void    menu_enter(void);
uint8_t menu_handle(void);   /* call every UI tick; returns 0 when the menu closed */
#endif
