// SD write throughput on the Olimex ESP32-P4-DevKit, for full-frame IMX708 raw stills.
//
// Moves RAW10-packed 4608x2592 frames between a PSRAM buffer and the card's last GiB,
// bypassing FAT, at UHS-I SDR50 and then DDR50: a raw read, then raw writes with each frame
// on an allocation-unit boundary at each of several SD host FIFO thresholds (FIFOTH). Each
// prints sustained MB/s and its slowest single command. The card must be FAT32 and is never
// formatted; its last GiB is empty on a card that is not nearly full. README.md says why.

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/unistd.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "ff.h"
// After ff.h: it uses FatFs's BYTE without including ff.h itself.
#include "diskio_sdmmc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"
#include "soc/sdmmc_struct.h"

static const char *TAG = "sd_bench";

// Olimex ESP32-P4-DevKit Rev F schematic: GPIO45 (SD1_PWR_EN) drives the gate of FET1, a
// P-channel switch from +3.3V to the card, with R11 pulling the gate to GND. Low = card on.
#define PIN_CARD_PWR GPIO_NUM_45
// The SD lines' pull-ups run from the on-chip LDO channel 4 (ESP_LDO_VO4), which is what
// lets the IO switch to 1.8 V for UHS-I.
#define SD_IO_LDO_CHAN 4

#define MOUNT_POINT "/sd"
#define FRAME_BYTES (4608u * 2592u * 10u / 8u)  // 14,929,920: one RAW10-packed full frame
#define SECTOR 512u
#define FRAME_SECTORS (FRAME_BYTES / SECTOR)    // 29,160
#define MIB (1024u * 1024u)
#define FRAMES 10
#define RAW_REGION_BYTES (1024ull * MIB)        // the card's last GiB
#define RAW_ALIGN_SECTORS 8192u                 // start the region on a 4 MiB boundary

// Every RESULT and card line, kept so the summary can be printed again after the run.
// A reset re-enumerates the USB Serial/JTAG port and the host's terminal drops, so
// anything printed before it reconnects is lost.
#define MAX_LINES 24
static char s_lines[MAX_LINES][320];
static int s_nlines;

static void record(const char *fmt, ...)
{
    if (s_nlines >= MAX_LINES) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_lines[s_nlines], sizeof(s_lines[0]), fmt, ap);
    va_end(ap);
    printf("%s\n", s_lines[s_nlines]);
    s_nlines++;
}

static double mb_per_s(uint64_t bytes, int64_t us)
{
    return us > 0 ? (double)bytes / (double)us : 0.0;  // bytes/us == MB/s (10^6)
}

typedef struct {
    int64_t total_us;
    int64_t worst_call_us;
    double slowest_frame;
    double fastest_frame;
    int frames;
} stats_t;

static void stats_frame(stats_t *s, int i, int64_t frame_us)
{
    double rate = mb_per_s(FRAME_BYTES, frame_us);
    printf("  frame %02d: %.1f ms, %.2f MB/s\n", i, frame_us / 1000.0, rate);
    s->total_us += frame_us;
    s->frames++;
    if (s->frames == 1 || rate < s->slowest_frame) {
        s->slowest_frame = rate;
    }
    if (rate > s->fastest_frame) {
        s->fastest_frame = rate;
    }
}

static void stats_record(const char *test, const stats_t *s, const char *failure)
{
    if (failure) {
        record("RESULT test=\"%s\" frames=%d failed=%s", test, s->frames, failure);
    }
    if (s->frames > 0) {
        record("RESULT test=\"%s\" frames=%d sustained_MBps=%.2f slowest_frame_MBps=%.2f "
               "fastest_frame_MBps=%.2f slowest_call_ms=%.1f",
               test, s->frames, mb_per_s((uint64_t)s->frames * FRAME_BYTES, s->total_us),
               s->slowest_frame, s->fastest_frame, s->worst_call_us / 1000.0);
    }
}

// Raw, bypassing FAT: frame i at base + i * stride_sectors in the card's last GiB, one
// command per call_sectors (the last call of a frame takes the remainder). Reads go into
// the same buffer; what they read back is not checked.
static void test_raw(sdmmc_card_t *card, uint8_t *frame, size_t base, size_t stride_sectors,
                     size_t call_sectors, bool read, const char *test)
{
    printf("\n=== %s ===\n", test);
    stats_t s = {0};
    const char *failure = NULL;
    static char err_name[48];
    for (int i = 0; i < FRAMES && !failure; i++) {
        size_t first = base + (size_t)i * stride_sectors;
        int64_t t0 = esp_timer_get_time();
        for (size_t done = 0; done < FRAME_SECTORS;) {
            size_t n = FRAME_SECTORS - done < call_sectors ? FRAME_SECTORS - done : call_sectors;
            int64_t c0 = esp_timer_get_time();
            esp_err_t err =
                read ? sdmmc_read_sectors(card, frame + done * SECTOR, first + done, n)
                     : sdmmc_write_sectors(card, frame + done * SECTOR, first + done, n);
            int64_t c_us = esp_timer_get_time() - c0;
            if (err != ESP_OK) {
                snprintf(err_name, sizeof(err_name), "%s", esp_err_to_name(err));
                failure = err_name;
                break;
            }
            s.worst_call_us = c_us > s.worst_call_us ? c_us : s.worst_call_us;
            done += n;
        }
        if (!failure) {
            stats_frame(&s, i, esp_timer_get_time() - t0);
        }
    }
    stats_record(test, &s, failure);
}

// Switch the card on gently. Turning FET1 fully on at once into an uncharged card tripped
// the brownout detector on every warm boot (p4-local, 2026-12-19: 234 resets, one every
// 2.52 s, at the moment the card came back on). So the gate is pulsed: first the shortest
// pulses two GPIO writes make, then pulses lengthening to 8 us, each followed by a gap for
// the 3.3 V rail to recover, about 60 ms in all, before it is held on.
static void card_soft_on(void)
{
    for (unsigned i = 0; i < 2000; i++) {
        gpio_set_level(PIN_CARD_PWR, 0);
        gpio_set_level(PIN_CARD_PWR, 1);
        esp_rom_delay_us(20);
    }
    for (unsigned us = 1; us <= 8; us++) {
        for (unsigned i = 0; i < 50; i++) {
            gpio_set_level(PIN_CARD_PWR, 0);
            esp_rom_delay_us(us);
            gpio_set_level(PIN_CARD_PWR, 1);
            esp_rom_delay_us(20);
        }
    }
    gpio_set_level(PIN_CARD_PWR, 0);
}

// Power-cycle the card. A chip reset leaves it powered (R11 holds the switch on), and a card
// left in 1.8 V UHS-I signalling fails identification (send_scr: ESP_ERR_INVALID_CRC).
//
// GPIO45 is in the VDDPST_5 IO domain (GPIO39-48, datasheet Table 2-1), which this board
// feeds from LDO VO4 (netlist: U1 pin 85 on /ESP_LDO_VO4), the same rail as the SD pull-ups.
// With VO4 at 1.8 V, "GPIO45 high" holds FET1's gate only ~1.5 V below its 3.3 V source, so
// the P-FET stays on: three warm boots failed that way, and only a cold USB power-up worked.
// So VO4 goes to 3.3 V first, then the card is off for 1 s with its lines driven low, then
// switched on through card_soft_on().
static void power_cycle_card(sd_pwr_ctrl_handle_t pwr)
{
    ESP_ERROR_CHECK(sd_pwr_ctrl_set_io_voltage(pwr, 3300));
    vTaskDelay(pdMS_TO_TICKS(10));
    static const gpio_num_t sd_pins[] = {GPIO_NUM_43, GPIO_NUM_44, GPIO_NUM_39,
                                         GPIO_NUM_40, GPIO_NUM_41, GPIO_NUM_42};
    const size_t n_sd_pins = sizeof(sd_pins) / sizeof(sd_pins[0]);
    gpio_reset_pin(PIN_CARD_PWR);
    gpio_set_direction(PIN_CARD_PWR, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_CARD_PWR, 1);
    for (size_t i = 0; i < n_sd_pins; i++) {
        gpio_reset_pin(sd_pins[i]);
        gpio_pullup_dis(sd_pins[i]);
        gpio_set_direction(sd_pins[i], GPIO_MODE_OUTPUT);
        gpio_set_level(sd_pins[i], 0);
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
    for (size_t i = 0; i < n_sd_pins; i++) {
        gpio_reset_pin(sd_pins[i]);
        gpio_pullup_dis(sd_pins[i]);
    }
    card_soft_on();
    vTaskDelay(pdMS_TO_TICKS(100));
}

static sdmmc_card_t *mount(sd_pwr_ctrl_handle_t pwr, bool ddr, const char *mode)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = ddr ? SDMMC_FREQ_DDR50 : SDMMC_FREQ_SDR50;
    // Clear only the flags this mode does not use; the default's others include
    // SDMMC_HOST_FLAG_DEINIT_ARG, which unmount needs to release the slot.
    host.flags &= ~(SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR);
    if (ddr) {
        host.flags |= SDMMC_HOST_FLAG_DDR;
    }
    host.pwr_ctrl_handle = pwr;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    // The default P4 slot config names GPIO45-48 as data lines 4-7 for 8-bit mode; on
    // this board GPIO45 switches the card's power.
    slot.d4 = GPIO_NUM_NC;
    slot.d5 = GPIO_NUM_NC;
    slot.d6 = GPIO_NUM_NC;
    slot.d7 = GPIO_NUM_NC;
    slot.flags |= SDMMC_SLOT_FLAG_UHS1;

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 2,
        .allocation_unit_size = 0,
    };
    sdmmc_card_t *card = NULL;
    esp_err_t err = esp_vfs_fat_sdmmc_mount(MOUNT_POINT, &host, &slot, &mount_config, &card);
    if (err != ESP_OK) {
        record("RESULT mode=\"%s\" mount_failed=%s", mode, esp_err_to_name(err));
        return NULL;
    }
    sdmmc_card_print_info(stdout, card);
    // is_uhs1 and is_ddr are what the card supports; real_freq_khz is the clock in use.
    record("card: mode=\"%s\" name=%s real_freq_khz=%d uhs1=%d ddr=%d", mode, card->cid.name,
           card->real_freq_khz, card->is_uhs1, card->is_ddr);
    return card;
}

// FIFOTH, the SD host's FIFO thresholds. IDF's P4 sdmmc_ll_init_dma never sets it (the S31's
// sets a 64-beat burst), so it stays at reset: tx_wmark 0, a write DMA request only when the
// 512-word TX FIFO is empty, and single-beat transfers. Reads stream at 32.8 MB/s while writes
// stop near 11.2 (p4-local's reading, from the register description in
// soc/esp32p4/register/hw_ver1/soc/sdmmc_struct.h).
static void set_fifoth(unsigned tx_wmark, unsigned msize)
{
    SDMMC.fifoth.tx_wmark = tx_wmark;
    SDMMC.fifoth.dma_multiple_transaction_size = msize;
}

static const struct {
    unsigned tx_wmark;
    unsigned msize;  // 0: 1 beat, 3: 16, 5: 64 (FIFOTH encoding)
} FIFOTH_SWEEP[] = {{0, 0}, {256, 0}, {256, 3}, {256, 5}, {448, 5}};

// AU-aligned one-command-per-frame writes at each FIFOTH setting, then FIFOTH put back.
static void sweep(sdmmc_card_t *card, uint8_t *frame, const char *mode, bool with_read)
{
    size_t capacity = (size_t)card->csd.capacity;
    size_t base = (capacity - RAW_REGION_BYTES / SECTOR) / RAW_ALIGN_SECTORS * RAW_ALIGN_SECTORS;
    size_t au_sectors = (size_t)card->ssr.alloc_unit_kb * 1024 / SECTOR;
    if (au_sectors == 0) {
        au_sectors = RAW_ALIGN_SECTORS;
    }
    size_t au_stride = (FRAME_SECTORS + au_sectors - 1) / au_sectors * au_sectors;
    size_t au_base = (base + au_sectors - 1) / au_sectors * au_sectors;
    uint32_t fifoth0 = SDMMC.fifoth.val;
    record("fifoth: mode=\"%s\" as_mounted=0x%08lx bmod=0x%08lx", mode, (unsigned long)fifoth0,
           (unsigned long)SDMMC.bmod.val);

    static char name[96];
    if (with_read) {
        snprintf(name, sizeof(name), "%s: raw read, one command per frame", mode);
        test_raw(card, frame, base, FRAME_SECTORS, FRAME_SECTORS, true, name);
    }
    for (size_t i = 0; i < sizeof(FIFOTH_SWEEP) / sizeof(FIFOTH_SWEEP[0]); i++) {
        set_fifoth(FIFOTH_SWEEP[i].tx_wmark, FIFOTH_SWEEP[i].msize);
        snprintf(name, sizeof(name), "%s: write, AU-aligned, tx_wmark=%u msize=%u fifoth=0x%08lx",
                 mode, FIFOTH_SWEEP[i].tx_wmark, FIFOTH_SWEEP[i].msize,
                 (unsigned long)SDMMC.fifoth.val);
        test_raw(card, frame, au_base, au_stride, FRAME_SECTORS, false, name);
    }
    SDMMC.fifoth.val = fifoth0;
}

void app_main(void)
{
    sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = SD_IO_LDO_CHAN};
    sd_pwr_ctrl_handle_t pwr = NULL;
    ESP_ERROR_CHECK(sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr));
    gpio_reset_pin(PIN_CARD_PWR);
    gpio_set_direction(PIN_CARD_PWR, GPIO_MODE_OUTPUT);

    // Cache-line aligned, so the SD host DMAs straight from PSRAM instead of copying through
    // an internal bounce buffer (sd_host_check_buffer_alignment). Every write starts at a
    // whole number of sectors into the frame, so every transfer stays aligned.
    uint8_t *frame = heap_caps_malloc(FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA |
                                                       MALLOC_CAP_CACHE_ALIGNED);
    if (!frame) {
        ESP_LOGE(TAG, "no PSRAM for a %u-byte frame", (unsigned)FRAME_BYTES);
        return;
    }
    for (size_t i = 0; i < FRAME_BYTES; i++) {
        frame[i] = (uint8_t)(i * 2654435761u >> 24);  // not compressible, not all one value
    }
    ESP_ERROR_CHECK(esp_cache_msync(frame, FRAME_BYTES, ESP_CACHE_MSYNC_FLAG_DIR_C2M));
    printf("frame: %u bytes in PSRAM at %p\n", (unsigned)FRAME_BYTES, frame);

    // Earlier runs (README.md): FAT is not the limit, the host reads at 32.8 MB/s, and AU
    // alignment, erase and CMD20 leave writes at ~11.2 MB/s. This run sweeps FIFOTH, at SDR50
    // and then DDR50 (dropped before only because the power cycle did not work).
    static const struct {
        bool ddr;
        const char *mode;
    } modes[] = {{false, "SDR50"}, {true, "DDR50"}};
    for (size_t m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
        printf("\n##### %s #####\n", modes[m].mode);
        power_cycle_card(pwr);
        sdmmc_card_t *card = mount(pwr, modes[m].ddr, modes[m].mode);
        if (card) {
            sweep(card, frame, modes[m].mode, m == 0);
            esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
        }
    }
    power_cycle_card(pwr);
    sd_pwr_ctrl_del_on_chip_ldo(pwr);

    // Repeat the summary forever, so a terminal connected any time after the run sees it.
    for (unsigned n = 1;; n++) {
        printf("\n--- sd_bench summary (done; repeat %u, every 5 s) ---\n", n);
        for (int i = 0; i < s_nlines; i++) {
            printf("%s\n", s_lines[i]);
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
