// CanNode on the P4's CAN controller, in a task of its own.
#pragma once

#include <cstdint>

class FrameLock;

void can_bus_start(FrameLock &lock);
