idf_component_register(SRCS "jpeg_bench.c"
                       PRIV_REQUIRES esp_driver_jpeg esp_driver_sdmmc esp_driver_gpio fatfs sdmmc
                                     esp_timer esp_partition esp_mm)
