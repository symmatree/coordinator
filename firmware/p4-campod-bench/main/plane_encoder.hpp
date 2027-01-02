// A frame's four Bayer planes, each split out of the RAW10 at 8 bits and encoded as a grayscale JPEG by the
// hardware encoder.
#pragma once

#include <cstddef>
#include <cstdint>

#include "driver/jpeg_encode.h"
#include "esp_async_memcpy.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

class PlaneEncoder {
   public:
    static constexpr int kQuality = 90;

    // The plane buffer first, while PSRAM is empty; the rest once the ring has its share.
    bool allocate();
    bool start();

    void split(const uint8_t *raw, unsigned plane);  // into the plane buffer
    bool encode(uint8_t *jpeg, size_t room, uint32_t *bytes);
    // Every 97th pixel of the plane last split, against the frame: how many are wrong.
    unsigned check(const uint8_t *raw, unsigned plane) const;

   private:
    struct Chunk {  // in internal RAM
        uint8_t *in, *out;
        SemaphoreHandle_t in_done, out_done;
    };

    void copy(void *to, const void *from, size_t n, SemaphoreHandle_t done);

    uint8_t *plane_ = nullptr;
    Chunk chunks_[2] = {};
    async_memcpy_handle_t dma_ = nullptr;
    jpeg_encoder_handle_t jpeg_ = nullptr;
};
