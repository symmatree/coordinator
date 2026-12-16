-- payload-collect.lua -- relay start and stop of collection to the payload (coordinator#970).
--
-- An echo, with no state of its own. Two inputs, one output:
--
--   a mission marker: MAV_CMD_DO_SEND_SCRIPT_MESSAGE (217) with param1 1 (this script's id)
--     and param2 1 to start, 0 to stop. AP_Mission hands the item to scripting
--     (AP_Scripting::handle_mission_command) and mission_receive() returns it.
--   a command from any MAVLink channel: COMMAND_LONG MAV_CMD_USER_1 (31010), param1 1 to
--     start, 0 to stop -- the coordinator's router relaying a start or stop from the Linux
--     side, or a ground station. The command is blocked from ArduPilot's own handling and
--     acknowledged here, accepted.
--
-- Each start or stop goes out once as NAMED_VALUE_FLOAT "collect" (1 or 0) through
-- GCS::send_named_float, which sends on every channel that is not private and has received
-- MAVLink since boot, and logs it as NVF; with a `COLLECT n` STATUSTEXT. The coordinator's
-- router maps it to the boolean on disk the payload captures from. Which input decides when
-- is for the senders to keep clean; the last event wins.
--
-- Lives on the FC's SD card as APM/scripts/payload-collect.lua, with ArduPilot's Lua
-- MAVLink modules beside it in APM/scripts/modules/MAVLink/ (copied from Copter-4.7.3,
-- ardupilot/scripts/modules/). SCR_ENABLE 1; scripts load at boot.

local mavlink_msgs = require("MAVLink/mavlink_msgs")

local SCRIPT_ID = 1
local MAV_CMD_USER_1 = 31010
local MAV_RESULT_ACCEPTED = 0
local MAV_SEVERITY_INFO = 6

local COMMAND_LONG_ID = mavlink_msgs.get_msgid("COMMAND_LONG")
local msg_map = {[COMMAND_LONG_ID] = "COMMAND_LONG"}

mavlink:init(4, 1)
mavlink:register_rx_msgid(COMMAND_LONG_ID)
mavlink:block_command(MAV_CMD_USER_1)

local function relay(value, from)
  local v = (value ~= nil and value >= 0.5) and 1 or 0
  gcs:send_named_float("collect", v)
  gcs:send_text(MAV_SEVERITY_INFO, string.format("COLLECT %d (%s)", v, from))
end

local function update()
  local time_ms, id, value = mission_receive()
  while time_ms do
    if id == SCRIPT_ID then
      relay(value, "mission")
    end
    time_ms, id, value = mission_receive()
  end

  local msg, chan = mavlink:receive_chan()
  while msg do
    local cmd = mavlink_msgs.decode(msg, msg_map)
    if cmd ~= nil and cmd.msgid == COMMAND_LONG_ID and cmd.command == MAV_CMD_USER_1 then
      relay(cmd.param1, "command")
      mavlink:send_chan(chan, mavlink_msgs.encode("COMMAND_ACK", {
        command = cmd.command, result = MAV_RESULT_ACCEPTED, progress = 0,
        result_param2 = 0, target_system = cmd.sysid, target_component = cmd.compid}))
    end
    msg, chan = mavlink:receive_chan()
  end
  return update, 100
end

gcs:send_text(MAV_SEVERITY_INFO, "COLLECT relay loaded")
return update, 1000
