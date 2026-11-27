/* burner_fan.h - SRS Burner's fan rules (SRS 3.0): the amdgpu OverDrive fan files read as numbers, and the checks every
 * fan change must pass. Pure: no I/O, no globals, no allocation - shared by srs-burnerd (the authority: it checks again
 * right before it writes), the window, the command line and the fuzz target.
 *
 * The files (amdgpu_pm.c, smu_v14_0_2_ppt.c, Linux 7.4; read on an RX 9070 XT, read only):
 *   gpu_od/fan_ctrl/fan_curve              "OD_FAN_CURVE:\n0: 25C 15%\n... 4: 80C 100%\nOD_RANGE:\n
 *                                           FAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n"
 *                                           (five points on SMU 13 / 14; the temperature is the hotspot's). "P T S" stages
 *                                           point P - and switches the staged table to the manual curve -, "c" commits
 *                                           the driver's WHOLE OverDrive table, "r" puts the card's own fan curve back
 *                                           (automatic) and commits the whole table too
 *   gpu_od/fan_ctrl/fan_zero_rpm_enable    "FAN_ZERO_RPM_ENABLE:\n1\nOD_RANGE:\nZERO_RPM_ENABLE: 0 1\n"
 *   gpu_od/fan_ctrl/fan_zero_rpm_stop_temperature
 *                                          "FAN_ZERO_RPM_STOP_TEMPERATURE:\n30\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 30 80\n"
 * SRS never writes hwmon pwm1 / pwm1_enable (on RDNA 4 pwm1 is read-only and pwm1_enable does not exist: smu_v14_0_2
 * has no set_fan_speed_pwm / set_fan_control_mode), fan_minimum_pwm or fan_target_temperature (writing either switches
 * the card's fan back to its automatic mode and off the curve), or the acoustic thresholds.
 *
 * SRS's own fan rules (the owner's: a safe minimum and a hard temperature fallback, never a curve that lets the card
 * overheat; the fallback lives IN the curve the card's firmware runs - a watcher in SRS would stop with SRS):
 *   - exactly the card's number of points, temperatures rising (each at least 1 C above the one before), speeds never
 *     falling, every value inside the driver's own range (OD_RANGE);
 *   - no point below BF_MIN_PCT (and never below the driver's lowest);
 *   - every point on or above the FLOOR LINE: BF_MIN_PCT up to BF_FLOOR_FROM_C, then rising in a straight line to 100 %
 *     at BF_FULL_C. The line bends upward only, so the straight pieces the firmware draws between two allowed points
 *     stay on or above it too;
 *   - the FIRST point at max(BF_FLOOR_FROM_C, the driver's lowest temperature) or lower (3.0 phase 10 triple check: what
 *     a card's firmware does below a curve's first point is not known, so the curve itself covers the range from idle up);
 *   - the LAST point is 100 % at BF_FULL_C or lower: from there up the curve asks for full speed;
 *   - zero RPM (fans may stop when cool): on or off, and a stop temperature SRS writes is at most BF_ZERO_STOP_MAX_C
 *     (inside the driver's range). Turning it ON needs the stop temperature that will be in force - the one asked for, or
 *     else the one the card shows - to be at most BF_ZERO_STOP_MAX_C and known (a card without the stop temperature
 *     file, or whose file cannot be read: refused). A curve is not set while zero RPM is on with a stop temperature above
 *     BF_ZERO_STOP_MAX_C or not known: the fans could stand still while the curve asks for its safe minimum (3.0 phase 10
 *     triple check).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef BURNER_FAN_H
#define BURNER_FAN_H

#include <limits.h>
#include <stddef.h>

#define BF_NONE INT_MIN             /* a number the file does not give */
#define BF_MAX_PTS 8
#define BF_MIN_PCT 15               /* no point of a curve SRS writes is slower (the curve one RX 9070 XT showed - LACT may have set it - starts at 15 %; 15 % is also the driver's lowest there) */
#define BF_FLOOR_FROM_C 40          /* the floor line: BF_MIN_PCT up to here ... */
#define BF_FULL_C 85                /* ... then up in a straight line to 100 % here: the curve's last point is 100 % at or below it */
#define BF_ZERO_STOP_MAX_C 50       /* the highest zero-RPM stop temperature SRS writes */
#define BF_POINTS_TEXT 160          /* "40:30,55:45,70:70,80:90,85:100" and more */

typedef struct { int t_c, pct; } bf_pt;

typedef struct {
    int n;                          /* the points the file shows (0 = none: not a curve file) */
    bf_pt p[BF_MAX_PTS];
    int t_lo, t_hi, s_lo, s_hi;     /* the driver's range (OD_RANGE); BF_NONE = not shown */
} bf_curve;

typedef struct {
    int have;                       /* the file was read and holds its value */
    int v, lo, hi;                  /* the value and the driver's range (BF_NONE = not shown) */
} bf_value;

/* "OD_FAN_CURVE:\n0: 25C 15%\n...OD_RANGE:\n..." -> c. 0 = a curve (at least one point, points numbered 0, 1, 2, ...
   in order, every number whole); -1 = not a fan curve file as amdgpu prints it */
int bf_parse_curve(const char *text, bf_curve *c);
/* a one-value fan file ("FAN_ZERO_RPM_ENABLE:\n1\nOD_RANGE:\nZERO_RPM_ENABLE: 0 1\n"); head is its first line without
   the colon, key the range's word ("ZERO_RPM_ENABLE"). 0 = read (v->have) */
int bf_parse_value(const char *text, const char *head, const char *key, bf_value *v);
/* a curve as the user or a request gives it: "40:30,55:45,70:70,80:90,85:100" (temperature C : speed %, comma between,
   no spaces, whole numbers 0 .. 255). 0 = read (*n points); -1 = why says what is wrong */
int bf_parse_points(const char *s, bf_pt *out, int max, int *n, char *why, size_t wn);
/* the points as that text again, and in words ("40 C 30 %, 55 C 45 %, ...") */
const char *bf_points_text(const bf_pt *p, int n, char *b, size_t bn);
const char *bf_points_words(const bf_pt *p, int n, char *b, size_t bn);
/* the floor line at t (percent): BF_MIN_PCT up to BF_FLOOR_FROM_C, 100 at BF_FULL_C and above, rounded UP */
int bf_floor_pct(int t_c);
/* may SRS write this curve to a card whose fan_curve file reads card? 0 = yes; -1 = why says the first rule it breaks */
int bf_check_curve(const bf_curve *card, const bf_pt *want, int n, char *why, size_t wn);
/* the temperature from which the curve runs the fans at full speed (its first 100 % point; BF_NONE = never): the
   number the user types to confirm a curve */
int bf_full_c(const bf_pt *p, int n);
/* does the card's file show exactly these points (the read-back)? 1 = yes */
int bf_curve_is(const bf_curve *card, const bf_pt *want, int n);
/* may SRS set zero RPM to enable (0 / 1), with the stop temperature stop_c (BF_NONE = leave it), on a card whose files
   read en and stop (NULL = no such file, or it cannot be read)? 0 = yes; BF_REFUSED = why (the driver's range, a
   setting the card does not offer); BF_UNSAFE = why (against SRS's fan rules: a stop temperature above
   BF_ZERO_STOP_MAX_C, asked for or - turning it on without one - the card's own, or not known) */
#define BF_REFUSED (-1)
#define BF_UNSAFE (-2)
int bf_check_zero(const bf_value *en, const bf_value *stop, int enable, int stop_c, char *why, size_t wn);
/* may SRS set a fan curve while the card's zero-RPM files read so (state: 1 read, 0 no such file, -1 cannot be read, as
   bc_fan)? 0 = yes (no zero-RPM setting, zero RPM off, or on with a known stop temperature of BF_ZERO_STOP_MAX_C or
   lower); BF_UNSAFE = why */
int bf_check_curve_zero(int zero_state, const bf_value *zero, int stop_state, const bf_value *stop, char *why, size_t wn);
/* is the curve the card's file shows all zero (RDNA 3 shows "0: 0C 0%" ... until a curve is set)? 1 = yes */
int bf_curve_all_zero(const bf_curve *c);
/* SRS's suggested curve for a card (the floor line's own points, a little above it, inside the driver's range): a
   starting point for the window and "burner fan curve --suggest"; *n points (the card's number of points) */
void bf_suggest(const bf_curve *card, bf_pt *out, int *n);

#endif
