/*
 * ionlink.h - IONRISE protocol, display (master) side. See protocol/IONRISE_PROTOCOL.md.
 */
#ifndef IONLINK_H
#define IONLINK_H
#include <stdint.h>
#include "ion_desc.h"

typedef struct {
    uint16_t speed_x100;      /* 0.01 km/h, 0xFFFF unknown */
    uint16_t volt_x100;       /* 0.01 V */
    int16_t  batt_dA;         /* 0.1 A */
    int16_t  phase_dA;
    int8_t   motor_temp, ctrl_temp;
    uint8_t  cadence, throttle;
    uint16_t torque;
    uint8_t  assist_used, duty;
    uint16_t status, errors;
    uint8_t  error_code;
    uint8_t  progress;        /* action: 0..100 % while ION_ST_BUSY, else ION_PROG_* (0 = none) */
} ion_telem_t;

enum { IL_OFF, IL_HELLO, IL_AUTH, IL_READ, IL_PUSH, IL_APPLY, IL_RUN };

typedef struct {               /* controller profile, stored in display flash */
    uint32_t magic;
    uint8_t  family, layout_id, layout_ver, reserved;
    uint16_t size, reserved2; /* reserved2: owner max-phase-current trip, mA, 0 unknown */
    uint32_t synced;          /* block id (CRC) both sides agreed on last time */
    uint32_t base;            /* id of the controller's OWN stored block, last seen (source flash/compiled) */
    uint8_t  data[256];
    uint32_t crc;
} ion_profile_t;

extern ion_profile_t g_profile;

void ionlink_init(void);
void ionlink_stop(void);
void ionlink_rx_byte(uint8_t b);                 /* UART RX interrupt */
void ionlink_poll(uint32_t now_ms);              /* main loop */
void ionlink_control(uint8_t assist, uint8_t level, uint8_t levels, uint8_t flags,
                     uint16_t speed_limit, uint8_t power_pct, uint8_t walk_x10);
void ionlink_stats(uint32_t *ok, uint32_t *miss);  /* answers received / missed */

uint8_t  ionlink_state(void);                    /* IL_* */
uint8_t  ionlink_comm_ok(void);                  /* telemetry is flowing */
uint8_t  ionlink_ever_linked(void);
const ion_telem_t *ionlink_telem(void);
uint8_t  ionlink_settings_rejected(void);
uint8_t  ionlink_abs_range(void);                 /* SET_APPLY returned RANGE for the phase trip */
int32_t  ionlink_abs_owner_ma(void);              /* owner trip from the controller's own block, 0 unknown */
void     ionlink_abs_range_clear(void);
uint16_t ionlink_caps(void);
uint8_t  ionlink_family(void);
uint16_t ionlink_fw_version(void);
uint32_t ionlink_batt_full_mv(void);           /* controller's full-charge voltage, mV, 0 unknown */
uint8_t  ionlink_source(void);                   /* ION_SRC_* from HELLO */

/* controller settings profile */
const ion_layout_t *ionlink_layout(void);        /* layout of the stored profile, 0 if none */
uint8_t  ionlink_profile_valid(void);
void     ionlink_profile_changed(void);          /* save to flash and push to the controller */
void     ionlink_import(void);                   /* next sync copies the controller block into the profile */
void     ionlink_action(uint8_t action);         /* ION_ACT_* */

#endif
