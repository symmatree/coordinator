// What the pod says each second, in the 16 bits DroneCAN's NodeStatus leaves to the node.
#pragma once

#include <cstdint>

struct Heartbeat {
    static constexpr uint16_t kCamera = 1 << 0;     // a frame ended in the last second
    static constexpr uint16_t kPps = 1 << 1;        // a pulse came in the last second
    static constexpr uint16_t kTimeKnown = 1 << 2;  // it has been told which second a pulse was
    static constexpr uint16_t kAligned = 1 << 3;    // the last frame's middle was within 200 us of a pulse
    static constexpr uint16_t kRecording = 1 << 4;
    static constexpr uint16_t kSaved = 1 << 5;  // recording, and the last image was saved: written, and aligned

    static constexpr uint16_t kReady = kCamera | kPps | kTimeKnown | kAligned;
};
