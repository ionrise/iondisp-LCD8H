/* lang.c - Czech / English texts (UTF-8). g_set.lang: 0 = čeština, 1 = English. */
#include "lang.h"
#include "settings.h"
#include <string.h>

static const char *const T[S_COUNT][2] = {
    [S_KMH] = {"km/h", "km/h"},           [S_MPH] = {"mph", "mph"},
    [S_KM] = {"km", "km"},                [S_MI] = {"mi", "mi"},
    [S_ASSIST] = {"ASISTENCE", "ASSIST"}, [S_WALK] = {"CHŮZE", "WALK"},
    [S_TRIP] = {"Trasa", "Trip"},         [S_RANGE] = {"Dojezd", "Range"},
    [S_ODO] = {"Celkem", "Odometer"},
    [S_SCR_TRIP] = {"JÍZDA", "TRIP"},     [S_SCR_LIVE] = {"MOTOR A BATERIE", "MOTOR & BATTERY"},
    [S_DISTANCE] = {"Vzdálenost", "Distance"},   [S_RIDE_TIME] = {"Čas jízdy", "Ride time"},
    [S_AVG] = {"Průměr", "Average"},             [S_MAX] = {"Maximum", "Maximum"},
    [S_ENERGY] = {"Energie", "Energy"},          [S_CONSUMPTION] = {"Spotřeba", "Consumption"},
    [S_BATTERY] = {"Baterie", "Battery"},        [S_CHARGE_USED] = {"Odebráno", "Charge used"},
    [S_VMIN] = {"Min. napětí", "Min. voltage"},  [S_POWER] = {"Výkon", "Power"},
    [S_CURRENT] = {"Proud", "Current"},          [S_VOLTAGE] = {"Napětí", "Voltage"},
    [S_PHASE] = {"Fázový proud", "Phase curr."}, [S_MOTOR_TEMP] = {"Tepl. motoru", "Motor temp"},
    [S_CTRL_TEMP] = {"Tepl. ŘJ", "Ctrl temp"}, [S_CADENCE] = {"Kadence", "Cadence"},
    [S_ASSIST_USED] = {"Asist. skut.", "Assist used"}, [S_POWER_60S] = {"Výkon 60 s", "Power 60 s"},
    [S_SETTINGS] = {"NASTAVENÍ", "SETTINGS"},    [S_ADVANCED] = {"POKROČILÉ", "ADVANCED"},
    [S_NEVER] = {"NIKDY", "NEVER"},              [S_AUTO] = {"AUTO", "AUTO"},
    [S_ON] = {"ZAP", "ON"},                      [S_OFF] = {"VYP", "OFF"},
    [S_BYE] = {"NASHLE", "BYE"},                 [S_ERRLOG] = {"- ZÁZNAM CHYB -", "- ERROR LOG -"},
    [S_NO_ERRORS] = {"žádné chyby", "no errors"},
    [S_HALL_TITLE] = {"DETEKCE HALL", "HALL DETECTION"}, [S_HALL_1] = {"Zvedni kolo", "Lift the"},
    [S_HALL_2] = {"s motorem", "motor wheel"},   [S_HALL_3] = {"nad zem.", "off the ground."},
    [S_HALL_4] = {"Motor se roztočí.", "The motor will spin."},
    [S_START] = {"spustit", "start"},            [S_BACK] = {"zpět", "back"},
    [S_MOTOR_TITLE] = {"DETEKCE MOTORU", "MOTOR DETECTION"},
    [S_MOTOR_4] = {"Motor se ~5 s točí.", "The motor turns ~5 s."},
    [S_RUNNING] = {"probíhá", "running"},      [S_FAILED] = {"nepovedlo se", "failed"},
    [S_BRAKE_ABORT] = {"brzda = přerušit", "brake = abort"},
    [S_NO_ANSWER] = {"ŘJ neodpovídá", "no answer"}, [S_ANY_KEY] = {"tlačítko = zpět", "any key = back"},
    [S_CHANGE] = {"změna", "change"},            [S_NEXT_DIGIT] = {"další číslice", "next digit"},
    [S_DONE] = {"hotovo", "done"},               [S_HOLD_SAVE] = {"držet: uložit", "hold: save"},
    [S_D_TENTHS] = {"desetiny", "tenths"},       [S_D_UNITS] = {"jednotky", "units"},
    [S_D_TENS] = {"desítky", "tens"},            [S_D_HUNDREDS] = {"stovky", "hundreds"},
    [S_D_THOUSANDS] = {"tisíce", "thousands"},
    [S_I_FW] = {"Firmware", "Firmware"},         [S_I_CHIP] = {"Čip", "Chip"},
    [S_I_PANEL] = {"Panel", "Panel"},            [S_I_CTRL] = {"Řídicí jednotka", "Controller"},
    [S_I_LINK] = {"Spojení", "Link"},            [S_I_UPTIME] = {"Zapnuto", "Uptime"},
    [S_I_ERRORS] = {"Chyby", "Errors"},          [S_ERRS] = {"chyb", "errors"},
    [S_NONE] = {"žádné", "none"},
    [S_L_YOU] = {"TY", "YOU"},
    [S_L_PEAK] = {"ŠPIČKA", "PEAK"},
    [S_L_RATIO] = {"poměr asistence", "assist ratio"},
    [S_L_NOW] = {"teď", "now"},
    [S_L_CAD] = {"KADENCE", "CADENCE"},
    [S_L_CAD_AVG] = {"PRŮM. KAD.", "AVG CAD."},
    [S_L_CAD_MAX] = {"MAX KAD.", "MAX CAD."},
    [S_L_YOU_AVG] = {"TY PRŮMĚR", "AVG YOU"},
    [S_L_RIDETIME] = {"ČAS JÍZDY", "RIDING TIME"},
    [S_L_TOTAL] = {"CELKEM", "TOTAL"},
    [S_L_AVG] = {"PRŮMĚR", "AVG"},
    [S_L_MAX] = {"MAXIMUM", "MAX"},
    [S_L_ENERGY] = {"ENERGIE", "ENERGY"},
    [S_L_WH_LEFT] = {"Wh zbývá", "Wh left"},
    [S_L_RANGE_LVL] = {"DOJEZD PODLE STUPNĚ", "RANGE BY LEVEL"},
    [S_L_VOLT] = {"NAPĚTÍ", "VOLTAGE"},
    [S_L_CELL] = {"NA ČLÁNEK", "PER CELL"},
    [S_L_VMIN] = {"MINIMUM", "MINIMUM"},
    [S_L_USED] = {"ODEBRÁNO", "USED"},
    [S_L_MOTOR] = {"MOTOR", "MOTOR"},
    [S_L_CTRL] = {"ŘÍDICÍ J.", "CONTROLLER"},
    [S_L_BATT] = {"BATERIE", "BATTERY"},
    [S_L_PHASE] = {"FÁZE", "PHASE"},
    [S_L_ASSIST] = {"ASISTENCE", "ASSIST"},
    [S_L_DUTY] = {"STŘÍDA", "DUTY"},
    [S_L_THROTTLE] = {"PLYN", "THROTTLE"},
    [S_L_DONE] = {"JÍZDA DOKONČENA", "RIDE DONE"},
};

const char *tr(int id) {
    if (id < 0 || id >= S_COUNT) return "";
    const char *s = T[id][g_set.lang ? 1 : 0];
    return s ? s : T[id][1];
}

/* English menu / setting / error name -> Czech */
static const char *const N[][2] = {
    /* menu, display settings */
    {"PAS LEVELS", "STUPNĚ PAS"}, {"BRIGHTNESS", "JAS"}, {"NIGHT BRIGHT", "JAS V NOCI"}, {"UNITS", "JEDNOTKY"},
    {"AUTO OFF", "AUTO VYP"}, {"PROTOCOL", "PROTOKOL"}, {"BATT CELLS", "ČLÁNKY BAT."}, {"BATT AH", "KAPACITA AH"},
    {"VBAT CAL", "KALIB. NAPĚTÍ"}, {"LANGUAGE", "JAZYK"}, {"LEVEL", "STUPEŇ"},
    {"CONTROLLER", "ŘÍDICÍ JEDN."}, {"LINK", "SPOJENÍ"}, {"SETTINGS", "NASTAVENÍ"},
    {"IMPORT CTRL", "NAČÍST Z ŘJ"}, {"HALL DETECT", "DETEKCE HALL"}, {"MOTOR DETECT", "DETEKCE MOTORU"}, {"CTRL REBOOT", "RESTART ŘJ"},
    {"CLEAR ERRORS", "SMAZAT CHYBY"}, {"TRIP RESET", "NULOVAT TRASU"}, {"DISPLAY RESET", "RESET DISPLEJE"},
    {"CLEAR LOG", "SMAZAT ZÁZNAM"}, {"- CONTROLLER -", "- ŘÍDICÍ JEDNOTKA -"},
    {"SEARCHING", "HLEDÁM"}, {"OK", "OK"}, {"SYNC", "SYNCHR."}, {"KT PROTOCOL", "PROTOKOL KT"},
    {"DEFAULTS", "VÝCHOZÍ"}, {"CTRL FLASH", "ULOŽENÉ V ŘJ"}, {"REJECTED", "ODMÍTNUTO"}, {"DISPLAY", "Z DISPLEJE"},
    /* controller settings (EBiCS + KT layouts) */
    {"PHASE CUR", "FÁZOVÝ PROUD"}, {"BATT CUR", "PROUD BAT."}, {"REGEN CUR", "PROUD REKUP."},
    {"REGEN MAX", "REKUPERACE"}, {"CUTOFF", "VYPÍNACÍ NAP."}, {"FULL VOLT", "PLNÉ NAPĚTÍ"},
    {"VOLT RAMP", "NAP. RAMPA"}, {"SPEED LIM", "LIMIT RYCHL."}, {"WHEEL", "OBVOD KOLA"},
    {"GEAR RATIO", "PŘEVOD"}, {"PAS PULSES", "PULZY PAS"}, {"SPD MAGNETS", "MAGNETY RYCHL."},
    {"WALK CUR", "PROUD CHŮZE"}, {"PAS TIMEOUT", "TIMEOUT PAS"}, {"RAMP END", "KONEC RAMPY"},
    {"THR OFFSET", "PLYN OFFSET"}, {"THR MAX", "PLYN MAX"}, {"MTEMP DERATE", "TEPL. OMEZENÍ"},
    {"MTEMP MAX", "TEPL. MAX"}, {"REVERSE", "OPAČNÝ SMĚR"}, {"CUR RAMP", "PROUD. RAMPA"},
    {"FW CUR", "ODBUZ. PROUD"}, {"FW BATT", "ODBUZ. BAT."}, {"FW RAMP", "ODBUZ. RAMPA"}, {"FW VOLT", "ODBUZ. NAP."},
    {"MELODY", "MELODIE"}, {"ASSIST 1", "ASISTENCE 1"}, {"ASSIST 2", "ASISTENCE 2"}, {"ASSIST 3", "ASISTENCE 3"},
    {"ASSIST 4", "ASISTENCE 4"}, {"ASSIST 5", "ASISTENCE 5"}, {"THROTTLE", "PLYN"}, {"LEGAL MODE", "LEGÁLNÍ REŽIM"},
    {"TORQUE SENS", "SNÍMAČ MOMENTU"}, {"DIR DETECT", "DETEKCE SMĚRU"}, {"CELLS", "ČLÁNKY"},
    {"MOTOR CUR", "PROUD MOTORU"}, {"PAS MAGNETS", "MAGNETY PAS"}, {"PAS CADENCE", "KADENCE PAS"},
    {"WHEEL CODE", "KÓD KOLA"}, {"CTRL TYPE", "TYP ŘJ"}, {"POWER RAMP", "RAMPA VÝKONU"},
    {"MOTOR CHAR", "CHARAKT. MOT."}, {"NO MELODY", "BEZ MELODIE"},
    {"WALK SPEED", "RYCHLOST CHŮZE"}, {"TORQUE GAIN", "KALIB. MOMENTU"}, {"BATTERY CAP", "KAPACITA BATERIE"},
    {"PHASE TRIP", "TRIP FÁZE"}, {"UNSET", "VÝCHOZÍ"}, {"TRIP RANGE", "TRIP LIMIT"},
    {"SPEED LIMIT", "LIMIT RYCHLOSTI"}, {"WHEEL CIRC", "OBVOD KOLA"},
    /* errors */
    {"OVERCURRENT", "NADPROUD"}, {"MOTOR PHASE", "FÁZE MOTORU"}, {"HALL SENSOR", "HALL SNÍMAČ"},
    {"BRAKE", "BRZDA"}, {"MOTOR HOT", "MOTOR PŘEHŘÁTÝ"}, {"CTRL HOT", "ŘJ PŘEHŘÁTÁ"},
    {"LOW VOLTAGE", "NÍZKÉ NAPĚTÍ"}, {"HIGH VOLTAGE", "VYSOKÉ NAPĚTÍ"}, {"MOTOR STALL", "MOTOR ZABLOK."},
    {"TORQUE SENS", "SNÍMAČ MOMENTU"}, {"SPEED SENS", "SNÍMAČ RYCHL."}, {"NO COMMS", "BEZ KOMUNIKACE"},
    {"SETTINGS REJ", "NASTAV. ODMÍTNUTO"}, {"TRIP RANGE", "TRIP LIMIT"}, {"CTRL ERROR", "CHYBA ŘJ"},
    {"THROTTLE ERR", "CHYBA PLYNU"}, {"CURRENT SENS", "SNÍMAČ PROUDU"}, {"BATT TEMP", "TEPLOTA BAT."},
};

const char *tr_name(const char *en) {
    if (g_set.lang) return en;
    for (unsigned i = 0; i < sizeof N / sizeof N[0]; i++) if (!strcmp(N[i][0], en)) return N[i][1];
    return en;
}
