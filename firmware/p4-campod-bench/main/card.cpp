#include "card.hpp"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/sdmmc_host.h"
#include "esp_system.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"
#include "soc/sdmmc_struct.h"

#include "log.hpp"

static constexpr gpio_num_t kPower = GPIO_NUM_45;
static constexpr int kIoLdoChannel = 4;

// The card's switch, FET1, on GPIO45 (low is on), driven by the LEDC so that its on-pulses are
// timed in hardware. Turning it on connects the card's empty 47 uF (C17) to the 3.3 V rail the P4
// runs from, which has about 85 uF and nothing in between to limit the current.
// The LEDC's output is inverted at the pad: its duty is the time the switch is on.
#define CARD_LEDC LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0

static void switch_off()
{
    ledc_timer_config_t timer = {};
    timer.speed_mode = LEDC_LOW_SPEED_MODE;
    timer.timer_num = LEDC_TIMER_0;
    timer.clk_cfg = LEDC_USE_PLL_DIV_CLK;
    // 80 MHz / 4096: a pulse every 51.2 us, in steps of 12.5 ns.
    timer.duty_resolution = LEDC_TIMER_12_BIT;
    timer.freq_hz = 19531;
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ledc_channel_config_t ch = {};
    ch.gpio_num = kPower;
    ch.speed_mode = LEDC_LOW_SPEED_MODE;
    ch.channel = LEDC_CHANNEL_0;
    ch.timer_sel = LEDC_TIMER_0;
    ch.flags.output_invert = 1;
    ESP_ERROR_CHECK(ledc_channel_config(&ch));
}

// On over a second: on-pulses from 12.5 ns, 12.5 ns longer every 10 ms, to 1.25 us. The rail
// recovers between them, and C17 is full before they are long. Then held on.
static void soft_on()
{
    for (uint32_t duty = 1; duty <= 100; duty++) {
        ESP_ERROR_CHECK(ledc_set_duty(CARD_LEDC, duty));
        ESP_ERROR_CHECK(ledc_update_duty(CARD_LEDC));
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_ERROR_CHECK(ledc_stop(CARD_LEDC, 1));
}

// A card left at 1.8 V by an earlier run fails identification, and only losing power resets it.
static void power_cycle(sd_pwr_ctrl_handle_t pwr)
{
    // VO4 to 3.3 V first, so GPIO45 high really turns the P-FET off; then the card off for
    // 1 s with its lines driven low.
    ESP_ERROR_CHECK(sd_pwr_ctrl_set_io_voltage(pwr, 3300));
    vTaskDelay(pdMS_TO_TICKS(10));
    static const gpio_num_t sd_pins[] = {GPIO_NUM_43, GPIO_NUM_44, GPIO_NUM_39,
                                         GPIO_NUM_40, GPIO_NUM_41, GPIO_NUM_42};
    const size_t n = sizeof(sd_pins) / sizeof(sd_pins[0]);
    switch_off();
    for (size_t i = 0; i < n; i++) {
        gpio_reset_pin(sd_pins[i]);
        gpio_pullup_dis(sd_pins[i]);
        gpio_set_direction(sd_pins[i], GPIO_MODE_OUTPUT);
        gpio_set_level(sd_pins[i], 0);
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
    for (size_t i = 0; i < n; i++) {
        gpio_reset_pin(sd_pins[i]);
        gpio_pullup_dis(sd_pins[i]);
    }
    soft_on();
    vTaskDelay(pdMS_TO_TICKS(100));
}

// Mount at UHS-I SDR50 (100 MHz, 1.8 V), or with uhs1 false at high speed (40 MHz, 3.3 V).
static int mount(sd_pwr_ctrl_handle_t pwr, bool uhs1)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = uhs1 ? SDMMC_FREQ_SDR50 : SDMMC_FREQ_HIGHSPEED;
    // Keep SDMMC_HOST_FLAG_DEINIT_ARG from the default; clear only what is not used.
    host.flags &= ~(SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR);
    host.pwr_ctrl_handle = pwr;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    // The default P4 slot config names GPIO45-48 as data lines 4-7; GPIO45 is card power.
    slot.d4 = GPIO_NUM_NC;
    slot.d5 = GPIO_NUM_NC;
    slot.d6 = GPIO_NUM_NC;
    slot.d7 = GPIO_NUM_NC;
    if (uhs1) {
        slot.flags |= SDMMC_SLOT_FLAG_UHS1;
    }

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {};
    mount_config.max_files = 4;  // a recording's, the next being reserved, and one being served
    sdmmc_card_t *card = nullptr;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(CARD_MOUNT, &host, &slot, &mount_config, &card);
    if (err != ESP_OK) {
        g_log.event("card mount_failed=%s mode=%s", esp_err_to_name(err),
                     uhs1 ? "SDR50" : "high speed");
        return 0;
    }
    // A 16-beat SD DMA burst: IDF's P4 driver leaves FIFOTH at reset (single-beat), which held
    // writes near 11 MB/s; ../../p4-sd-bench/README.md has the measurements.
    SDMMC.fifoth.tx_wmark = 256;
    SDMMC.fifoth.dma_multiple_transaction_size = 3;
    g_log.event("card: name=%s real_freq_khz=%d uhs1=%d fifoth=0x%08lx bmod=0x%08lx",
                 card->cid.name, card->real_freq_khz, card->is_uhs1, (unsigned long)SDMMC.fifoth.val,
                 (unsigned long)SDMMC.bmod.val);
    return card->real_freq_khz / 1000;
}

int card_mount()
{
    sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = kIoLdoChannel};
    sd_pwr_ctrl_handle_t pwr = nullptr;
    ESP_ERROR_CHECK(sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr));
    // At power-on the board has already switched the card on: R11 holds FET1's gate low, so the
    // card comes up with the 3.3 V rail. Any other reset leaves the card as the last run had it.
    bool cold = esp_reset_reason() == ESP_RST_POWERON;
    if (!cold) {
        power_cycle(pwr);
    }
    g_log.event("card power_cycled=%d", !cold);
    if (const int mhz = mount(pwr, true)) {
        return mhz;
    }
    power_cycle(pwr);
    return mount(pwr, false);
}
