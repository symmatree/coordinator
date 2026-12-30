#include "plane_encoder.hpp"

#include "esp_heap_caps.h"
#include "esp_timer.h"

#include "geometry.hpp"

// A RAW10 group is four pixels' high bytes then their low two bits. Plane 0 is R (even rows, even
// columns), 1 Gr, 2 Gb, 3 B; its pixels in a group are bytes col and col + 2, taken as they are (the
// pixel's top 8 bits).
//
// The CPU only picks bytes: the AXI GDMA moves kChunkRows raw rows at a time from PSRAM into one of two
// internal-SRAM buffers while the CPU works on the other, and moves the plane rows out the same way.
// Copied by the CPU through the cache, PSRAM ran at about 100 MB/s: a frame's split took 297 ms copying
// rows in, 121 ms picking bytes, 118 ms copying rows out.
static constexpr unsigned kChunkRows = 16;  // raw rows, both parities
static constexpr unsigned kChunks = kHeight / kChunkRows;
static constexpr size_t kChunkIn = kChunkRows * kLineBytes;      // 92,160
static constexpr size_t kChunkOut = kChunkRows / 2 * kPlaneW;    // 18,432

bool PlaneEncoder::allocate()
{
    jpeg_encode_memory_alloc_cfg_t cfg = {.buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER};
    size_t capacity = 0;
    plane_ = (uint8_t *)jpeg_alloc_encoder_mem(kPlaneBytes, &cfg, &capacity);
    return plane_ != nullptr;
}

bool PlaneEncoder::start()
{
    async_memcpy_config_t cfg = ASYNC_MEMCPY_DEFAULT_CONFIG();
    cfg.backlog = 4;
    cfg.dma_burst_size = 64;
    if (esp_async_memcpy_install_gdma_axi(&cfg, &dma_) != ESP_OK) {
        return false;
    }
    for (Chunk &c : chunks_) {
        c.in = (uint8_t *)heap_caps_aligned_alloc(128, kChunkIn, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        c.out = (uint8_t *)heap_caps_aligned_alloc(128, kChunkOut, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        c.in_done = xSemaphoreCreateBinary();
        c.out_done = xSemaphoreCreateBinary();
        if (!c.in || !c.out) {
            return false;
        }
    }
    jpeg_encode_engine_cfg_t engine = {};
    engine.timeout_ms = 5000;
    return jpeg_new_encoder_engine(&engine, &jpeg_) == ESP_OK;
}

void PlaneEncoder::copy(void *to, const void *from, size_t n, SemaphoreHandle_t done)
{
    auto on_done = [](async_memcpy_handle_t, async_memcpy_event_t *, void *sem) {
        BaseType_t woken = pdFALSE;
        xSemaphoreGiveFromISR((SemaphoreHandle_t)sem, &woken);
        return woken == pdTRUE;
    };
    ESP_ERROR_CHECK(esp_async_memcpy(dma_, to, const_cast<void *>(from), n, on_done, done));
}

// Pick the plane's bytes out of one RAW10 row, four groups (20 bytes, five words) at a time:
// for col 0 bytes 0 2 5 7 10 12 15 17 of the 20, and for col 1 the byte after each.
template <unsigned col>
static inline void pick_row(const uint8_t *row, uint8_t *out)
{
    const uint32_t *w = (const uint32_t *)row;
    uint32_t *o = (uint32_t *)out;
    auto byte = [&w](unsigned k) { return (w[(k + col) / 4] >> ((k + col) % 4 * 8)) & 0xffu; };
    for (unsigned x = 0; x < kPlaneW / 8; x++, w += 5, o += 2) {
        o[0] = byte(0) | byte(2) << 8 | byte(5) << 16 | byte(7) << 24;
        o[1] = byte(10) | byte(12) << 8 | byte(15) << 16 | byte(17) << 24;
    }
}

void PlaneEncoder::split(const uint8_t *raw, unsigned plane)
{
    const unsigned parity = plane >> 1;
    const auto pick = plane & 1 ? pick_row<1> : pick_row<0>;
    bool out_pending[2] = {};
    copy(chunks_[0].in, raw, kChunkIn, chunks_[0].in_done);
    for (unsigned i = 0; i < kChunks; i++) {
        Chunk &c = chunks_[i & 1], &next = chunks_[~i & 1];
        int64_t t0 = esp_timer_get_time();
        xSemaphoreTake(c.in_done, portMAX_DELAY);
        if (i + 1 < kChunks) {
            copy(next.in, raw + (i + 1) * kChunkIn, kChunkIn, next.in_done);
        }
        if (out_pending[i & 1]) {
            xSemaphoreTake(c.out_done, portMAX_DELAY);
        }
        int64_t t1 = esp_timer_get_time();
        for (unsigned r = 0; r < kChunkRows / 2; r++) {
            pick(c.in + (2 * r + parity) * kLineBytes, c.out + r * kPlaneW);
        }
        int64_t t2 = esp_timer_get_time();
        copy(plane_ + i * kChunkOut, c.out, kChunkOut, c.out_done);
        out_pending[i & 1] = true;
        times_.in_us += t1 - t0;
        times_.pick_us += t2 - t1;
    }
    int64_t t3 = esp_timer_get_time();
    for (unsigned b = 0; b < 2; b++) {
        if (out_pending[b]) {
            xSemaphoreTake(chunks_[b].out_done, portMAX_DELAY);
        }
    }
    times_.out_us += esp_timer_get_time() - t3;
}

bool PlaneEncoder::encode(uint8_t *jpeg, size_t room, uint32_t *bytes)
{
    jpeg_encode_cfg_t cfg = {};
    cfg.width = kPlaneW;
    cfg.height = kPlaneH;
    cfg.src_type = JPEG_ENCODE_IN_FORMAT_GRAY;
    cfg.sub_sample = JPEG_DOWN_SAMPLING_GRAY;
    cfg.image_quality = kQuality;
    return jpeg_encoder_process(jpeg_, &cfg, plane_, kPlaneBytes, jpeg, room, bytes) == ESP_OK;
}

unsigned PlaneEncoder::check(const uint8_t *raw, unsigned plane) const
{
    unsigned bad = 0;
    for (size_t i = 0; i < kPlaneBytes; i += 97) {
        size_t y = i / kPlaneW, x = i % kPlaneW;
        size_t px = 2 * x + (plane & 1);  // pixel column in the raw row
        uint8_t want = raw[(2 * y + (plane >> 1)) * kLineBytes + px / 4 * 5 + px % 4];
        bad += plane_[i] != want;
    }
    return bad;
}
