# Standalone demo. Retain the upstream diagnostic sources for its host tests.
idf_component_register(
    SRCS "motion/motion_app.c"
         "motion/instrument.c"
         "motion/plot.c"
         "motion/shake.c"
    INCLUDE_DIRS "motion"
    REQUIRES bsp esp_timer esp_lcd
)
