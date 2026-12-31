/* Waktu Solat Malaysia: offline prayer times for AI Passport. */
#include <stdio.h>
#include <sys/time.h>
#include <time.h>
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_i2c.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lvgl.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "prayer.h"

#define EPOCH_2000 946684800LL
static const char *NAMES[] = {"Subuh","Syuruk","Dhuha","Zohor","Asar","Maghrib","Isyak"};
static const char *FIELDS[] = {"City","Year","Month","Day","Hour","Minute","Bright"};
enum { F_CITY, F_YEAR, F_MON, F_DAY, F_HOUR, F_MIN, F_BRIGHT, F_COUNT };

static QueueHandle_t queue;
static lv_obj_t *head, *big, *list;
static uint8_t city, bright = 70;
static int field = -1;          /* -1 = home, otherwise setting being edited */
static bool clock_set;
static struct tm edit = {.tm_year = 127, .tm_mday = 1, .tm_hour = 12};

static void on_key(bsp_btn_t b, bsp_btn_ev_t ev, void *user) {
    (void)user;
    if (ev != BSP_BTN_CLICK && ev != BSP_BTN_LONG) return;
    int k = b * 2 + (ev == BSP_BTN_LONG);
    xQueueSend(queue, &k, 0);
}

static void save(void) {
    nvs_handle_t h;
    if (nvs_open("solat", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "city", city);
    nvs_set_u8(h, "bright", bright);
    nvs_commit(h);
    nvs_close(h);
}

static void load(void) {
    nvs_handle_t h;
    if (nvs_open("solat", NVS_READONLY, &h) != ESP_OK) return;
    nvs_get_u8(h, "city", &city);
    nvs_get_u8(h, "bright", &bright);
    nvs_close(h);
    if (city >= CITY_COUNT) city = 0;
    if (bright < 20 || bright > 100) bright = 70;
}

static int wrap(int v, int lo, int hi) { return v < lo ? hi : v > hi ? lo : v; }

static void change(int step) {
    static const int DIM[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    switch (field) {
    case F_CITY:  city = wrap(city + step, 0, CITY_COUNT - 1); break;
    case F_YEAR:  edit.tm_year = wrap(edit.tm_year + step, 126, 137); break;
    case F_MON:   edit.tm_mon = wrap(edit.tm_mon + step, 0, 11); break;
    case F_DAY:   edit.tm_mday += step; break;
    case F_HOUR:  edit.tm_hour = wrap(edit.tm_hour + step, 0, 23); break;
    case F_MIN:   edit.tm_min = wrap(edit.tm_min + step, 0, 59); break;
    case F_BRIGHT: bright = wrap(bright + step * 10, 20, 100);
                   bsp_display_backlight(bright); break;
    }
    int max = DIM[edit.tm_mon] + (edit.tm_mon == 1 && edit.tm_year % 4 == 0);
    edit.tm_mday = wrap(edit.tm_mday, 1, max);
}

static void finish_settings(void) {
    /* TZ is left at UTC, so the system clock simply holds Malaysia time. */
    edit.tm_sec = 0;
    struct timeval tv = {.tv_sec = mktime(&edit)};
    settimeofday(&tv, NULL);
    clock_set = true;
    save();
    field = -1;
}

static void draw(void) {
    char a[96], b[160];
    int n = 0, soc = bsp_battery_soc();
    if (soc >= 0) snprintf(a, sizeof a, "%s  %d%%", CITIES[city].name, soc);
    else snprintf(a, sizeof a, "%s", CITIES[city].name);
    lv_label_set_text(head, a);

    if (field >= 0) {
        int val[] = {0, edit.tm_year + 1900, edit.tm_mon + 1, edit.tm_mday,
                     edit.tm_hour, edit.tm_min, bright};
        lv_label_set_text(big, "Settings\nOK: next");
        for (int i = 0; i < F_COUNT; i++) {
            const char *m = i == field ? "> " : "  ";
            if (i == F_CITY)
                n += snprintf(b + n, sizeof b - n, "%s%s\n", m, CITIES[city].name);
            else
                n += snprintf(b + n, sizeof b - n, "%s%s %d\n", m, FIELDS[i], val[i]);
        }
    } else if (!clock_set) {
        lv_label_set_text(big, "Set clock");
        snprintf(b, sizeof b, "Hold OK to set\ndate and time");
    } else {
        time_t now = time(NULL);
        struct tm tm;
        gmtime_r(&now, &tm);
        int days = (now - EPOCH_2000) / 86400, min = tm.tm_hour * 60 + tm.tm_min;
        int t[PRAYER_COUNT];
        prayer_times(days, &CITIES[city], t);
        int next = prayer_next(t, min), at = t[next];
        if (at <= min) {        /* after Isyak: tomorrow's Subuh */
            int tmr[PRAYER_COUNT];
            prayer_times(days + 1, &CITIES[city], tmr);
            at = tmr[SUBUH] + 1440;
        }
        snprintf(a, sizeof a, "%s\nin %dh %02dm", NAMES[next],
                 (at - min) / 60, (at - min) % 60);
        lv_label_set_text(big, a);
        for (int i = 0; i < PRAYER_COUNT; i++)
            n += snprintf(b + n, sizeof b - n, "%s%s  %02d:%02d\n",
                          i == next ? "> " : "  ", NAMES[i], t[i] / 60, t[i] % 60);
        snprintf(b + n, sizeof b - n, "%02d/%02d  %02d:%02d",
                 tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min);
    }
    lv_label_set_text(list, b);
}

static lv_obj_t *label(int y, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = lv_label_create(lv_screen_active());
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, 200);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

void app_main(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    load();
    queue = xQueueCreate(8, sizeof(int));
    ESP_ERROR_CHECK(bsp_display_init());
    if (!bsp_lvgl_init()) return;
    if (bsp_i2c_init() == ESP_OK) bsp_battery_init();   /* optional */
    ESP_ERROR_CHECK(bsp_button_init(on_key, NULL));

    bsp_lvgl_lock(-1);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x06251E), 0);
    head = label(14, &lv_font_montserrat_14, 0xD9B45B);
    big = label(42, &lv_font_montserrat_20, 0xFFFFFF);
    list = label(112, &lv_font_montserrat_14, 0xCFE8DF);
    draw();
    bsp_lvgl_unlock();
    bsp_display_backlight(bright);

    int64_t last = esp_timer_get_time();
    int level = 2;              /* 2 = on, 1 = dim, 0 = off */
    for (;;) {
        int k;
        bool got = xQueueReceive(queue, &k, pdMS_TO_TICKS(1000));
        int64_t now = esp_timer_get_time();
        if (got) {
            last = now;
            if (level == 0) k = -1;     /* wake press does nothing else */
        }
        int64_t idle = (now - last) / 1000000;
        int want = idle >= 120 ? 0 : idle >= 30 ? 1 : 2;
        if (want != level) {
            level = want;
            bsp_display_backlight(level == 2 ? bright : level == 1 ? 15 : 0);
        }
        if (!bsp_lvgl_lock(1000)) continue;
        if (got && k >= 0) {
            bsp_btn_t btn = k / 2;
            bool hold = k & 1;
            if (field < 0) {
                if (btn == BSP_BTN_OK && hold) {
                    if (clock_set) { time_t t = time(NULL); gmtime_r(&t, &edit); }
                    field = F_CITY;
                }
            } else if (btn == BSP_BTN_OK) {
                if (hold || ++field == F_COUNT) finish_settings();
            } else {
                change((btn == BSP_BTN_UP ? 1 : -1) * (hold ? 5 : 1));
            }
        }
        if (level) draw();
        bsp_lvgl_unlock();
    }
}
