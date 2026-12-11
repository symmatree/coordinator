"""FC breakout board netlist: parts, footprints and pin->net maps.

Pin keys are pin numbers as they appear in the symbol. Unlisted pins get a no-connect flag.
"""
PARTS = []


def part(ref, lib, sym, value, fp, pins, dnp=False):
    PARTS.append(dict(ref=ref, lib=lib, sym=sym, value=value, fp=fp, pins=pins, dnp=dnp))


GND = "GND"
# FC rails, each from its own whip: 5V is battery side, dark on USB; 4V5 is up on USB too.
V5, V4V5, V9 = "5V", "4V5", "9V"
# One 3.3 V LDO per I2C bus, fed from that bus's side.
I2C1_3V3, I2C2_3V3 = "3V3_I2C1", "3V3_I2C2"

# --- whips: a solder pad per FC pad ---
WIRE_SIG = "Connector_Wire:SolderWire-0.25sqmm_1x01_D0.65mm_OD1.7mm"
WIRE_PWR = "Connector_Wire:SolderWire-0.5sqmm_1x01_D0.9mm_OD2.1mm"
# Ground from three sides of the FC (left, bottom, right), so each signal group has a return
#   beside it and one broken whip leaves ground connected; 5V and 4V5 doubled; the FC has one
#   9V pad.
whips = [(f"G ({side})", GND, WIRE_PWR) for side in ("left", "bottom", "right")]
whips += [("5V (a)", V5, WIRE_PWR), ("5V (b)", V5, WIRE_PWR),
          ("4V5 (a)", V4V5, WIRE_PWR), ("4V5 (b)", V4V5, WIRE_PWR), ("9V", V9, WIRE_PWR)]
for u in ("1", "2", "3", "4", "6", "7"):
    whips += [(f"T{u}", f"T{u}", WIRE_SIG), (f"R{u}", f"R{u}", WIRE_SIG)]
whips += [("SDA1", "SDA1", WIRE_SIG), ("SCL1", "SCL1", WIRE_SIG),
          ("SDA2", "SDA2", WIRE_SIG), ("SCL2", "SCL2", WIRE_SIG),
          ("BUZ-", "BUZ-", WIRE_SIG), ("S11", "S11", WIRE_SIG), ("S12", "S12", WIRE_SIG)]
for i, (pad, net, fp) in enumerate(whips):
    part(f"W{i+1}", "Connector_Generic", "Conn_01x01", f"FC {pad}", fp, {"1": net})

# --- 3.3 V for the I2C sockets ---
for i, (vin, vout) in enumerate([(V5, I2C1_3V3), (V4V5, I2C2_3V3)]):
    u = f"U{i+1}"
    part(u, "Regulator_Linear", "MIC5504-3.3YM5", "MIC5504-3.3YM5", "Package_TO_SOT_SMD:SOT-23-5",
         {"1": vin, "2": GND, "3": vin, "5": vout})
    part(f"C{2*i+1}", "Device", "C", "1u", "Capacitor_SMD:C_0603_1608Metric", {"1": vin, "2": GND})
    part(f"C{2*i+2}", "Device", "C", "1u", "Capacitor_SMD:C_0603_1608Metric", {"1": vout, "2": GND})

# --- sockets, all JST XA ---
XA = {n: f"Connector_JST:JST_XA_B0{n}B-XASK-1_1x0{n}_P2.50mm_Vertical" for n in (3, 4, 5)}
j = 1


def socket(value, pins):
    global j
    part(f"J{j}", "Connector_Generic", f"Conn_01x0{len(pins)}", value, XA[len(pins)],
         {str(k + 1): n for k, n in enumerate(pins)})
    j += 1


# I2C: GND, 3V3, SDA, SCL, the order of the Coordinator HAT's display socket.
for name in ("rangefinder", "PM02D", "spare"):
    socket(f"I2C1 {name}", [GND, I2C1_3V3, "SDA1", "SCL1"])
for name in ("GPS compass", "SH1106", "spare"):
    socket(f"I2C2 {name}", [GND, I2C2_3V3, "SDA2", "SCL2"])
# Serial: GND, power, the FC's TX, the FC's RX. UART1 is the only free UART; its two sockets
# offer 4V5 or 5V, and one is used at a time.
for name, uart, rail in [("GPS", "2", V4V5), ("ELRS", "6", V4V5), ("mLRS", "7", V4V5),
                         ("spare 4V5", "1", V4V5), ("spare 5V", "1", V5), ("VTX", "3", V9)]:
    socket(f"UART{uart} {name}", [GND, rail, f"T{uart}", f"R{uart}"])
# Coordinator: straight through to the HAT's FC link (GND, Pi TX, Pi RX, PPS, spare GPIO), so
# pin 2 lands on the FC's RX and pin 3 on its TX; PPS (through 1k at the HAT) to S12.
socket("Coordinator", [GND, "R4", "T4", "S12", "S11"])
socket("Buzzer", [V5, "BUZ-", GND])

for i, net in enumerate((GND, V5, V4V5, V9)):
    part(f"#FLG0{i+1}", "power", "PWR_FLAG", "PWR_FLAG", "", {"1": net})
