// CanNode on the P4's CAN controller, in a task of its own.
#pragma once

#include <atomic>

class FrameLock;

void can_bus_start(FrameLock &lock, const std::atomic<bool> &card);  // card: it is mounted
