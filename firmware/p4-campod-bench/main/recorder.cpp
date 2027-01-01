#include "recorder.hpp"

#include <memory>

#include "freertos/task.h"

static void wait_ms(int ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

void Recorder::run()
{
    for (;;) {
        const std::string id = p_.pod.to_record();
        if (id.empty()) {
            p_.pod.not_recording();
            wait_ms(50);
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
            p_.pod.not_recording("a file being reserved");
            wait_ms(50);
        } else {
            p_.pod.not_recording("no room on the card for a file");
            wait_ms(1000);
            p_.store.reserve();
        }
        return;
    }
    // A frame is recorded only once its second is known.
    p_.lock.forget();
    const auto first = p_.lock.next(1100);
    if (!first || first->second == 0) {
        p_.pod.not_recording(!first                                ? "no frames from the camera"
                             : first->pulse == Label::kNoPulse     ? "the PPS"
                                                                   : "the time");
        return;
    }
    if (!p_.pod.begin_recording(id)) {
        return;
    }
    const char *failure = std::make_unique<Recording>(p_, counts_, id)->run(*first);
    if (failure) {
        p_.pod.not_recording(std::string("trying again after: ") + failure);
        wait_ms(5000);
    }
}
