#include "stream_format.hpp"

#include <unistd.h>

#include <cstdio>
#include <cstring>

namespace stream {

static void write_header(uint8_t *to, size_t size, const char *magic, uint32_t a, uint32_t b, uint32_t c)
{
    memset(to, 0, size);
    memcpy(to, magic, 4);
    const uint32_t words[] = {a, b, c};
    memcpy(to + 4, words, sizeof(words));
}

void write_plane_header(uint8_t *header, uint32_t frame, uint32_t plane, uint32_t jpeg_bytes)
{
    write_header(header, kHeader, "P4PL", frame, plane, jpeg_bytes);
}

void write_log_header(uint8_t *header, uint32_t sequence, uint32_t text_bytes)
{
    write_header(header, kHeader, "P4LG", sequence, text_bytes, 0);
}

void write_end_record(uint8_t *sector, uint32_t frames)
{
    write_header(sector, kSector, "P4EN", frames, 0, 0);
}

Extent walk(int fd, Visitor *visitor)
{
    Extent e;
    int frame = 0, plane = 0;
    uint32_t h[4];
    while (lseek(fd, e.end, SEEK_SET) == e.end && read(fd, h, sizeof(h)) == (ssize_t)sizeof(h)) {
        if (memcmp(h, "P4EN", 4) == 0) {
            e.end += kSector;
            break;
        }
        if (memcmp(h, "P4LG", 4) == 0) {
            if ((int)h[1] != e.log_records) {
                break;
            }
            if (visitor) {
                visitor->log(e.end + kHeader, h[2]);
            }
            e.log_bytes += h[2];
            e.log_records++;
            e.end += record_bytes(h[2]);
            continue;
        }
        if (memcmp(h, "P4PL", 4) != 0 || (int)h[1] != frame || (int)h[2] != plane) {
            break;
        }
        if (visitor) {
            visitor->plane(frame, plane, e.end + kHeader, h[3]);
        }
        e.planes++;
        e.end += record_bytes(h[3]);
        if (++plane == 4) {
            plane = 0;
            frame++;
        }
    }
    return e;
}

std::optional<Located> find_plane(int fd, int frame, int plane)
{
    struct Finder final : Visitor {
        PlaneName want;
        std::optional<Located> found;
        void plane(int f, int p, off_t jpeg, uint32_t bytes) override
        {
            if (f == want.frame && p == want.plane) {
                found = Located{jpeg, bytes};
            }
        }
    } finder;
    finder.want = {frame, plane};
    walk(fd, &finder);
    return finder.found;
}

std::optional<PlaneName> parse_plane_name(const char *name)
{
    int frame;
    char plane[8];
    if (sscanf(name, "%d_%7[^.].jpg", &frame, plane) != 2) {
        return std::nullopt;
    }
    for (int i = 0; i < 4; i++) {
        if (strcmp(plane, kPlaneNames[i]) == 0) {
            return PlaneName{frame, i};
        }
    }
    return std::nullopt;
}

}  // namespace stream
