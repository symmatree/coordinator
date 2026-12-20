// IMX708 bring-up on the Olimex ESP32-P4-DevKit, step 1: is the sensor on the camera I2C bus?
//
// Scans the bus, then reads the IMX708's chip ID (16-bit register 0x0016, expected 0x0708) at
// its fixed 7-bit address 0x1A. The camera's I2C is GPIO7 (SDA) and GPIO8 (SCL), as in
// Olimex's camera_spi_lcd example; on the Rev F schematic the connector's IO0 (the Pi camera
// module's power enable) and IO1 are pulled up, not wired to a GPIO, so the module is powered
// whenever the board is.

#include <stdio.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define CAM_SDA 7
#define CAM_SCL 8
#define IMX708_ADDR 0x1A
#define IMX708_REG_CHIP_ID 0x0016
#define IMX708_CHIP_ID 0x0708

static char s_summary[8][160];
static int s_n;

#define RECORD(...)                                                                     \
    do {                                                                                \
        if (s_n < 8) {                                                                  \
            snprintf(s_summary[s_n], sizeof(s_summary[0]), __VA_ARGS__);                \
            printf("%s\n", s_summary[s_n++]);                                           \
        }                                                                               \
    } while (0)

void app_main(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = -1,
        .sda_io_num = CAM_SDA,
        .scl_io_num = CAM_SCL,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));

    char found[128] = "";
    int nfound = 0;
    for (uint16_t a = 0x08; a < 0x78; a++) {
        if (i2c_master_probe(bus, a, 50) == ESP_OK) {
            nfound++;
            snprintf(found + strlen(found), sizeof(found) - strlen(found), " 0x%02x", a);
        }
    }
    RECORD("RESULT test=\"i2c scan\" devices=%d addresses=%s", nfound, nfound ? found : " none");

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = IMX708_ADDR,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &dev_cfg, &dev));
    uint8_t reg[2] = {IMX708_REG_CHIP_ID >> 8, IMX708_REG_CHIP_ID & 0xff};
    uint8_t val[2] = {0};
    esp_err_t err = i2c_master_transmit_receive(dev, reg, sizeof(reg), val, sizeof(val), 100);
    unsigned id = (unsigned)val[0] << 8 | val[1];
    RECORD("RESULT test=\"chip id\" addr=0x%02x reg=0x%04x err=%s id=0x%04x match=%d",
           IMX708_ADDR, IMX708_REG_CHIP_ID, esp_err_to_name(err), id,
           err == ESP_OK && id == IMX708_CHIP_ID);

    for (unsigned n = 1;; n++) {
        printf("\n--- imx708_bench summary (done; repeat %u, every 5 s) ---\n", n);
        for (int i = 0; i < s_n; i++) {
            printf("%s\n", s_summary[i]);
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
