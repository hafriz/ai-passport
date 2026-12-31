#include "badge_prayer.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static bool leap_year(unsigned year)
{
    return (year % 4U == 0U && year % 100U != 0U) || year % 400U == 0U;
}

static unsigned day_of_year(uint32_t day_index)
{
    static const uint16_t month_offsets[12] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334,
    };
    int64_t z = (int64_t)day_index + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    unsigned year = yoe + (unsigned)era * 400U;
    uint32_t doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    uint32_t mp = (5U * doy + 2U) / 153U;
    uint32_t day = doy - (153U * mp + 2U) / 5U + 1U;
    uint32_t month = mp < 10U ? mp + 3U : mp - 9U;

    if (month <= 2U) {
        ++year;
    }
    return (unsigned)month_offsets[month - 1U] + (unsigned)day +
           (month > 2U && leap_year(year) ? 1U : 0U);
}

static double clamp_unit(double value)
{
    if (value > 1.0) {
        return 1.0;
    }
    if (value < -1.0) {
        return -1.0;
    }
    return value;
}

static double hour_angle_degrees(double latitude, double declination, double cos_zenith)
{
    double lat_rad = latitude * M_PI / 180.0;
    double decl_rad = declination;
    double denominator = cos(lat_rad) * cos(decl_rad);

    if (fabs(denominator) < 1e-9) {
        return 90.0;
    }
    return acos(clamp_unit((cos_zenith - sin(lat_rad) * sin(decl_rad)) / denominator)) *
           180.0 / M_PI;
}

static uint16_t clamp_minutes(double minutes)
{
    int rounded;

    if (minutes < 0.0) {
        return 0U;
    }
    if (minutes >= 1440.0) {
        return 1439U;
    }
    rounded = (int)(minutes + 0.5);
    if (rounded < 0) {
        return 0U;
    }
    if (rounded > 1439) {
        return 1439U;
    }
    return (uint16_t)rounded;
}

bool badge_prayer_calculate_day(uint32_t local_epoch_seconds, double latitude, double longitude,
                                int timezone_hours, badge_prayer_times_t *out)
{
    uint32_t day_index;
    double gamma;
    double eqtime;
    double declination;
    double lat_rad;
    double solar_noon;
    double cos_fajr;
    double cos_sunrise;
    double cos_isha;
    double asr_altitude;
    double cos_asr;
    double ha_fajr;
    double ha_sunrise;
    double ha_asr;
    double ha_isha;

    if (out == NULL || latitude < -90.0 || latitude > 90.0 ||
        longitude < -180.0 || longitude > 180.0) {
        return false;
    }
    if (timezone_hours < -12 || timezone_hours > 14) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    day_index = local_epoch_seconds / 86400U;
    gamma = 2.0 * M_PI / 365.0 * (double)(day_of_year(day_index) - 1U);
    eqtime = 229.18 * (0.000075 + 0.001868 * cos(gamma) - 0.032077 * sin(gamma) -
                       0.014615 * cos(2.0 * gamma) - 0.040849 * sin(2.0 * gamma));
    declination = 0.006918 - 0.399912 * cos(gamma) + 0.070257 * sin(gamma) -
                  0.006758 * cos(2.0 * gamma) + 0.000907 * sin(2.0 * gamma) -
                  0.002697 * cos(3.0 * gamma) + 0.00148 * sin(3.0 * gamma);
    solar_noon = 720.0 - 4.0 * longitude - eqtime + (double)timezone_hours * 60.0;
    lat_rad = latitude * M_PI / 180.0;

    cos_fajr = cos(110.0 * M_PI / 180.0);
    cos_sunrise = cos(90.833 * M_PI / 180.0);
    cos_isha = cos(108.0 * M_PI / 180.0);
    asr_altitude = atan(1.0 / (1.0 + tan(fabs(lat_rad - declination))));
    cos_asr = sin(asr_altitude);

    ha_fajr = hour_angle_degrees(latitude, declination, cos_fajr);
    ha_sunrise = hour_angle_degrees(latitude, declination, cos_sunrise);
    ha_asr = hour_angle_degrees(latitude, declination, cos_asr);
    ha_isha = hour_angle_degrees(latitude, declination, cos_isha);

    out->fajr = clamp_minutes(solar_noon - 4.0 * ha_fajr);
    out->sunrise = clamp_minutes(solar_noon - 4.0 * ha_sunrise);
    out->dhuhr = clamp_minutes(solar_noon);
    out->asr = clamp_minutes(solar_noon + 4.0 * ha_asr);
    out->maghrib = clamp_minutes(solar_noon + 4.0 * ha_sunrise);
    out->isha = clamp_minutes(solar_noon + 4.0 * ha_isha);
    return true;
}

uint16_t badge_prayer_minutes(const badge_prayer_times_t *times, uint8_t index)
{
    if (times == NULL) {
        return 0U;
    }
    switch (index) {
    case 0:
        return times->fajr;
    case 1:
        return times->dhuhr;
    case 2:
        return times->asr;
    case 3:
        return times->maghrib;
    case 4:
        return times->isha;
    default:
        return 0U;
    }
}

const char *badge_prayer_name(uint8_t index)
{
    switch (index) {
    case 0:
        return "FAJR";
    case 1:
        return "DHUHR";
    case 2:
        return "ASR";
    case 3:
        return "MAGHRIB";
    case 4:
        return "ISHA";
    default:
        return "--";
    }
}

void badge_prayer_next(uint32_t local_epoch_seconds, double latitude, double longitude,
                       int timezone_hours, uint8_t *prayer_index, uint16_t *minutes_remaining,
                       badge_prayer_times_t *today)
{
    badge_prayer_times_t times;
    uint32_t minutes_of_day = (local_epoch_seconds % 86400U) / 60U;
    uint8_t i;

    memset(&times, 0, sizeof(times));
    (void)badge_prayer_calculate_day(local_epoch_seconds, latitude, longitude, timezone_hours,
                                     &times);
    if (today != NULL) {
        *today = times;
    }
    for (i = 0U; i < BADGE_PRAYER_COUNT; ++i) {
        uint16_t prayer = badge_prayer_minutes(&times, i);

        if ((uint32_t)prayer > minutes_of_day) {
            if (prayer_index != NULL) {
                *prayer_index = i;
            }
            if (minutes_remaining != NULL) {
                *minutes_remaining = (uint16_t)(prayer - minutes_of_day);
            }
            return;
        }
    }
    (void)badge_prayer_calculate_day(local_epoch_seconds + 86400U, latitude, longitude,
                                     timezone_hours, &times);
    if (prayer_index != NULL) {
        *prayer_index = 0U;
    }
    if (minutes_remaining != NULL) {
        *minutes_remaining =
            (uint16_t)((1440U - minutes_of_day) + (uint32_t)times.fajr);
    }
}
