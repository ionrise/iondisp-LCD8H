/*
 * ride.h - ride computer: trip statistics, battery state of charge, range estimate.
 */
#ifndef RIDE_H
#define RIDE_H
#include <stdint.h>

#define RIDE_NO_CURRENT  INT32_MIN

typedef struct {
    uint32_t dist_m;         /* trip distance */
    uint32_t moving_s;       /* time with speed > 0 */
    uint16_t max_x10;        /* km/h x10 */
    uint16_t avg_x10;        /* moving average speed */
    int32_t  wh_x10;         /* energy used on the trip, Wh x10 (regen subtracts) */
    uint16_t whkm_x10;       /* consumption Wh/km x10 (0 = unknown) */
    uint32_t mah_used;       /* charge drawn since power on */
    uint8_t  soc;            /* battery state of charge 0..100 % */
    uint8_t  soc_valid;
    int16_t  range_km;       /* -1 = not known yet ("--") */
    uint32_t vmin_mv;        /* lowest battery voltage under load this trip */
    uint32_t vstart_mv;      /* resting voltage at power on */
    uint8_t  cad_avg, cad_max;        /* pedalling cadence on the trip, rpm (average while pedalling) */
    uint16_t rider_avg_w, rider_max_w;   /* rider's power, W (average while pedalling, peak of ~1 s) */
    uint32_t rider_wh_x10;   /* rider's energy on the trip, Wh x10 */
    uint8_t  has_cadence, has_rider;  /* the controller reports these */
} ride_t;

void ride_init(void);
/* every ~100 ms: speed, battery voltage, battery current (mA, RIDE_NO_CURRENT if unknown),
 * electrical power (W, used when the current is unknown) */
void ride_update(uint32_t dt_ms, uint16_t speed_x10, uint32_t volt_mv, int32_t current_ma, int32_t power_w);
void ride_reset_trip(void);
void ride_soc_restart(void);                  /* cell count changed: take the % from the voltage again */
/* every ~100 ms with ride_update: cadence (255 unknown) and rider power (W, <0 unknown) */
void ride_rider(uint32_t dt_ms, uint8_t cadence, int32_t rider_w);
/* current assist level (0..9) and walk assist, for the consumption learned per level */
void ride_set_level(uint8_t level, uint8_t walk);
uint32_t ride_rem_wh_x10(void);               /* energy left in the battery, Wh x10 (0 if unknown) */
int16_t  ride_range_level(uint8_t level);     /* km on the rest of the battery at that level, -1 unknown */
const ride_t *ride_get(void);
/* speed over the trip for the ride chart: up to 120 points (km/h x10, stops included), oldest first;
 * when full, pairs are merged and every point covers twice the time. Returns the number of points. */
uint8_t  ride_hist(const uint16_t **pts);
uint16_t ride_hist_ver(void);                 /* changes with every new point */
uint8_t ride_ocv_soc(uint32_t mv, uint8_t cells);   /* resting-voltage based % */

#endif
