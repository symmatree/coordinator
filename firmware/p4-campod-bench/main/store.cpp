#include "store.hpp"

#include <dirent.h>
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
    jobs_ = xQueueCreate(8, sizeof(std::function<void()> *));
    // Below the writer.
    xTaskCreatePinnedToCore(
        [](void *self) {
            for (;;) {
                std::function<void()> *job;
                xQueueReceive(((Store *)self)->jobs_, &job, portMAX_DELAY);
                (*job)();
                delete job;
            }
        },
        "store", 6144, this, 3, nullptr, 1);
    reserve();
}

void Store::run(std::function<void()> job)
{
    auto *j = new std::function<void()>(std::move(job));
    xQueueSend(jobs_, &j, portMAX_DELAY);
}

void Store::reserve()
{
    if (!ready_ && !reserving_.exchange(true)) {
        run([this] { reserve_now(); });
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
    measure_free();
    g_log.event("reserve ok=%d ms=%.0f worst_step_ms=%.1f free_mb=%lu", ok, (esp_timer_get_time() - t0) / 1000.0,
                worst / 1000.0, (unsigned long)free_mb_);
    ready_ = ok;
    reserving_ = false;
}

void Store::measure_free()
{
    uint64_t total = 0, left = 0;
    if (esp_vfs_fat_info(CARD_MOUNT, &total, &left) == ESP_OK) {
        free_mb_ = (uint32_t)(left / 1000000);
    }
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
    g_log.event("file path=%s ok=%d", path.c_str(), fd >= 0);
    return fd;
}

static bool is_recording(const std::string &name)
{
    return name.ends_with(".p4s") && name != "next.p4s" && name.find('/') == name.npos;
}

std::vector<pod::File> Store::list()
{
    std::vector<pod::File> files;
    if (DIR *d = opendir(RECORDINGS)) {
        while (const dirent *e = readdir(d)) {
            struct stat st;
            if (is_recording(e->d_name) && stat((std::string(RECORDINGS "/") + e->d_name).c_str(), &st) == 0) {
                files.push_back({e->d_name, (uint64_t)st.st_size});
            }
        }
        closedir(d);
    }
    std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.name < b.name; });
    return files;
}

bool Store::remove(const std::string &name)
{
    const bool gone = is_recording(name) && unlink((std::string(RECORDINGS "/") + name).c_str()) == 0;
    measure_free();
    return gone;
}
