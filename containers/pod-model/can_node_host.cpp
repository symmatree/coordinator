// A pod with a pipe for a bus, for test_can_node.py: frames are lines of "<id> <data>" in hex, in on stdin
// and out on stdout. Its log, and what the model asks of the device, are lines starting with '#'.
#include <poll.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "can_node.hpp"

static uint64_t clock_us()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ull + t.tv_nsec / 1000;
}

static char s_memory[4096];
static pod::LogBuffer s_log(s_memory, sizeof(s_memory));
static pod::Setting s_exposure("exposure_lines", 1, 20000, 38), s_offset("lock_offset_us", -400000, 400000, 0);

struct HostDevice final : pod::Device {
    std::vector<pod::File> files{{"a.p4s", 1}, {"b.p4s", 2}};
    uint32_t got = 0, sum = 0;
    void log(std::string_view line) override
    {
        const bool status = line.starts_with("status");
        s_log.add((int64_t)clock_us(), line, !status);
        if (!status) {
            printf("# %.*s\n", (int)line.size(), line.data());
        }
    }
    pod::Status status() override
    {
        pod::Status s;
        s.second = 1798176061;
        s.offset_us = -12.5f;
        s.exposure_lines = s_exposure;
        s.chip_celsius = -7;
        s.card_free_mb = 61000;
        s.never_split = 100000;
        return s;
    }
    void time(uint64_t utc_us, uint64_t at_us) override
    {
        printf("# time %llu age %lld\n", (unsigned long long)utc_us, (long long)(clock_us() - at_us));
    }
    uint64_t restart_at = 0;
    void restart() override { restart_at = clock_us() + 200000; }
    std::vector<pod::File> list() override { return files; }
    bool remove(const std::string &n) override
    {
        return std::erase_if(files, [&n](const pod::File &f) { return f.name == n; }) == 1;
    }
    const char *update_begin() override
    {
        got = sum = 0;
        return nullptr;
    }
    const char *update_write(const uint8_t *d, size_t n) override
    {
        for (size_t i = 0; i < n; i++) {
            sum = sum * 31 + d[i];
        }
        got += n;
        return nullptr;
    }
    const char *update_end() override
    {
        printf("# update end %u %u\n", got, sum);
        return got == 1000 ? "not an image" : nullptr;
    }
    void update_abandon() override {}
};

struct HostPort final : pod::CanPort {
    bool send(uint32_t id, const uint8_t *d, uint8_t n) override
    {
        printf("%08x ", id);
        for (int i = 0; i < n; i++) {
            printf("%02x", d[i]);
        }
        printf("\n");
        return true;
    }
    uint64_t now_us() override { return clock_us(); }
    uint64_t last_pulse_us() override { return clock_us() / 1000000 * 1000000; }
    void run(std::function<void()> job) override { job(); }
};

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IOLBF, 0);
    pod::Identity who = {"campod.p4", {}, 0x1122334455667788, 1, 3};
    memset(who.board_id, argc > 1 ? atoi(argv[1]) : 1, sizeof(who.board_id));
    HostDevice device;
    HostPort port;
    pod::Pod pod(device, who, {&s_exposure, &s_offset});
    static pod::CanNode node(pod, s_log, port);
    std::string buf;
    uint64_t next_status = 0;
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
                node.receive(id, d, k, clock_us());
            }
        }
        if (clock_us() >= next_status) {
            next_status = clock_us() + 1000000;
            pod.take_status();
        }
        node.poll();
        if (device.restart_at && clock_us() > device.restart_at) {
            return 0;
        }
    }
}
