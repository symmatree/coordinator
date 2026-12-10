"""Campod header board netlist: parts, footprints and pin->net maps."""
PARTS = []


def part(ref, lib, sym, value, fp, pins, dnp=False):
    PARTS.append(dict(ref=ref, lib=lib, sym=sym, value=value, fp=fp, pins=pins, dnp=dnp))


GND, V3 = "GND", "+3V3"
# In: 5 V, GND, PPS on a right-angle 3-pin Micro-Fit from the Coordinator HAT.
part("J1", "Connector_Generic", "Conn_01x03", "5V, GND, PPS (Micro-Fit R/A)",
     "Connector_Molex:Molex_Micro-Fit_3.0_43650-0300_1x03_P3.00mm_Horizontal",
     {"1": "5V_IN", "2": GND, "3": "PPS"})
# Ideal diode into the Zero's 5 V pins: the Zero's gadget USB port can also power its rail, and
# this stops that (or a bench supply on its micro-USB) driving current back up the cable.
part("U1", "Power_Management", "LM74700", "LM74700-Q1 (DBV)", "Package_TO_SOT_SMD:SOT-23-6",
     {"1": "VCAP", "2": GND, "3": "5V_IN", "4": "ZERO_5V", "5": "GATE", "6": "5V_IN"})
part("C1", "Device", "C", "100n", "Capacitor_SMD:C_0603_1608Metric", {"1": "VCAP", "2": "5V_IN"})
part("Q1", "Transistor_FET", "Q_NMOS_GSD", "IRLML0030", "Package_TO_SOT_SMD:SOT-23",
     {"1": "GATE", "2": "5V_IN", "3": "ZERO_5V"})
part("C2", "Device", "C", "22u 10V", "Capacitor_SMD:C_0805_2012Metric", {"1": "ZERO_5V", "2": GND})
# Input capacitance for the LM74700, at least 22 nF per its datasheet; the cable is hot-plugged.
part("C3", "Device", "C", "100n", "Capacitor_SMD:C_0603_1608Metric", {"1": "5V_IN", "2": GND})
zero = {"1": V3, "17": V3, "2": "ZERO_5V", "4": "ZERO_5V", "37": "PPS",
        "19": "SPI0_MOSI", "21": "SPI0_MISO", "23": "SPI0_SCLK", "24": "SPI0_CE0", "26": "SPI0_CE1"}
for g in ["6", "9", "14", "20", "25", "30", "34", "39"]:
    zero[g] = GND
part("J2", "Connector", "Raspberry_Pi_4", "Zero 40-pin (soldered onto its header)",
     "Connector_PinHeader_2.54mm:PinHeader_2x20_P2.54mm_Vertical", zero)
# Each accelerometer socket has two footprints in parallel: side-entry J3/J4 on the board edge
# and vertical J5/J6 just inboard. Fit one of each pair; the vertical ones are fitted.
gh8 = {"side": "Connector_JST:JST_GH_SM08B-GHS-TB_1x08-1MP_P1.25mm_Horizontal",
       "vertical": "Connector_JST:JST_GH_BM08B-GHS-TBT_1x08-1MP_P1.25mm_Vertical"}
for i, cs in enumerate(["SPI0_CE0", "SPI0_CE1"]):
    # campod pigtail order: VCC, CS, INT1, MOSI, GND, MISO, GND, SCL
    pins = {"1": V3, "2": cs, "4": "SPI0_MOSI", "5": GND, "6": "SPI0_MISO", "7": GND,
            "8": "SPI0_SCLK", "MP": GND}
    name = f"Accel {['camera', 'arm'][i]} ({cs[-3:]})"
    part(f"J{3+i}", "Connector_Generic_MountingPin", "Conn_01x08_MountingPin",
         f"{name}, side entry", gh8["side"], pins, dnp=True)
    part(f"J{5+i}", "Connector_Generic_MountingPin", "Conn_01x08_MountingPin",
         f"{name}, vertical", gh8["vertical"], pins)
part("#FLG01", "power", "PWR_FLAG", "PWR_FLAG", "", {"1": "5V_IN"})
