#pragma once
/* Pure logic: no ESP-IDF or LVGL, so it can be host-tested. */
typedef struct { const char *name; double lat, lon; } city_t;
extern const city_t CITIES[];
extern const int CITY_COUNT;
enum { SUBUH, SYURUK, DHUHA, ZOHOR, ASAR, MAGHRIB, ISYAK, PRAYER_COUNT };
/* days = days since 2000-01-01; out = minutes after local midnight (UTC+8) */
void prayer_times(int days, const city_t *c, int out[PRAYER_COUNT]);
/* next prayer (Syuruk and Dhuha skipped); returns SUBUH after Isyak */
int prayer_next(const int t[PRAYER_COUNT], int now_min);
