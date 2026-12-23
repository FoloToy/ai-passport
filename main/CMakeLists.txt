# visual loop L1: MODP streaming port exists only in debug-dump builds
set(MOCHI_EXTRA_SRCS "")
if(CONFIG_MOCHI_DEBUG_DUMP)
    list(APPEND MOCHI_EXTRA_SRCS "capture_port.c" "modp_framing.c")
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
         "fw/src/power.c"
         "fw/src/state_machine.c"
         "fw/src/card_shell.c"
         "fw/src/card_format.c"
         "fw/src/face_anim.c"
         "fw/src/ble_card_sync.c"
         "${MOCHI_EXTRA_SRCS}"
    INCLUDE_DIRS "." "fw/include"
    REQUIRES bsp bt nvs_flash esp_timer esp_event esp_lcd
)
