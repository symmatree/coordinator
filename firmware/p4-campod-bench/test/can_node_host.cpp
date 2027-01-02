// A pod with a pipe for a bus, for test_can_node.py: frames are lines of "<id> <data>" in hex, in on stdin
// and out on stdout. What it is told comes out on lines starting with '#'.
#include <poll.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#include "../main/can_node.hpp"
#include "../main/heartbeat.hpp"

struct PipeHost final : CanNode::Host {
    uint16_t flags = Heartbeat::kCamera | Heartbeat::kPps | Heartbeat::kAligned;
    uint64_t now_us() override
    {
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return t.tv_sec * 1000000ull + t.tv_nsec / 1000;
    }
    uint16_t heartbeat() override { return flags; }
    void time(uint64_t utc_us, uint64_t at_us) override
    {
        flags |= Heartbeat::kTimeKnown;
        printf("# time %llu age %llu\n", (unsigned long long)utc_us, (unsigned long long)(now_us() - at_us));
    }
    void record_as(std::string_view id) override { printf("# record '%.*s'\n", (int)id.size(), id.data()); }
    bool send(uint32_t id, const uint8_t *d, uint8_t n) override
    {
        printf("%08x ", id);
        for (int i = 0; i < n; i++) {
            printf("%02x", d[i]);
        }
        printf("\n");
        return true;
    }
};

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IOLBF, 0);
    CanNode::Identity who = {{}, 0x1122334455667788, 1, 3};
    memset(who.board_id, argc > 1 ? atoi(argv[1]) : 1, sizeof(who.board_id));
    PipeHost host;
    static CanNode node(host, who);
    std::string buf;
    for (;;) {
        pollfd p = {0, POLLIN, 0};
        if (poll(&p, 1, 5) > 0) {
            char in[4096];
            const ssize_t n = read(0, in, sizeof(in));
            if (n <= 0) {
                return 0;
            }
            buf.append(in, n);
            for (size_t e; (e = buf.find('\n')) != buf.npos; buf.erase(0, e + 1)) {
                uint8_t d[8];
                char *hex;
                const uint32_t id = strtoul(buf.c_str(), &hex, 16);
                int k = 0;
                for (hex++; k < 8 && sscanf(hex, "%2hhx", &d[k]) == 1; hex += 2, k++) {
                }
                node.receive(id, d, k, host.now_us());
            }
        }
        node.poll();
    }
}
