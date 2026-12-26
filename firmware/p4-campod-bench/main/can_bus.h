// pod_node on the P4's CAN controller, in a task of its own: started first, before the card or the
// camera, so that a pod whose capture side fails is still on the bus.
#pragma once

#include "pod_node.h"

// Fills in the rest of the config: the transport, the clock, the IDs and the restart.
void can_bus_start(pod_node_config_t *c);
uint16_t can_bus_errors(void);
