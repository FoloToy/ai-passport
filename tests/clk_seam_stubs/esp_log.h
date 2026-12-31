/* clk_seam_stubs/esp_log.h - host stand-in: logging macros consume the tag
 * so `static const char *TAG` is used in host builds too. */
#pragma once
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGD(tag, ...) ((void)(tag))
