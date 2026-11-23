#ifndef UI_H
#define UI_H
#include <stdint.h>
typedef struct {
    uint16_t speed_x10;     /* km/h * 10 */
    uint8_t  assist, walk, light;
    uint16_t power_w;
    int16_t  motor_temp_c;
    uint8_t  error;         /* 0 = ok, 30 = comms lost */
    uint32_t vbat_mv;
    uint8_t  batt_pct;
    uint32_t trip_m, odo_m;
} ui_data_t;
void ui_main_full_redraw(void);
void ui_main_update(const ui_data_t *d);
void ui_main_next_field(void);
void ui_menu_enter(void);
int  ui_menu_handle(void);   /* returns 0 when menu exited */
void ui_message(const char *msg);
void ui_boot_logo(void);
#endif
