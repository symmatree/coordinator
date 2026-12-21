// CAN and PPS on the Olimex ESP32-P4-DevKit bench: is the P4's TWAI on a bus through an
// Adafruit CAN Pal, and how steady is the coordinator HAT's PPS as the P4 sees it?
//
// Wiring (EXT2 unless noted): GPIO22 (pin 11) to the CAN Pal's TX, GPIO23 (pin 10) from its RX,
// its VCC from EXT1 pin 1 (+3.3 V), GND from pin 2. A HAT PPS leg's pin 3 to GPIO21 (pin 12)
// and its pin 2 to GND; its pin 1 (5 V) stays off. The leg is 3.3 V (74AHC541 on the Pi's
// 3.3 V rail) and the falling edge is the second.
//
// CAN, classic at BITRATE: a heartbeat every second (ID 0x110: a uint32 count and uint32
// uptime in ms, little-endian); a frame with ID 0x200 is sent back as ID 0x201 with the same
// data; every received frame, error and state change is printed.
// PPS: each falling edge is timestamped with esp_timer (us). An interval more than
// PPS_SUSPECT_US from one second is printed as suspect and kept out of the statistics:
// writing the HAT's DS3234 seconds register can give a runt pulse or skip an edge.

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define CAN_TX_GPIO GPIO_NUM_22
#define CAN_RX_GPIO GPIO_NUM_23
#define PPS_GPIO GPIO_NUM_21
#define BITRATE 250000  // the rate of the RP2040 CAN Feather's example sketch on the bench
#define ID_HEARTBEAT 0x110
#define ID_ECHO_REQ 0x200
#define ID_ECHO_REPLY 0x201
#define PPS_SUSPECT_US 2000

typedef struct {
    uint32_t id;
    uint8_t dlc;
    uint8_t data[8];
    int64_t t_us;
} rx_msg_t;

static QueueHandle_t s_rx_q, s_pps_q, s_event_q;
static twai_node_handle_t s_node;
static uint8_t s_rx_buf[8];

// ISR context: take the frame out of the controller, queue it.
static bool on_rx_done(twai_node_handle_t h, const twai_rx_done_event_data_t *e, void *u)
{
    twai_frame_t f = {.buffer = s_rx_buf, .buffer_len = sizeof(s_rx_buf)};
    BaseType_t woken = pdFALSE;
    if (twai_node_receive_from_isr(h, &f) == ESP_OK) {
        rx_msg_t m = {.id = f.header.id, .dlc = (uint8_t)f.header.dlc, .t_us = esp_timer_get_time()};
        memcpy(m.data, s_rx_buf, m.dlc > 8 ? 8 : m.dlc);
        xQueueSendFromISR(s_rx_q, &m, &woken);
    }
    return woken == pdTRUE;
}

// Errors and state changes, as short strings for the main task to print.
static bool on_error(twai_node_handle_t h, const twai_error_event_data_t *e, void *u)
{
    uint32_t v = 0x1000000u | e->err_flags.val;
    BaseType_t woken = pdFALSE;
    xQueueSendFromISR(s_event_q, &v, &woken);
    return woken == pdTRUE;
}

static bool on_state_change(twai_node_handle_t h, const twai_state_change_event_data_t *e, void *u)
{
    uint32_t v = 0x2000000u | (e->old_sta << 8) | e->new_sta;
    BaseType_t woken = pdFALSE;
    xQueueSendFromISR(s_event_q, &v, &woken);
    return woken == pdTRUE;
}

static void IRAM_ATTR on_pps(void *arg)
{
    int64_t t = esp_timer_get_time();
    BaseType_t woken = pdFALSE;
    xQueueSendFromISR(s_pps_q, &t, &woken);
    if (woken) {
        portYIELD_FROM_ISR();
    }
}

static const char *STATE[] = {"active", "warning", "passive", "bus-off"};

static void send(uint32_t id, const uint8_t *data, uint8_t len)
{
    static uint8_t buf[8];
    memcpy(buf, data, len);
    twai_frame_t f = {.header = {.id = id, .dlc = len}, .buffer = buf, .buffer_len = len};
    esp_err_t err = twai_node_transmit(s_node, &f, 0);
    if (err != ESP_OK) {
        printf("tx id=0x%03" PRIx32 " failed: %s\n", id, esp_err_to_name(err));
    }
}

void app_main(void)
{
    s_rx_q = xQueueCreate(32, sizeof(rx_msg_t));
    s_pps_q = xQueueCreate(8, sizeof(int64_t));
    s_event_q = xQueueCreate(16, sizeof(uint32_t));

    twai_onchip_node_config_t cfg = {
        .io_cfg = {.tx = CAN_TX_GPIO, .rx = CAN_RX_GPIO, .quanta_clk_out = -1,
                   .bus_off_indicator = -1},
        .bit_timing = {.bitrate = BITRATE},
        .tx_queue_depth = 8,
    };
    ESP_ERROR_CHECK(twai_new_node_onchip(&cfg, &s_node));
    twai_event_callbacks_t cbs = {.on_rx_done = on_rx_done, .on_error = on_error,
                                  .on_state_change = on_state_change};
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(s_node, &cbs, NULL));
    ESP_ERROR_CHECK(twai_node_enable(s_node));

    gpio_config_t io = {.pin_bit_mask = 1ULL << PPS_GPIO, .mode = GPIO_MODE_INPUT,
                        .pull_down_en = 1, .intr_type = GPIO_INTR_NEGEDGE};
    ESP_ERROR_CHECK(gpio_config(&io));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PPS_GPIO, on_pps, NULL));

    printf("link_bench: CAN %d bit/s on TX GPIO%d RX GPIO%d, PPS falling edge on GPIO%d\n",
           BITRATE, CAN_TX_GPIO, CAN_RX_GPIO, PPS_GPIO);

    uint32_t beats = 0, rx_count = 0;
    int64_t next_beat = esp_timer_get_time(), next_status = next_beat + 10000000;
    int64_t last_edge = 0;
    unsigned edges = 0, good = 0, suspect = 0;
    double sum = 0, sum2 = 0, worst = 0;
    for (;;) {
        rx_msg_t m;
        while (xQueueReceive(s_rx_q, &m, 0) == pdTRUE) {
            rx_count++;
            printf("rx id=0x%03" PRIx32 " dlc=%u data=", m.id, m.dlc);
            for (int i = 0; i < m.dlc && i < 8; i++) {
                printf("%02x", m.data[i]);
            }
            printf(" t=%" PRId64 "\n", m.t_us);
            if (m.id == ID_ECHO_REQ) {
                send(ID_ECHO_REPLY, m.data, m.dlc > 8 ? 8 : m.dlc);
            }
        }
        uint32_t ev;
        while (xQueueReceive(s_event_q, &ev, 0) == pdTRUE) {
            if (ev & 0x2000000u) {
                printf("can state %s -> %s\n", STATE[(ev >> 8) & 3], STATE[ev & 3]);
            } else {
                printf("can error flags 0x%02" PRIx32 "\n", ev & 0xffffffu);
            }
        }
        int64_t edge;
        while (xQueueReceive(s_pps_q, &edge, 0) == pdTRUE) {
            edges++;
            if (last_edge) {
                int64_t dt = edge - last_edge;
                double off = (double)(dt - 1000000);
                if (fabs(off) > PPS_SUSPECT_US) {
                    suspect++;
                    printf("pps suspect interval %" PRId64 " us\n", dt);
                } else {
                    good++;
                    sum += off;
                    sum2 += off * off;
                    worst = fabs(off) > worst ? fabs(off) : worst;
                }
            }
            last_edge = edge;
        }
        int64_t now = esp_timer_get_time();
        if (now >= next_beat) {
            uint8_t d[8];
            uint32_t ms = (uint32_t)(now / 1000);
            memcpy(d, &beats, 4);
            memcpy(d + 4, &ms, 4);
            send(ID_HEARTBEAT, d, 8);
            beats++;
            next_beat += 1000000;
        }
        if (now >= next_status) {
            twai_node_status_t st;
            twai_node_record_t rec;
            twai_node_get_info(s_node, &st, &rec);
            double mean = good ? sum / good : 0, sd = good > 1 ? sqrt((sum2 - sum * mean) / (good - 1)) : 0;
            printf("status: can %s tec=%u rec=%u bus_errors=%" PRIu32 " beats=%" PRIu32 " rx=%" PRIu32
                   " | pps edges=%u good=%u suspect=%u interval-1s mean=%.1f us sd=%.1f us worst=%.0f us\n",
                   STATE[st.state & 3], st.tx_error_count, st.rx_error_count, rec.bus_err_num, beats,
                   rx_count, edges, good, suspect, mean, sd, worst);
            next_status += 10000000;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
