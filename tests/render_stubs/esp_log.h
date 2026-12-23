/* render_stubs/esp_log.h - host-build stand-in for esp_log.h: the
 * renderer logs errors through ESP_LOGE; on host they go to stderr. */
#pragma once
#include <stdio.h>
#define ESP_LOGE(tag, ...) do { fprintf(stderr, "[E][%s] ", tag); \
        fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while (0)
#define ESP_LOGW(tag, ...) do { fprintf(stderr, "[W][%s] ", tag); \
        fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while (0)
#define ESP_LOGI(tag, ...) ((void)0)
#define ESP_LOGD(tag, ...) ((void)0)
