#include "prayer.h"
#include <math.h>
const city_t CITIES[] = {
    {"Johor Bahru",1.4927,103.7414},{"Kuala Lumpur",3.1390,101.6869},
    {"Rawang",3.3213,101.5767},{"Shah Alam",3.0733,101.5185},
    {"Teluk Intan",4.0259,101.0213},{"Ipoh",4.5975,101.0901},
    {"Taiping",4.8500,100.7333},{"Parit Buntar",5.1267,100.4932},
    {"George Town",5.4141,100.3288},{"Alor Setar",6.1210,100.3601},
    {"Kangar",6.4414,100.1986},{"Seremban",2.7258,101.9424},
    {"Melaka",2.1896,102.2501},{"Kuantan",3.8077,103.3260},
    {"K. Terengganu",5.3296,103.1370},{"Kota Bharu",6.1254,102.2381},
    {"Kuching",1.5533,110.3592},{"Miri",4.3995,113.9914},
    {"Kota Kinabalu",5.9804,116.0735},{"Sandakan",5.8402,118.1179},
};
const int CITY_COUNT = sizeof CITIES / sizeof CITIES[0];
#define RAD (3.14159265358979323846 / 180.0)
#define IHTIYAT 2 /* safety margin, minutes */

static double hour_angle(double alt, double lat, double dec) {
    double x = (sin(alt*RAD) - sin(lat*RAD)*sin(dec)) / (cos(lat*RAD)*cos(dec));
    return acos(x) / RAD / 15.0;
}
void prayer_times(int days, const city_t *c, int out[PRAYER_COUNT]) {
    double d = days - 0.5 + (12.0 - c->lon/15.0) / 24.0; /* J2000 = noon */
    double g = (357.529 + 0.98560028*d) * RAD;
    double q = fmod(280.459 + 0.98564736*d, 360.0);
    double L = (q + 1.915*sin(g) + 0.020*sin(2*g)) * RAD;
    double e = (23.439 - 0.00000036*d) * RAD;
    double ra = atan2(cos(e)*sin(L), cos(L)) / RAD / 15.0;
    double dec = asin(sin(e)*sin(L));
    double eqt = remainder(q/15.0 - ra, 24.0);
    double noon = 12.0 + 8.0 - c->lon/15.0 - eqt;
    double asr_alt = atan(1.0 / (1.0 + tan(fabs(c->lat*RAD - dec)))) / RAD;
    double rise = hour_angle(-0.833, c->lat, dec);
    double h[PRAYER_COUNT] = {
        noon - hour_angle(-18, c->lat, dec), noon - rise, noon - hour_angle(4.5, c->lat, dec), noon,
        noon + hour_angle(asr_alt, c->lat, dec), noon + rise,
        noon + hour_angle(-18, c->lat, dec),
    };
    for (int i = 0; i < PRAYER_COUNT; i++)
        out[i] = i == SYURUK ? (int)floor(h[i]*60) - IHTIYAT
                             : (int)ceil(h[i]*60) + IHTIYAT;
}
int prayer_next(const int t[PRAYER_COUNT], int now) {
    for (int i = 0; i < PRAYER_COUNT; i++)
        if (i != SYURUK && i != DHUHA && t[i] > now) return i;
    return SUBUH;
}
