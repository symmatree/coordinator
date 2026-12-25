// slcan bridge for the Adafruit RP2040 CAN Bus Feather (MCP25625): the CAN bus as an slcan
// (LAWICEL) serial device over USB, for Linux's slcan driver (slcand) or python-can's slcan
// interface. README.md has the commands it answers.

#include <Adafruit_MCP2515.h>

Adafruit_MCP2515 mcp(PIN_CAN_CS);

static const long RATES[] = {10000, 20000, 50000, 100000, 125000, 250000, 500000, 800000, 1000000};
static long s_rate = 1000000;  // until an Sn command says otherwise
static bool s_open = false;
static char s_cmd[40];
static int s_len = 0;

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_hex(const char *s, int n, long *out)
{
    long v = 0;
    for (int i = 0; i < n; i++) {
        int h = hexval(s[i]);
        if (h < 0) return false;
        v = v << 4 | h;
    }
    *out = v;
    return true;
}

static void ok() { Serial.write('\r'); }
static void bell() { Serial.write('\a'); }

// t/T/r/R: send a frame.
static bool send(const char *c, int len)
{
    bool ext = c[0] == 'T' || c[0] == 'R', rtr = c[0] == 'r' || c[0] == 'R';
    int idn = ext ? 8 : 3;
    long id, dlc;
    if (len < 1 + idn + 1 || !parse_hex(c + 1, idn, &id) || !parse_hex(c + 1 + idn, 1, &dlc) ||
        dlc > 8 || (!rtr && len != 1 + idn + 1 + 2 * dlc)) {
        return false;
    }
    if (ext) {
        mcp.beginExtendedPacket(id, dlc, rtr);
    } else {
        mcp.beginPacket(id, dlc, rtr);
    }
    for (int i = 0; !rtr && i < dlc; i++) {
        long b;
        parse_hex(c + 2 + idn + 2 * i, 2, &b);
        mcp.write((uint8_t)b);
    }
    return mcp.endPacket() == 1;
}

static void command(const char *c, int len)
{
    switch (c[0]) {
    case 'S':
        if (len == 2 && c[1] >= '0' && c[1] <= '8' && !s_open) {
            s_rate = RATES[c[1] - '0'];
            ok();
        } else {
            bell();
        }
        break;
    case 'O':
        s_open = mcp.begin(s_rate) == 1;
        s_open ? ok() : bell();
        break;
    case 'L':  // listen-only
        s_open = mcp.begin(s_rate) == 1 && mcp.observe() == 1;
        s_open ? ok() : bell();
        break;
    case 'C':
        mcp.end();
        s_open = false;
        ok();
        break;
    case 't': case 'T': case 'r': case 'R':
        if (s_open && send(c, len)) {
            Serial.write(c[0] == 't' || c[0] == 'r' ? 'z' : 'Z');
            ok();
        } else {
            bell();
        }
        break;
    case 'V':
        Serial.print("V0101");
        ok();
        break;
    case 'N':
        Serial.print("NP4CB");
        ok();
        break;
    case 'F':
        Serial.print("F00");
        ok();
        break;
    default:
        // Z (timestamps), X (auto-poll), s (custom timing) and the rest: accepted, ignored.
        ok();
        break;
    }
}

void setup()
{
    // The MCP25625's transceiver out of standby, the controller out of reset.
    pinMode(PIN_CAN_STANDBY, OUTPUT);
    digitalWrite(PIN_CAN_STANDBY, LOW);
    pinMode(PIN_CAN_RESET, OUTPUT);
    digitalWrite(PIN_CAN_RESET, LOW);
    delay(10);
    digitalWrite(PIN_CAN_RESET, HIGH);
    delay(10);
    Serial.begin(115200);
}

void loop()
{
    while (Serial.available()) {
        char ch = Serial.read();
        if (ch == '\r' || ch == '\n') {
            if (s_len) {
                s_cmd[s_len] = 0;
                command(s_cmd, s_len);
            }
            s_len = 0;
        } else if (s_len < (int)sizeof(s_cmd) - 1) {
            s_cmd[s_len++] = ch;
        }
    }
    if (!s_open) {
        return;
    }
    int n = mcp.parsePacket();
    if (n || mcp.packetRtr()) {
        char out[32];
        long id = mcp.packetId();
        int dlc = mcp.packetRtr() ? mcp.packetDlc() : n;
        int o;
        if (mcp.packetExtended()) {
            o = snprintf(out, sizeof(out), "%c%08lX%d", mcp.packetRtr() ? 'R' : 'T', id, dlc);
        } else {
            o = snprintf(out, sizeof(out), "%c%03lX%d", mcp.packetRtr() ? 'r' : 't', id, dlc);
        }
        while (!mcp.packetRtr() && mcp.available() && o < (int)sizeof(out) - 3) {
            o += snprintf(out + o, sizeof(out) - o, "%02X", mcp.read());
        }
        out[o++] = '\r';
        Serial.write(out, o);
    }
}
