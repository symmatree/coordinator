// The pod model over DroneCAN. Everything but what Port's run() is given is called from one task.
#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#define DRONECAN_CXX_WRAPPERS  // the generated messages carry what the C++ API needs
#include "canard.h"
// In this order: the service headers use callbacks.h, which only this one includes.
#include "canard/subscriber.h"
#include "canard/interface.h"
#include "canard/publisher.h"
#include "canard/service_client.h"
#include "canard/service_server.h"
#include "dronecan_msgs.h"

#include "log_buffer.hpp"
#include "pod.hpp"

namespace pod {

// What the node needs of the controller and its task.
class CanPort {
   public:
    virtual ~CanPort() = default;
    virtual bool send(uint32_t id, const uint8_t *data, uint8_t len) = 0;  // extended frame; false if full
    virtual uint64_t now_us() = 0;
    virtual uint64_t last_pulse_us() = 0;  // now_us() at the last PPS edge, or 0
    virtual void run(std::function<void()> job) = 0;  // elsewhere, for what would hold the bus up
};

class CanNode final : private Canard::Interface {
   public:
    CanNode(Pod &pod, LogBuffer &log, CanPort &port);

    void receive(uint32_t id, const uint8_t *data, uint8_t len, uint64_t at_us);
    void poll();  // every few ms: what is due, and the transmit queue
    uint8_t id() const { return canardGetLocalNodeID(&canard_); }  // 0 until the coordinator has given one
    bool hears_coordinator(uint64_t now_us) const { return heard_us_ && now_us - heard_us_ < 5000000; }

   private:
    template <typename M>
    using Handler = Canard::ObjCallback<CanNode, M>;

    // Canard::Interface.
    bool broadcast(const Canard::Transfer &t) override;
    bool request(uint8_t to, const Canard::Transfer &t) override { return direct(to, t, CanardRequest); }
    bool respond(uint8_t to, const Canard::Transfer &t) override { return direct(to, t, CanardResponse); }
    uint8_t get_node_id() const override { return id(); }
    bool direct(uint8_t to, const Canard::Transfer &t, CanardRequestResponse kind);

    // Getting an ID.
    void ask_for_id();
    void on_allocation(const CanardRxTransfer &t, const uavcan_protocol_dynamic_node_id_Allocation &m);
    uint64_t later(uint32_t least_ms, uint32_t spread_ms);

    // What the coordinator sends every pod.
    void on_time(const CanardRxTransfer &t, const dronecan_protocol_GlobalTime &m);
    void on_record(const CanardRxTransfer &t, const campod_Record &m);
    void on_note(const CanardRxTransfer &t, const uavcan_protocol_debug_LogMessage &m);

    // What it asks of one.
    void on_info(const CanardRxTransfer &t, const uavcan_protocol_GetNodeInfoRequest &q);
    void on_setting(const CanardRxTransfer &t, const uavcan_protocol_param_GetSetRequest &q);
    void on_restart(const CanardRxTransfer &t, const uavcan_protocol_RestartNodeRequest &q);
    void on_list(const CanardRxTransfer &t, const uavcan_protocol_file_GetDirectoryEntryInfoRequest &q);
    void on_delete(const CanardRxTransfer &t, const uavcan_protocol_file_DeleteRequest &q);
    void on_update(const CanardRxTransfer &t, const uavcan_protocol_file_BeginFirmwareUpdateRequest &q);
    void on_read(const CanardRxTransfer &t, const uavcan_protocol_file_ReadResponse &r);

    void send_status(uint64_t now);
    void send_log();
    void poll_update(uint64_t now);
    void stop_update(const char *why);
    uavcan_protocol_NodeStatus node_status();
    // Runs work elsewhere, and what it returns here after. One at a time: asked again meanwhile, the
    // pod says nothing, and the asker tries again.
    void in_background(std::function<std::function<void()>()> work);

    Pod &pod_;
    LogBuffer &log_;
    CanPort &port_;
    CanardInstance canard_;
    uint8_t pool_[8192];

    uint64_t ask_at_ = 0;
    unsigned ask_from_ = 0;
    uint8_t ask_tid_ = 0;

    uint8_t coordinator_ = 0;  // who sends the time
    uint64_t heard_us_ = 0;
    uint64_t next_status_ = 0, next_cleanup_ = 0;

    std::mutex mutex_;  // over these two
    bool working_ = false;
    std::function<void()> finished_;

    struct {
        bool on = false, asked = false;
        uint8_t source = 0, tries = 0;
        std::string path;
        uint32_t at = 0;  // bytes written
        uint64_t asked_us = 0;
    } update_;

    Canard::Publisher<uavcan_protocol_NodeStatus> node_status_{*this};
    Canard::Publisher<campod_PodStatus> status_{*this};
    Canard::Publisher<uavcan_protocol_debug_LogMessage> log_out_{*this};

    Handler<uavcan_protocol_dynamic_node_id_Allocation> allocation_cb_{this, &CanNode::on_allocation};
    Canard::Subscriber<uavcan_protocol_dynamic_node_id_Allocation> allocation_{allocation_cb_, 0};
    Handler<dronecan_protocol_GlobalTime> time_cb_{this, &CanNode::on_time};
    Canard::Subscriber<dronecan_protocol_GlobalTime> time_{time_cb_, 0};
    Handler<campod_Record> record_cb_{this, &CanNode::on_record};
    Canard::Subscriber<campod_Record> record_{record_cb_, 0};
    Handler<uavcan_protocol_debug_LogMessage> note_cb_{this, &CanNode::on_note};
    Canard::Subscriber<uavcan_protocol_debug_LogMessage> note_{note_cb_, 0};

    Handler<uavcan_protocol_GetNodeInfoRequest> info_cb_{this, &CanNode::on_info};
    Canard::Server<uavcan_protocol_GetNodeInfoRequest> info_{*this, info_cb_};
    Handler<uavcan_protocol_param_GetSetRequest> setting_cb_{this, &CanNode::on_setting};
    Canard::Server<uavcan_protocol_param_GetSetRequest> setting_{*this, setting_cb_};
    Handler<uavcan_protocol_RestartNodeRequest> restart_cb_{this, &CanNode::on_restart};
    Canard::Server<uavcan_protocol_RestartNodeRequest> restart_{*this, restart_cb_};
    Handler<uavcan_protocol_file_GetDirectoryEntryInfoRequest> list_cb_{this, &CanNode::on_list};
    Canard::Server<uavcan_protocol_file_GetDirectoryEntryInfoRequest> list_{*this, list_cb_};
    Handler<uavcan_protocol_file_DeleteRequest> delete_cb_{this, &CanNode::on_delete};
    Canard::Server<uavcan_protocol_file_DeleteRequest> delete_{*this, delete_cb_};
    Handler<uavcan_protocol_file_BeginFirmwareUpdateRequest> update_cb_{this, &CanNode::on_update};
    Canard::Server<uavcan_protocol_file_BeginFirmwareUpdateRequest> update_server_{*this, update_cb_};
    Handler<uavcan_protocol_file_ReadResponse> read_cb_{this, &CanNode::on_read};
    Canard::Client<uavcan_protocol_file_ReadResponse> read_{*this, read_cb_};
};

}  // namespace pod
