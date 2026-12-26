idf_component_register(SRCS "base.c" "campod_bench.c" "can_bus.c" "pod_node.c" "pps_lock.c"
                       PRIV_REQUIRES esp_driver_i2c esp_driver_cam esp_driver_isp esp_driver_jpeg
                                     esp_driver_sdmmc esp_driver_gpio esp_driver_ledc esp_driver_mcpwm
                                     esp_hal_mcpwm esp_driver_twai esp_driver_tsens dronecan app_update esp_driver_usb_serial_jtag
                                     vfs fatfs sdmmc esp_hw_support esp_partition esp_timer esp_mm
                                     esp_psram esp_app_format esp_eth esp_netif esp_event esp_http_server lwip)
