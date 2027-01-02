#include "stream_format.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace stream {

// zlib's CRC-32.
static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) {
            c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0);
        }
    }
    return ~c;
}

static void write_header(uint8_t *to, size_t size, const char *magic, std::initializer_list<uint32_t> words)
{
    memset(to, 0, size);
    memcpy(to, magic, 4);
    memcpy(to + 4, words.begin(), words.size() * sizeof(uint32_t));
}

void write_plane_header(uint8_t *header, uint32_t run_id, uint32_t frame, uint32_t plane, uint32_t jpeg_bytes,
                        const Label &label)
{
    write_header(header, kHeader, "P4PL",
                 {frame, plane, jpeg_bytes, run_id, label.sensor_frame, label.pulse, label.second});
}

void write_log_header(uint8_t *header, uint32_t run_id, uint32_t sequence, uint32_t text_bytes)
{
    write_header(header, kHeader, "P4LG", {sequence, text_bytes, run_id});
}

void write_end_record(uint8_t *sector, uint32_t frames) { write_header(sector, kSector, "P4EN", {frames}); }

struct CommitSector {
    char magic[4];  // "P4CM"
    uint32_t run_id, count, crc;  // the CRC-32 of the entries
    uint32_t zero[12];
    Commit entry[Commits::kPerSector];
};
static_assert(sizeof(CommitSector) == kSector);

bool Commits::add(Fate fate, uint32_t frame, const Label &l, const uint32_t *bytes)
{
    if (n_ == waiting_.size()) {
        return false;
    }
    Commit &c = waiting_[n_++];
    c = {.fate = fate, .frame = frame, .sensor_frame = l.sensor_frame, .pulse = l.pulse, .offset_us = l.offset_us,
         .bytes = {}, .exposure_lines = l.exposure_lines, .end_us = l.end_us, .second = l.second, .zero = {}};
    if (bytes) {
        memcpy(c.bytes, bytes, sizeof(c.bytes));
    }
    return true;
}

void Commits::take(uint8_t *sector, uint32_t run_id)
{
    const size_t n = std::min(n_, kPerSector);
    CommitSector s = {};
    memcpy(s.magic, "P4CM", 4);
    s.run_id = run_id;
    s.count = n;
    std::copy_n(waiting_.begin(), n, s.entry);
    s.crc = crc32((const uint8_t *)s.entry, sizeof(s.entry));
    memcpy(sector, &s, sizeof(s));
    std::copy(waiting_.begin() + n, waiting_.begin() + n_, waiting_.begin());
    n_ -= n;
}

Extent walk(int fd, Visitor *visitor)
{
    Extent e;
    Visitor nobody;
    Visitor &v = visitor ? *visitor : nobody;
    int frame = 0, plane = 0;       // the next in order
    std::optional<uint32_t> run, log;  // the file's first record says which recording, its first log where that is
    uint32_t h[8];
    while (lseek(fd, e.end, SEEK_SET) == e.end && read(fd, h, sizeof(h)) == (ssize_t)sizeof(h)) {
        if (memcmp(h, "P4EN", 4) == 0) {
            e.end += kSector;
            e.ended = true;
            break;
        }
        if (memcmp(h, "P4CM", 4) == 0) {
            CommitSector s;
            if (h[1] != run.value_or(h[1]) || lseek(fd, e.end, SEEK_SET) != e.end ||
                read(fd, &s, sizeof(s)) != (ssize_t)sizeof(s) || s.count > Commits::kPerSector ||
                s.crc != crc32((const uint8_t *)s.entry, sizeof(s.entry))) {
                break;
            }
            run = h[1];
            for (uint32_t i = 0; i < s.count; i++) {
                e.good += s.entry[i].fate == kGood;
                v.commit(s.entry[i]);
            }
            e.end += kSector;
        } else if (memcmp(h, "P4LG", 4) == 0) {
            if (h[3] != run.value_or(h[3]) || h[1] != log.value_or(h[1])) {
                break;
            }
            run = h[3];
            log = h[1] + 1;
            v.log(e.end + kHeader, h[2]);
            e.log_bytes += h[2];
            e.log_records++;
            e.end += record_bytes(h[2]);
        } else if (memcmp(h, "P4PL", 4) == 0) {
            // The next plane of this frame, or the first of a later one: a frame given up part-way
            // leaves fewer than four.
            const int f = (int)h[1], p = (int)h[2];
            if (h[4] != run.value_or(h[4]) || !((f == frame && p == plane) || (p == 0 && f >= frame))) {
                break;
            }
            run = h[4];
            v.plane(f, p, e.end + kHeader, h[3]);
            e.planes++;
            e.end += record_bytes(h[3]);
            frame = p == 3 ? f + 1 : f;
            plane = (p + 1) % 4;
        } else {
            break;
        }
    }
    return e;
}

std::optional<Located> find_plane(int fd, int frame, int plane)
{
    struct Finder final : Visitor {
        PlaneName want;
        std::optional<Located> found;
        bool good = false;
        void plane(int f, int p, off_t jpeg, uint32_t bytes) override
        {
            if (f == want.frame && p == want.plane) {
                found = Located{jpeg, bytes};
            }
        }
        void commit(const Commit &c) override { good = good || (c.fate == kGood && (int)c.frame == want.frame); }
    } finder;
    finder.want = {frame, plane};
    walk(fd, &finder);
    return finder.good ? finder.found : std::nullopt;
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
