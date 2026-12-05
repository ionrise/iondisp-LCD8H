#ifndef UI_H
#define UI_H
#include <stdint.h>

typedef struct {
    uint16_t speed_x10;     /* km/h * 10 */
    uint8_t  assist, walk, light;
    int16_t  power_w;       /* battery power, negative = regen */
    int16_t  rider_w;       /* rider's power from the torque sensor, -1 = unknown */
    int16_t  torque_dnm;    /* rider's torque 0.1 Nm, -1 = unknown */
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
    uint8_t  has_assist_used;
    uint8_t  throttle;      /* 0..100 %, 255 = no throttle */
    uint16_t power_full_w;  /* full scale of the power arc */
    uint16_t regen_full_w;  /* full scale of the regen arc */
    uint8_t  duty;          /* PWM duty 0..100 %, 255 = unknown */
    int16_t  batt_full_dA;  /* gauge full scale: the controller's battery current limit, 0 = unknown */
    int16_t  phase_full_dA; /* phase current limit, 0 = unknown */
} ui_data_t;

enum { SCR_MAIN, SCR_POWER, SCR_RIDE, SCR_BATT, SCR_MOTOR, SCR_COUNT };

void ui_full_redraw(void);
void ui_update(const ui_data_t *d);
void ui_next_screen(void);
void ui_power_sample(int16_t motor_w, int16_t rider_w);   /* once per second, for the power graph */
void ui_message(const char *msg);
void ui_bye(const ui_data_t *d);         /* switch-off: ride summary (or BYE when nothing was ridden) */
void ui_boot_logo(void);
/* INFO page (UP + DOWN after the menu window): n rows of name / value */
void ui_info(const char *const *names, const char *const *vals, int n, int err_row);

/* drawing helpers shared with the menu */
void ui_vu(int x0, int w, int top, int bottom, int base, uint8_t align,
           const char *val, const char *unit, const void *fv, const void *fu,
           uint16_t cv, uint16_t cu, int gap);
int  ui_text(int x, int base, const char *s, const void *f, uint16_t fg);   /* baseline-anchored, returns end x */
void ui_rrect(int x, int y, int w, int h, int r, uint16_t c);              /* filled rounded rectangle */

#endif
