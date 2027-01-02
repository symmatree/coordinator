idf_component_register(SRCS "auto_gain.cpp" "camera.cpp" "can_bus.cpp" "can_node.cpp" "card.cpp" "frame_lock.cpp"
                            "log.cpp" "main.cpp" "plane_encoder.cpp" "pps_lock.c" "recorder.cpp"
                            "recording.cpp" "ring.cpp" "store.cpp" "stream_format.cpp" "web_server.cpp"
                       PRIV_REQUIRES esp_driver_i2c esp_driver_cam esp_driver_isp esp_driver_jpeg
                                     esp_driver_sdmmc esp_driver_gpio esp_driver_ledc esp_driver_mcpwm
                                     esp_hal_mcpwm esp_driver_twai esp_driver_usb_serial_jtag dronecan
                                     vfs fatfs sdmmc esp_hw_support esp_partition esp_timer esp_mm
                                     esp_psram esp_app_format esp_eth esp_netif esp_event esp_http_server lwip)
