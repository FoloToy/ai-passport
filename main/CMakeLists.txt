# visual loop L1: MODP streaming port exists only in debug-dump builds
set(MOCHI_EXTRA_SRCS "")
if(CONFIG_MOCHI_DEBUG_DUMP)
    list(APPEND MOCHI_EXTRA_SRCS "capture_port.c" "modp_framing.c")
endif()
# v0.6 CARD_CLOCK debug seam (CONFIG_MOCHI_CLK_TEST depends on DEBUG_DUMP)
if(CONFIG_MOCHI_CLK_TEST)
    list(APPEND MOCHI_EXTRA_SRCS "clk_seam.c")
endif()

idf_component_register(
    SRCS "main.c"
         "app_bsp.c"
         "app_button.c"
         "app_ble.c"
         "ble_adv_name.c"
         "app_render.c"
         "render_port.c"
         "font_ui.c"
         "font_clock_56.c"
         "clk_sm.c"
         "clk_port.c"
         "cardhome_sm.c"
         "wifi_sm.c"
         "wifi_qr.c"
         "qrcodegen.c"
         "wifi_port.c"
         "fw/src/power.c"
         "fw/src/card_format.c"
         "fw/src/ble_card_sync.c"
         "${MOCHI_EXTRA_SRCS}"
    INCLUDE_DIRS "." "fw/include"
    # esp_wifi / esp_netif / esp_http_server / lwip: WIFISET-V1 WiFi Setting
    # card (SoftAP + httpd + captive DNS + STA join).
    REQUIRES bsp bt nvs_flash esp_timer esp_event esp_lcd
             esp_wifi esp_netif esp_http_server lwip
)
