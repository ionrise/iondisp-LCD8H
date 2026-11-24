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
    uint8_t  proto;           /* 0 = auto (IONRISE, else KT), 1 = IONRISE, 2 = KT */
    uint8_t  pas_levels;      /* 3..9 */
    uint8_t  level_pct[9];    /* assist % of levels 1..9 */
    uint8_t  auto_off_min;    /* 0 = never */
    uint8_t  batt_ah;         /* battery capacity Ah (0 = 14) */
    uint8_t  night_pct;       /* backlight % while the light is on (0 = 40) */
    uint8_t  lang;            /* 0 = čeština, 1 = English */
    uint32_t vbat_cal;        /* mV at ADC full scale (4095), calibrate in menu */
    uint32_t odo_m;           /* odometer baseline, metres (latest value lives in the journal) */
    uint32_t crc;
} settings_t;
extern settings_t g_set;
void settings_load(void);
void settings_save(void);     /* journals the odometer; rewrites settings only if they changed */
void settings_default_levels(void);
void settings_reset_display(void);    /* display defaults, odometer kept */   /* level_pct[] = KingMeter default table for pas_levels */
void settings_store_page(uint32_t addr, const void *data, unsigned len);   /* erase 1 KB page + program */
void settings_program(uint32_t addr, const void *data, unsigned len);      /* program erased flash */
#endif
