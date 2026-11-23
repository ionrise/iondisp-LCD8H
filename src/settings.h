#ifndef SETTINGS_H
#define SETTINGS_H
#include <stdint.h>
typedef struct {
    uint32_t magic;
    uint16_t wheel_circ_mm;   /* for speed/odo computed on the display */
    uint8_t  max_speed, wheel_code;
    uint8_t  p1, p2, p3, p4, p5;
    uint8_t  c1, c2, c4, c5, c12, c13, c14;
    uint8_t  cells;           /* series cells, for battery % */
    uint8_t  assist;          /* last assist level */
    uint8_t  brightness;      /* backlight %, 10..100 */
    uint8_t  units;           /* 0 = km/h + km, 1 = mph + miles */
    uint32_t vbat_cal;        /* mV at ADC full scale (4095), calibrate in menu */
    uint32_t odo_m;           /* odometer baseline, metres (latest value lives in the journal) */
    uint32_t crc;
} settings_t;
extern settings_t g_set;
void settings_load(void);
void settings_save(void);     /* journals the odometer; rewrites settings only if they changed */
#endif
