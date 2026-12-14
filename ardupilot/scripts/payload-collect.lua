-- payload-collect.lua -- tell the payload when the mission is collecting (coordinator#970).
--
-- A mission marks each survey leg with MAV_CMD_DO_SEND_SCRIPT_MESSAGE (217), param1 = 1 (this
-- script's id) and param2 = 1 at the leg's start, 0 at its end. AP_Mission hands the item to
-- scripting (AP_Scripting::handle_mission_command) and mission_receive() returns it here; 217
-- is mission-only, not accepted as a COMMAND_LONG.
--
-- The state goes out as NAMED_VALUE_FLOAT "collect" (1 or 0) through GCS::send_named_float,
-- which sends on every channel that is not private and has received MAVLink since boot: the
-- coordinator's link and mLRS, not the private ELRS link. The dataflash logs it as NVF. It is
-- sent on each change and repeated twice after, a second apart, rather than streamed: a change
-- is what the payload acts on. Outside Auto, or disarmed, it is 0: a
-- mission left mid-leg does not leave the payload collecting.
--
-- Lives on the FC's SD card as APM/scripts/payload-collect.lua (SCR_ENABLE 1); scripts load
-- at boot.

local SCRIPT_ID = 1
local AUTO = 3
local REPEATS = 3          -- sends per change, one a second
local MAV_SEVERITY_INFO = 6

local collect = 0          -- what the last leg marker said
local sent = -1            -- the state last sent
local repeats_left = 0

local function state()
  if not arming:is_armed() or vehicle:get_mode() ~= AUTO then
    return 0
  end
  return collect
end

local function update()
  local time_ms, id, value = mission_receive()
  while time_ms do
    if id == SCRIPT_ID then
      collect = (value ~= nil and value >= 0.5) and 1 or 0
    end
    time_ms, id, value = mission_receive()
  end

  local now = state()
  if now ~= sent then
    sent = now
    repeats_left = REPEATS
    gcs:send_text(MAV_SEVERITY_INFO, string.format("COLLECT %d", now))
  end
  if repeats_left > 0 then
    gcs:send_named_float("collect", now)
    repeats_left = repeats_left - 1
    return update, 1000
  end
  return update, 200
end

gcs:send_text(MAV_SEVERITY_INFO, "COLLECT script loaded")
return update, 1000
