// campod.hpp without a camera. Run by the image build, which fails if this does.
#include <iostream>
#include <stdexcept>

#include "campod.hpp"

static int failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << __FILE__ << ":" << __LINE__ << ": FAILED " #cond << "\n"; \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

template <typename F>
static bool throws(F f) {
    try {
        f();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

int main() {
    // The leader paces; every other pod follows; nobody named is a broken deployment.
    CHECK(campod::sync_mode_for("campod-sw", "campod-sw") == "server");
    CHECK(campod::sync_mode_for("campod-sw", "campod-se") == "client");
    CHECK(throws([] { campod::sync_mode_for("", "campod-se"); }));

    CHECK(campod::focus_dioptres("infinity") == 0.0f);
    CHECK(campod::focus_dioptres("") == 0.0f);
    CHECK(campod::focus_dioptres("0.8") == 0.8f);
    CHECK(throws([] { campod::focus_dioptres("near"); }));
    CHECK(throws([] { campod::focus_dioptres("0.8m"); }));
    CHECK(throws([] { campod::focus_dioptres("-1"); }));

    // Settled is five frames in a row within 200 us of the pinned duration. 999978 is what a
    // quiet imx708 reports against a 1000000 pin.
    {
        campod::SyncSettle s;
        const std::optional<int64_t> pin = 1'000'000;
        for (int i = 0; i < 4; ++i) CHECK(!s.frame(999'978, pin));
        CHECK(s.frame(999'978, pin));
        // 2026-12-13-autocal's corrections: 999926, 74 us off the pin, stay settled.
        CHECK(s.frame(999'926, pin));
        CHECK(!s.frame(1'000'201, pin));
        for (int i = 0; i < 4; ++i) CHECK(!s.frame(1'000'000, pin));
        CHECK(s.frame(999'800, pin));
        CHECK(!s.frame(std::nullopt, pin));
        for (int i = 0; i < 6; ++i) s.frame(1'000'000, std::nullopt);
        CHECK(!s.settled());
    }

    // After the clock is set: Off on the next request, the mode on the one after, then
    // nothing. A second set during a restart starts it over.
    {
        campod::SyncRestart r;
        CHECK(!r.next(0, 2));
        r.clock_set();
        CHECK(r.next(0, 2) == 0);
        CHECK(r.next(0, 2) == 2);
        CHECK(!r.next(0, 2));
        r.clock_set();
        CHECK(r.next(0, 2) == 0);
        r.clock_set();
        CHECK(r.next(0, 2) == 0);
        CHECK(r.next(0, 2) == 2);
        CHECK(!r.next(0, 2));
    }

    // The leader restarts at the first interval back at the reported frame duration, counting
    // the camera's start as off: once at start-up, not again while steady, and again after an
    // excursion. bench-20261206-four-pods-2's leader: 918.6 and 974.9 ms, then 1000 ms; an
    // imx708 pinned at 1000000 us reports 999978.
    {
        campod::LeaderSteady s;
        const std::optional<int64_t> dur = 999'978;
        int64_t t = 5'000'000'000;
        CHECK(!s.frame(t, dur));                       // no interval yet
        CHECK(!s.frame(t += 918'600'000, dur));        // short
        CHECK(!s.frame(t += 974'900'000, dur));        // short
        CHECK(s.frame(t += 999'978'000, dur));         // back: restart
        CHECK(!s.frame(t += 1'000'020'000, dur));      // still steady (+42 us): nothing
        // bench-20261208-leader-restart: 999.944 ms when chrony selected the PPS, 34 us off
        // the reported duration but 56 us off the programmed one. Steady: nothing.
        CHECK(!s.frame(t += 999'944'000, dur));
        CHECK(!s.frame(t += 2'000'000'000, dur));      // a dropped frame
        CHECK(s.frame(t += 999'978'000, dur));         // back: restart again
        // 2026-12-07's leader: steady from the first interval, so one restart at frame 1.
        campod::LeaderSteady q;
        int64_t u = 0;
        CHECK(!q.frame(u, dur));
        CHECK(q.frame(u += 999'980'000, dur));
        CHECK(!q.frame(u += 999'980'000, dur));
        // No reported duration, nothing to compare against: never.
        campod::LeaderSteady n;
        CHECK(!n.frame(0, std::nullopt));
        CHECK(!n.frame(1'000'000'000, std::nullopt));
    }
    {
        campod::SyncRestart r;
        r.steady();
        CHECK(r.next(0, 1) == 0);
        CHECK(r.next(0, 1) == 1);
        CHECK(!r.next(0, 1));
    }

    CHECK(campod::second_offset_ns(5'250'000'000) == 250'000'000);
    CHECK(campod::second_offset_ns(5'000'000'000) == 0);
    CHECK(campod::second_offset_ns(-250'000'000) == 750'000'000);

    // An APP1 whose length field covers it, and the JPEG's own bytes after it unchanged.
    const auto app1 = campod::exif_app1({"Arducam", "campod-ne", 1'793'000'000'250'000'000, 2.87, 16});
    CHECK(app1[0] == 0xFF && app1[1] == 0xE1);
    CHECK(static_cast<size_t>(app1[2] << 8 | app1[3]) == app1.size() - 2);
    CHECK(std::string(app1.begin() + 4, app1.begin() + 10) == std::string("Exif\0\0", 6));
    const std::string text(app1.begin(), app1.end());
    CHECK(text.find("2026:10:26 07:33:20") != std::string::npos);
    CHECK(text.find("250000") != std::string::npos);
    CHECK(text.find("campod-ne") != std::string::npos);
    const std::vector<uint8_t> jpeg = {0xFF, 0xD8, 0xFF, 0xE0, 0xFF, 0xD9};
    const auto stamped = campod::with_app1(jpeg, app1);
    CHECK(stamped.size() == jpeg.size() + app1.size());
    CHECK(stamped[2] == 0xFF && stamped[3] == 0xE1);
    CHECK(std::vector<uint8_t>(stamped.end() - 4, stamped.end()) == std::vector<uint8_t>(jpeg.begin() + 2, jpeg.end()));
    CHECK(throws([&] { campod::with_app1({0x00, 0x01}, app1); }));

    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "test_campod: all checks passed\n";
    return 0;
}
