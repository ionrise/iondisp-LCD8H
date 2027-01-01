/*
 * ion_desc.h - descriptions of the controller settings layouts (IONRISE_PROTOCOL.md section 8):
 * name, offset, type, scaling to real units, range, live/reboot.
 */
#ifndef ION_DESC_H
#define ION_DESC_H
#include <stdint.h>

enum { DT_I32, DT_U32, DT_U16, DT_U8, DT_I8, DT_FLAG32, DT_FLAG8 };

#define DF_REBOOT  0x01   /* only takes effect after a controller reboot */
#define DF_BASIC   0x02   /* also shown on the Basic page */
#define DF_UNSET0  0x04   /* stored 0 is valid and means unset (phase trip / owner default) */

/* roles let the Basic page find the same setting in different layouts */
enum { ROLE_NONE, ROLE_SPEED_LIMIT, ROLE_WHEEL_MM, ROLE_BATT_CURRENT, ROLE_PHASE_CURRENT,
       ROLE_REGEN_CURRENT, ROLE_THROTTLE, ROLE_LEGAL, ROLE_WALK_CURRENT, ROLE_ABS_CURRENT };

/* EBiCS layout 0x01: max phase current trip at offset 200, CRC-32 at 252.
 * Owner range on all controller variants: 5.0 .. 110.0 A (5000 .. 110000 mA).
 * The editor also stays at or above the configured phase current, and at or below the owner trip. */
#define ION_ABS_OFF          200
#define ION_ABS_CRC_OFF      252
#define ION_ABS_MIN_MA       5000
#define ION_ABS_MAX_MA       110000
#define ION_SETTINGS_SIZE    256

typedef struct {
    const char *name;     /* <= 12 chars, shown in the menu */
    uint16_t off;         /* byte offset in the block */
    uint8_t  type;        /* DT_* */
    uint8_t  bit;         /* bit number for DT_FLAG* */
    int32_t  mul, div;    /* shown = raw * mul / div (shown is x10^dec) */
    uint8_t  dec;         /* decimals of the shown value */
    const char *unit;
    int32_t  min, max, step;   /* in shown units (x10^dec) */
    uint8_t  flags;       /* DF_* */
    uint8_t  role;        /* ROLE_* */
} ion_desc_t;

typedef struct {
    uint8_t layout_id, layout_ver;
    uint16_t size;
    const ion_desc_t *items;
    uint8_t count;
} ion_layout_t;

const ion_layout_t *ion_layout_find(uint8_t id, uint8_t ver);

/* Lishui Hall limits by controller firmware, raw counts of 38 mA and mA. Older firmware keeps 37 A / 37.6 A. */
#define ION_PHASE_RAW_OLD    973
#define ION_PHASE_RAW_V19    1316
#define ION_TRIP_MA_OLD      37582
#define ION_TRIP_MA_V19      74974
extern uint16_t ion_phase_raw_max;        /* of the connected controller */

int32_t ion_desc_get(const ion_desc_t *d, const uint8_t *block);          /* shown units */
void    ion_desc_set(const ion_desc_t *d, uint8_t *block, int32_t shown);
void    ion_desc_format(const ion_desc_t *d, int32_t shown, char *out, int n); /* "25.0 A" */

/* phase trip: little-endian int32 mA at offset 200. 0 = unset (owner / board default). */
int32_t ion_abs_get_ma(const uint8_t *block);
void    ion_abs_put_ma(uint8_t *block, int32_t ma);

/* recompute the block's own integrity field (CRC-32 / KT checksum).
 * Bytes 200..203 are left unchanged so an older edit path cannot wipe the field. */
void    ion_layout_seal(const ion_layout_t *L, uint8_t *block);
uint32_t ion_crc32(const uint8_t *p, uint32_t n);

#endif
