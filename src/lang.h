/* lang.h - Czech / English texts. Strings are UTF-8 (rendered by font.c). */
#ifndef LANG_H
#define LANG_H

enum {
    S_KMH, S_MPH, S_KM, S_MI, S_ASSIST, S_WALK, S_TRIP, S_RANGE, S_ODO,
    S_SCR_TRIP, S_SCR_LIVE, S_DISTANCE, S_RIDE_TIME, S_AVG, S_MAX, S_ENERGY, S_CONSUMPTION,
    S_BATTERY, S_CHARGE_USED, S_VMIN, S_POWER, S_CURRENT, S_VOLTAGE, S_PHASE, S_MOTOR_TEMP,
    S_CTRL_TEMP, S_CADENCE, S_ASSIST_USED, S_POWER_60S,
    S_SETTINGS, S_ADVANCED, S_NEVER, S_AUTO, S_ON, S_OFF, S_BYE, S_ERRLOG, S_NO_ERRORS,
    S_COUNT
};

const char *tr(int id);
const char *tr_name(const char *en);   /* translates a menu / setting / error name, or returns it */

#endif
