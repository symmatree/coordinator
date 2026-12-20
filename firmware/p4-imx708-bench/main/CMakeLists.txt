idf_component_register(SRCS "imx708_bench.c"
                       PRIV_REQUIRES esp_driver_i2c esp_driver_cam esp_hw_support esp_partition
                                     esp_timer esp_mm esp_psram esp_driver_isp esp_driver_usb_serial_jtag vfs)
