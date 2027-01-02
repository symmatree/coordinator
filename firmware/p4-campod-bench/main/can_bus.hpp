// CanNode on the P4's CAN controller, in a task of its own.
#pragma once

class FrameLock;
class Recorder;

void can_bus_start(FrameLock &lock, Recorder &recorder);
