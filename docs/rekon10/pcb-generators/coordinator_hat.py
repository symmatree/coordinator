"""Coordinator HAT starter netlist: parts, footprints and pin->net maps.

Pin keys are pin numbers as they appear in the symbol. Unlisted pins get a no-connect flag.
"""

PARTS = []


def part(ref, lib, sym, value, fp, pins, unit_pins=None):
    PARTS.append(dict(ref=ref, lib=lib, sym=sym, value=value, fp=fp, pins=pins))


GND = "GND"
V3 = "+3V3"
V5 = "+5V"

# --- power input, protection, monitor, soft start ---
part("J1", "Connector_Generic", "Conn_01x02", "XT30 pigtail (5V in)",
     "Connector_Wire:SolderWire-1.5sqmm_1x02_P6mm_D1.7mm_OD3mm", {"1": "VIN_RAW", "2": GND})
part("F1", "Device", "Fuse", "10A slow (0452010.MRL)",
     "Fuse:Fuse_Littelfuse-NANO2-451_453", {"1": "VIN_RAW", "2": "VIN_FUSED"})
part("D1", "Device", "D_TVS", "SMBJ6.0CA",
     "Diode_SMD:D_SMB", {"1": "VIN_FUSED", "2": GND})
part("C1", "Device", "C", "1u",
     "Capacitor_SMD:C_0805_2012Metric", {"1": "VIN_FUSED", "2": GND})
part("R1", "Device", "R", "2m 3W (CRE2512-FZ-R002E-3)",
     "Resistor_SMD:R_2512_6332Metric", {"1": "VIN_FUSED", "2": "VIN_SENSE"})
part("U1", "Sensor_Energy", "INA219AxD", "INA219AID",
     "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
     {"8": "VIN_FUSED", "7": "VIN_SENSE", "5": V3, "6": GND,
      "3": "I2C1_SDA", "4": "I2C1_SCL", "2": GND, "1": GND})
part("C2", "Device", "C", "100n", "Capacitor_SMD:C_0603_1608Metric", {"1": V3, "2": GND})
# P-FET soft start: source on the input, drain on the bus; R3 pulls the gate low through
# the Miller capacitor C3, which sets the turn-on slew; R2 holds it off.
part("Q1", "Transistor_FET", "SUD19P06-60", "SQD40031EL_GE3",
     "Package_TO_SOT_SMD:TO-252-2",
     {"1": "SS_GATE", "2": V5, "3": "VIN_SENSE"})
part("R2", "Device", "R", "1M", "Resistor_SMD:R_0603_1608Metric", {"1": "VIN_SENSE", "2": "SS_GATE"})
part("R3", "Device", "R", "10k", "Resistor_SMD:R_0603_1608Metric", {"1": "SS_GATE", "2": GND})
part("C3", "Device", "C", "47n", "Capacitor_SMD:C_0603_1608Metric", {"1": "SS_GATE", "2": V5})
part("C4", "Device", "C_Polarized", "470u 10V (10TZV470M8X10.5)",
     "Capacitor_SMD:CP_Elec_8x10.5", {"1": V5, "2": GND})

# --- Coordinator power through its header, behind an ideal diode ---
part("U2", "Power_Management", "LM74700", "LM74700-Q1 (DBV)",
     "Package_TO_SOT_SMD:SOT-23-6",
     {"1": "PI_VCAP", "2": GND, "3": V5, "4": "PI_5V", "5": "PI_GATE", "6": V5})
part("C5", "Device", "C", "100n", "Capacitor_SMD:C_0603_1608Metric", {"1": "PI_VCAP", "2": V5})
part("Q2", "Transistor_FET", "Q_NMOS_GSD", "IRLML0030",
     "Package_TO_SOT_SMD:SOT-23",
     {"1": "PI_GATE", "2": V5, "3": "PI_5V"})

# --- pigtail pads ---
for i in range(3):
    part(f"J{2+i}", "Connector_Generic", "Conn_01x02", "5V aux (Micro-Fit 2-pin)",
         "Connector_Molex:Molex_Micro-Fit_3.0_43650-0215_1x02_P3.00mm_Vertical", {"1": V5, "2": GND})

# --- Raspberry Pi header ---
pi = {"1": V3, "17": V3, "2": "PI_5V", "4": "PI_5V",
      "3": "I2C1_SDA", "5": "I2C1_SCL", "8": "UART_TX", "10": "UART_RX", "18": "PPS_COORD",
      "19": "SPI0_MOSI", "21": "SPI0_MISO", "23": "SPI0_SCLK", "24": "SPI0_CE0",
      "16": "PI_FC_GPIO", "35": "SPI1_MISO", "38": "SPI1_MOSI", "40": "SPI1_SCLK", "12": "SPI1_CE0", "11": "SPI1_CE1"}
for g in ["6", "9", "14", "20", "25", "30", "34", "39"]:
    pi[g] = GND
part("J5", "Connector", "Raspberry_Pi_4", "Pi 4 header (female for dev)",
     "Connector_PinSocket_2.54mm:PinSocket_2x20_P2.54mm_Vertical", pi)

# --- RTC and PPS buffer tree ---
rtc = {"1": "SPI0_CE0", "4": V3, "5": "SQW", "15": GND, "16": "VBAT",
       "17": "SPI0_MOSI", "18": "SPI0_SCLK", "20": "SPI0_SCLK", "19": "SPI0_MISO"}
for n in ["2", "7", "8", "9", "10", "11", "12", "13", "14"]:
    rtc[n] = GND  # datasheet: N.C., must be connected to ground
part("U3", "hat", "DS3234", "DS3234S#", "Package_SO:SOIC-20W_7.5x12.8mm_P1.27mm", rtc)
part("C6", "Device", "C", "100n", "Capacitor_SMD:C_0603_1608Metric", {"1": V3, "2": GND})
part("BT1", "Device", "Battery_Cell", "12mm coin (edge)",
     "Battery:BatteryHolder_Keystone_3000_1x12mm", {"1": "VBAT", "2": GND})
part("R4", "Device", "R", "10k", "Resistor_SMD:R_0603_1608Metric", {"1": V3, "2": "SQW"})
part("U4", "74xGxx", "74LVC1G17", "74LVC1G17",
     "Package_TO_SOT_SMD:SOT-23-5", {"2": "SQW", "3": GND, "4": "PPS_BUF", "5": V3})
part("C7", "Device", "C", "100n", "Capacitor_SMD:C_0603_1608Metric", {"1": V3, "2": GND})

# 541 outputs: U5 Y0 -> Coordinator (no series R), Y1 -> LED; legs 1-12 spread over U5-U7.
outs = {"U5": ["PPS_COORD", "LED_DRV"] + [f"BUF{i}" for i in range(1, 5)],
        "U6": [f"BUF{i}" for i in range(5, 9)],
        "U7": [f"BUF{i}" for i in range(9, 13)] + ["BUF_FC"]}
Y = ["18", "17", "16", "15", "14", "13", "12", "11"]  # Y0..Y7
A = ["2", "3", "4", "5", "6", "7", "8", "9"]          # A0..A7
for k, (ref, nets) in enumerate(outs.items()):
    pins = {"1": GND, "19": GND, "10": GND, "20": V3}
    for a in A:
        pins[a] = "PPS_BUF"
    for y, n in zip(Y, nets):
        pins[y] = n
    part(ref, "74xx", "74LS541", "74AHC541", "Package_SO:SOIC-20W_7.5x12.8mm_P1.27mm", pins)
    part(f"C{8+k}", "Device", "C", "100n", "Capacitor_SMD:C_0603_1608Metric", {"1": V3, "2": GND})

part("R5", "Device", "R", "1k", "Resistor_SMD:R_0603_1608Metric", {"1": "LED_DRV", "2": "LED_A"})
part("D2", "Device", "LED", "LED (PPS)", "LED_SMD:LED_0805_2012Metric", {"2": "LED_A", "1": GND})

for i in range(1, 13):
    part(f"R{5+i}", "Device", "R", "1k", "Resistor_SMD:R_0603_1608Metric",
         {"1": f"BUF{i}", "2": f"PPS{i}"})
    part(f"J{5+i}", "Connector_Generic", "Conn_01x03", f"PPS{i} (5V, GND, PPS)",
         "Connector_Molex:Molex_Micro-Fit_3.0_43650-0315_1x03_P3.00mm_Vertical",
         {"1": V5, "2": GND, "3": f"PPS{i}"})

# --- signal connectors ---
gh8 = "Connector_JST:JST_GH_BM08B-GHS-TBT_1x08-1MP_P1.25mm_Vertical"
gh4 = "Connector_JST:JST_GH_BM04B-GHS-TBT_1x04-1MP_P1.25mm_Vertical"
for i, cs in enumerate(["SPI1_CE0", "SPI1_CE1"]):
    # campod pigtail order: VCC, CS, INT1, MOSI, GND, MISO, GND, SCL
    part(f"J{18+i}", "Connector_Generic_MountingPin", "Conn_01x08_MountingPin",
         f"Accel {i} (SPI1 {cs[-3:]})", gh8,
         {"1": V3, "2": cs, "4": "SPI1_MOSI", "5": GND, "6": "SPI1_MISO", "7": GND,
          "8": "SPI1_SCLK", "MP": GND})
# JST XA (positive lock): 4-pin for the display, 3-pin for the FC serial, so the two cannot be
# swapped.
part("J20", "Connector_Generic", "Conn_01x04", "SH1106 display (JST XA)",
     "Connector_JST:JST_XA_B04B-XASK-1_1x04_P2.50mm_Vertical",
     {"1": GND, "2": V3, "3": "I2C1_SDA", "4": "I2C1_SCL"})
# FC link: serial, the FC's PPS leg, and a spare GPIO for an out-of-band signal either way. The
# GPIO has a 1k in series (limits current if both ends drive it, or if one side is unpowered) and
# a 100k pull-down on the Pi side so it idles low with nothing connected.
part("J21", "Connector_Generic", "Conn_01x05", "FC link (JST XA)",
     "Connector_JST:JST_XA_B05B-XASK-1_1x05_P2.50mm_Vertical",
     {"1": GND, "2": "UART_TX", "3": "UART_RX", "4": "PPS_FC", "5": "FC_GPIO"})
part("R18", "Device", "R", "1k", "Resistor_SMD:R_0603_1608Metric", {"1": "BUF_FC", "2": "PPS_FC"})
part("R19", "Device", "R", "1k", "Resistor_SMD:R_0603_1608Metric", {"1": "PI_FC_GPIO", "2": "FC_GPIO"})
part("R20", "Device", "R", "100k", "Resistor_SMD:R_0603_1608Metric", {"1": "PI_FC_GPIO", "2": GND})

for i, net in enumerate(["VBAT", V5, "VIN_RAW"]):
    part(f"#FLG0{i+1}", "power", "PWR_FLAG", "PWR_FLAG", "", {"1": net})

for i in range(4):
    part(f"H{1+i}", None, None, "M2.5", "MountingHole:MountingHole_2.7mm_M2.5", {})
