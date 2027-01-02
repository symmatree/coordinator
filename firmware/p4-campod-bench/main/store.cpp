#include "store.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>

#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/task.h"

#include "card.hpp"
#include "log.hpp"

static constexpr const char *kNext = RECORDINGS "/next.p4s";
// FatFs locks the volume for the length of a call, so a file is reserved in steps and the writer gets in
// between.
static constexpr off_t kStep = 16 * 1024 * 1024;

void Store::start()
{
    mkdir(RECORDINGS, 0775);
    wanted_ = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(
        [](void *self) {
            for (;;) {
                xSemaphoreTake(((Store *)self)->wanted_, portMAX_DELAY);
                ((Store *)self)->reserve_now();
            }
        },
        "reserve", 6144, this, 3, nullptr, 1);
    reserve();
}

void Store::reserve()
{
    if (!ready_ && !reserving_.exchange(true)) {
        xSemaphoreGive(wanted_);
    }
}

void Store::reserve_now()
{
    const int64_t t0 = esp_timer_get_time();
    int64_t worst = 0;
    const int fd = open(kNext, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    bool ok = fd >= 0;
    for (off_t at = 0; ok && at < (off_t)kFileBytes;) {
        const int64_t t = esp_timer_get_time();
        at = std::min<off_t>(at + kStep, kFileBytes);
        ok = lseek(fd, at, SEEK_SET) == at;
        worst = std::max(worst, esp_timer_get_time() - t);
    }
    if (fd >= 0) {
        ok = fsync(fd) == 0 && ok;
        close(fd);
    }
    if (!ok) {
        unlink(kNext);  // what there was room for
    }
    uint64_t total = 0, left = 0;
    esp_vfs_fat_info(CARD_MOUNT, &total, &left);
    g_log.result("reserve ok=%d ms=%.0f worst_step_ms=%.1f free_mb=%llu", ok, (esp_timer_get_time() - t0) / 1000.0,
                 worst / 1000.0, left / 1000000ull);
    ready_ = ok;
    reserving_ = false;
}

int Store::take(const std::string &id)
{
    const std::string stem = std::string(RECORDINGS "/") + id;
    std::string path = stem + ".p4s";
    struct stat st;
    for (int i = 1; stat(path.c_str(), &st) == 0; i++) {
        path = stem + "-" + std::to_string(i) + ".p4s";
    }
    const int fd = ready_ && rename(kNext, path.c_str()) == 0 ? open(path.c_str(), O_WRONLY) : -1;
    ready_ = false;
    g_log.result("file path=%s ok=%d", path.c_str(), fd >= 0);
    return fd;
}
