// What can be set while the pod runs (docs/pod-model.md, "Settings").
#pragma once

#include "pod.hpp"

struct Settings {
    pod::Setting exposure_lines{"exposure_lines", 1, 20000, 38};           // 38 is 1 ms
    pod::Setting gain_code{"gain_code", 0, 960, 0};                        // the sensor's, from 112; 0 is automatic
    pod::Setting lock_offset_us{"lock_offset_us", -400000, 400000, 0};     // the capture's middle, after the pulse
    pod::Setting jpeg_quality{"jpeg_quality", 10, 100, 90};
    // A plane's record is padded to at least this, for an aerial frame's load on the card.
    pod::Setting test_plane_bytes{"test_plane_bytes", 0, 2000000, 0};
    // Each frame painted a flat colour that says which it is: 200 + 40 (n % 16) of 1023.
    pod::Setting test_mark_frames{"test_mark_frames", 0, 1, 0};
};
