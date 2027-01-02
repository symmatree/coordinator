// The pod as a DroneCAN node, on libcanard's C++ API: it gets an address, sends NodeStatus each second,
// takes the time from whoever sends it, and says who it is when asked. No ESP-IDF in here: can_bus.cpp
// joins it to the P4's controller, and test/ runs it on the host. Everything is called from one task.
#pragma once

#include <cstdint>
#include <string_view>

#define DRONECAN_CXX_WRAPPERS  // the generated messages carry what the C++ API needs
#include "canard.h"
// In this order: the service headers use callbacks.h, which only this one includes.
#include "canard/subscriber.h"
#include "canard/interface.h"
#include "canard/publisher.h"
#include "canard/service_server.h"
#include "dronecan_msgs.h"

class CanNode final : private Canard::Interface {
   public:
    struct Identity {
        uint8_t board_id[16];
        uint64_t image_id;  // the start of the firmware's SHA-256
        uint8_t chip_major, chip_minor;
    };

    // What the node needs of the pod, and of the controller.
    class Host {
       public:
        virtual ~Host() = default;
        virtual uint64_t now_us() = 0;
        virtual uint16_t heartbeat() = 0;                        // Heartbeat's bits
        virtual void time(uint64_t utc_us, uint64_t at_us) = 0;  // it was utc_us when now_us() read at_us
        virtual void record_as(std::string_view stream_id) = 0;  // empty: don't record
        virtual bool send(uint32_t id, const uint8_t *data, uint8_t len) = 0;  // extended frame; false if full
    };

    CanNode(Host &host, const Identity &identity);

    void receive(uint32_t id, const uint8_t *data, uint8_t len, uint64_t at_us);
    void poll();  // every few ms: what is due, and the transmit queue
    uint8_t address() const { return canardGetLocalNodeID(&canard_); }  // 0 until it has been given one

   private:
    template <typename M>
    using Handler = Canard::ObjCallback<CanNode, M>;

    // Canard::Interface.
    bool broadcast(const Canard::Transfer &t) override;
    bool request(uint8_t to, const Canard::Transfer &t) override { return direct(to, t, CanardRequest); }
    bool respond(uint8_t to, const Canard::Transfer &t) override { return direct(to, t, CanardResponse); }
    uint8_t get_node_id() const override { return address(); }
    bool direct(uint8_t to, const Canard::Transfer &t, CanardRequestResponse kind);

    void ask_for_address();
    uint64_t later(uint32_t least_ms, uint32_t spread_ms);
    uavcan_protocol_NodeStatus status();

    void on_allocation(const CanardRxTransfer &t, const uavcan_protocol_dynamic_node_id_Allocation &m);
    void on_time(const CanardRxTransfer &t, const dronecan_protocol_GlobalTime &m);
    void on_record(const CanardRxTransfer &t, const campod_Record &m);
    void on_info(const CanardRxTransfer &t, const uavcan_protocol_GetNodeInfoRequest &q);

    Host &host_;
    const Identity identity_;
    CanardInstance canard_;
    uint8_t pool_[2048];

    uint64_t ask_at_ = 0;
    unsigned ask_from_ = 0;
    uint8_t ask_transfer_ = 0;
    uint64_t next_status_ = 0, next_cleanup_ = 0;

    Canard::Publisher<uavcan_protocol_NodeStatus> status_out_{*this};
    Handler<uavcan_protocol_dynamic_node_id_Allocation> allocation_cb_{this, &CanNode::on_allocation};
    Canard::Subscriber<uavcan_protocol_dynamic_node_id_Allocation> allocation_{allocation_cb_, 0};
    Handler<dronecan_protocol_GlobalTime> time_cb_{this, &CanNode::on_time};
    Canard::Subscriber<dronecan_protocol_GlobalTime> time_{time_cb_, 0};
    Handler<campod_Record> record_cb_{this, &CanNode::on_record};
    Canard::Subscriber<campod_Record> record_{record_cb_, 0};
    Handler<uavcan_protocol_GetNodeInfoRequest> info_cb_{this, &CanNode::on_info};
    Canard::Server<uavcan_protocol_GetNodeInfoRequest> info_{*this, info_cb_};
};
