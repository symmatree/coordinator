# Bench test of the Feather slcan bridge: P4 heartbeats in, echo round trips out.
import statistics, struct, sys, time
import can
port = sys.argv[1]
bitrate = int(sys.argv[2]) if len(sys.argv) > 2 else 1000000
bus = can.Bus(interface="slcan", channel=port, bitrate=bitrate, ttyBaudrate=115200)
t0 = time.time(); beats = []
while time.time() - t0 < 5:
    m = bus.recv(0.5)
    if m and m.arbitration_id == 0x110:
        n, ms = struct.unpack("<II", bytes(m.data))
        beats.append((n, ms)); print(f"heartbeat count={n} uptime_ms={ms}")
rtts = []
for i in range(50):
    payload = struct.pack("<II", i, 0xC0FFEE)
    t = time.perf_counter()
    bus.send(can.Message(arbitration_id=0x200, data=payload, is_extended_id=False))
    while True:
        m = bus.recv(1.0)
        if m is None:
            print("echo", i, "timed out"); break
        if m.arbitration_id == 0x201 and bytes(m.data) == payload:
            rtts.append((time.perf_counter() - t) * 1000); break
    time.sleep(0.05)
bus.shutdown()
print(f"heartbeats in 5 s: {len(beats)}; echo replies {len(rtts)}/50")
if rtts:
    print(f"round trip ms: median {statistics.median(rtts):.1f} min {min(rtts):.1f} max {max(rtts):.1f}")
