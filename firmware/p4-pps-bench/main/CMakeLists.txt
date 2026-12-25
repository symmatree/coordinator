idf_component_register(SRCS "pps_bench.c"
                       PRIV_REQUIRES esp_driver_i2c esp_driver_cam esp_driver_isp esp_driver_mcpwm
                                     esp_driver_gpio esp_hal_mcpwm esp_hw_support esp_partition esp_mm
                                     esp_psram)
