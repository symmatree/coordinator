// pod_node with a pipe for a bus: frames are lines of "<id> <data>" in hex, in on stdin and out on
// stdout. What the node asks of the pod is printed as lines starting with '#'. test_pod_node.py runs it.
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../main/pod_node.h"

static volatile int32_t s_exposure = 38, s_offset;
static const pod_setting_t SETTINGS[] = {{"exposure_lines", &s_exposure, 1, 20000, 38},
                                         {"lock_offset_us", &s_offset, -400000, 400000, 0}};
static uint64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000ull + t.tv_nsec / 1000;
}
static bool send(uint32_t id, const uint8_t *d, uint8_t n)
{
    printf("%08x ", id);
    for (int i = 0; i < n; i++) {
        printf("%02x", d[i]);
    }
    printf("\n");
    return true;
}
static uint8_t capture(bool start, const char *id, char reason[91])
{
    printf("# capture %s '%s'\n", start ? "start" : "stop", id);
    if (start && strcmp(id, "busy") == 0) {
        strcpy(reason, "already recording a, and this is a reason long enough to need several frames");
        return 1;
    }
    return 0;
}
static void on_time(uint64_t utc_us, uint64_t at_us)
{
    printf("# time %llu age %lld\n", (unsigned long long)utc_us, (long long)(now_us() - at_us));
}
static void status(struct campod_PodStatus *s)
{
    s->state = 2;
    s->second = 1798176061;
    s->offset_us = -12.5f;
    s->exposure_lines = (uint16_t)s_exposure;
    s->chip_celsius = -7;
    s->card_free_mb = 61000;
}
static void restart(void)
{
    printf("# restart\n");
    exit(0);
}

static uint32_t s_got, s_sum;
static const char *update_begin(void)
{
    printf("# update begin\n");
    s_got = s_sum = 0;
    return NULL;
}
static bool update_write(const uint8_t *d, uint16_t n)
{
    for (int i = 0; i < n; i++) {
        s_sum = s_sum * 31 + d[i];
    }
    s_got += n;
    return true;
}
static const char *update_end(void)
{
    printf("# update end %u %u\n", s_got, s_sum);
    return s_got == 1000 ? "not an image" : NULL;
}
static void update_abandon(void) { printf("# update abandoned at %u\n", s_got); }
static uint64_t last_pulse_us(void) { return now_us() / 1000000 * 1000000; }

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    pod_node_config_t c = {.send = send, .now_us = now_us, .capture = capture, .time = on_time,
                           .status = status, .restart = restart, .settings = SETTINGS, .nsettings = 2,
                           .last_pulse_us = last_pulse_us, .update_begin = update_begin,
                           .update_write = update_write, .update_end = update_end,
                           .update_abandon = update_abandon, .image_id = 0x1122334455667788};
    memset(c.unique_id, argc > 1 ? atoi(argv[1]) : 1, 16);
    pod_node_init(&c);
    static char buf[4096];
    size_t have = 0;
    for (;;) {
        struct pollfd p = {.fd = 0, .events = POLLIN};
        if (poll(&p, 1, 5) > 0) {
            ssize_t n = read(0, buf + have, sizeof(buf) - 1 - have);
            if (n <= 0) {
                return 0;
            }
            have += n;
            for (char *e; (e = memchr(buf, '\n', have)) != NULL;) {
                *e = 0;
                uint8_t d[8];
                char *hex;
                uint32_t id = strtoul(buf, &hex, 16);
                int k = 0;
                for (hex++; k < 8 && hex[0] && hex[1]; hex += 2, k++) {
                    sscanf(hex, "%2hhx", &d[k]);
                }
                pod_node_receive(id, d, k, now_us());
                have -= e + 1 - buf;
                memmove(buf, e + 1, have);
            }
        }
        pod_node_poll();
    }
}
