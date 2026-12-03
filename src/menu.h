#ifndef MENU_H
#define MENU_H
#include <stdint.h>
void    menu_enter(void);
uint8_t menu_handle(uint32_t dt_ms);   /* call every UI tick; returns 0 when the menu closed */
extern volatile uint8_t menu_trip_reset;
#ifdef UISIM
void menu_sim_detect(uint8_t act, uint8_t stage);   /* screenshots: 0 confirm, 1 running, 2 done, 3 failed */
#endif
extern uint8_t g_torque_seen;              /* the controller reports a torque sensor (menu shows its gain) */   /* set by TRIP RESET, cleared by main */
#endif
