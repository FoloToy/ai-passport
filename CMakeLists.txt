idf_component_register(SRCS "main.c" "prayer.c" INCLUDE_DIRS "."
                       REQUIRES bsp esp_timer nvs_flash)
