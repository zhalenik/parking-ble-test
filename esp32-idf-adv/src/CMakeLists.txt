idf_component_register(SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES bt nvs_flash esp_pm esp_timer esp_driver_gpio)
