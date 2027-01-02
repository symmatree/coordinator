#include "recorder.hpp"

#include <memory>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "log.hpp"

static constexpr size_t kIdMost = 32;

void Recorder::record_as(std::string_view id)
{
    static constexpr char kAllowed[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";
    if (id.size() > kIdMost || id == "next" || id.find_first_not_of(kAllowed) != id.npos) {
        return;  // not a name for a file here
    }
    {
        std::lock_guard guard(mutex_);
        if (id == wanted_) {
            return;
        }
        wanted_ = id;
    }
    g_log.result("told record=\"%.*s\"", (int)id.size(), id.data());
}

std::string Recorder::wanted() const
{
    std::lock_guard guard(mutex_);
    return wanted_;
}

void Recorder::wait_for(const char *what, int ms)
{
    if (what != waiting_for_ && what) {
        g_log.result("waiting for %s", what);
    }
    waiting_for_ = what;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

void Recorder::run()
{
    for (;;) {
        const std::string id = wanted();
        if (id.empty()) {
            wait_for(nullptr, 50);
        } else {
            try_to_record(id);
        }
    }
}

// Told to record as something else, or as nothing, it returns within about a second.
void Recorder::try_to_record(const std::string &id)
{
    if (!p_.store.ready()) {
        if (p_.store.reserving()) {
            wait_for("a file to be reserved", 50);
        } else {
            wait_for("room on the card for a file", 1000);
            p_.store.reserve();
        }
        return;
    }
    // A frame is recorded only once its second is known.
    p_.lock.forget();
    const auto first = p_.lock.next(1100);
    if (!first || first->second == 0) {
        wait_for(!first                            ? "a frame from the camera"
                 : first->pulse == Label::kNoPulse ? "the PPS"
                                                   : "the time",
                 0);
        return;
    }
    waiting_for_ = nullptr;
    const char *failure =
        std::make_unique<Recording>(p_, flags_, id)->run(*first, [this, &id] { return wanted() == id; });
    flags_ = 0;
    if (failure) {
        vTaskDelay(pdMS_TO_TICKS(5000));  // then it tries again, if it is still wanted
    }
}
