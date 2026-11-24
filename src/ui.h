#ifndef UI_H
#define UI_H
#include <stdint.h>

typedef struct {
    uint16_t speed_x10;     /* km/h * 10 */
    uint8_t  assist, walk, light;
    int16_t  power_w;
    int16_t  motor_temp_c;  /* -128 = unknown */
    int16_t  ctrl_temp_c;   /* -128 = unknown */
    uint8_t  err_code;      /* shown as two hex digits: 0x30 -> "E30"; 0 = no fault */
    const char *err_text;   /* English name, translated on screen */
    uint32_t vbat_mv;
    uint8_t  batt_pct;
    uint32_t trip_m, odo_m;
    int16_t  batt_dA;       /* battery current 0.1 A, INT16_MIN = unknown */
    int16_t  phase_dA;      /* INT16_MIN = unknown */
    uint8_t  cadence;       /* 255 = unknown */
    uint8_t  assist_used;   /* 0..255 */
} ui_data_t;

enum { SCR_MAIN, SCR_TRIP, SCR_LIVE, SCR_COUNT };

void ui_full_redraw(void);
void ui_update(const ui_data_t *d);
void ui_next_screen(void);
void ui_power_sample(int16_t w);    /* once per second, for the power graph */
void ui_message(const char *msg);
void ui_boot_logo(void);
#endif
