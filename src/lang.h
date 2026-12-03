/* lang.h - Czech / English texts. Strings are UTF-8 (rendered by font.c). */
#ifndef LANG_H
#define LANG_H

enum {
    S_KMH, S_MPH, S_KM, S_MI, S_ASSIST, S_WALK, S_TRIP, S_RANGE, S_ODO,
    S_SCR_TRIP, S_SCR_LIVE, S_DISTANCE, S_RIDE_TIME, S_AVG, S_MAX, S_ENERGY, S_CONSUMPTION,
    S_BATTERY, S_CHARGE_USED, S_VMIN, S_POWER, S_CURRENT, S_VOLTAGE, S_PHASE, S_MOTOR_TEMP,
    S_CTRL_TEMP, S_CADENCE, S_ASSIST_USED, S_POWER_60S,
    S_SETTINGS, S_ADVANCED, S_NEVER, S_AUTO, S_ON, S_OFF, S_BYE, S_ERRLOG, S_NO_ERRORS,
    S_HALL_TITLE, S_HALL_1, S_HALL_2, S_HALL_3, S_HALL_4, S_START, S_BACK,
    S_MOTOR_TITLE, S_MOTOR_4, S_RUNNING, S_FAILED, S_BRAKE_ABORT, S_NO_ANSWER, S_ANY_KEY,
    S_CHANGE, S_NEXT_DIGIT, S_DONE, S_HOLD_SAVE, S_D_TENTHS, S_D_UNITS, S_D_TENS, S_D_HUNDREDS, S_D_THOUSANDS,
    S_I_FW, S_I_CHIP, S_I_PANEL, S_I_CTRL, S_I_LINK, S_I_UPTIME, S_I_ERRORS, S_ERRS, S_NONE,
    S_COUNT
};

const char *tr(int id);
const char *tr_name(const char *en);   /* translates a menu / setting / error name, or returns it */

#endif
