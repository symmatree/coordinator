// The bytes of a recording: ../../p4-jpeg-bench/README.md, "The stream format". No ESP-IDF in here:
// test/ runs it on the host.
#pragma once

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace stream {

inline constexpr size_t kSector = 512;  // every record starts on one
inline constexpr size_t kHeader = 128;  // a plane's or a log record's, one cache line before its bytes
inline constexpr const char *kPlaneNames[] = {"R", "Gr", "Gb", "B"};

// A plane's or a log record's length on the card.
constexpr size_t record_bytes(size_t payload)
{
    return (kHeader + payload + kSector - 1) / kSector * kSector;
}

void write_plane_header(uint8_t *header, uint32_t frame, uint32_t plane, uint32_t jpeg_bytes);
void write_log_header(uint8_t *header, uint32_t sequence, uint32_t text_bytes);
void write_end_record(uint8_t *sector, uint32_t frames);

// Told of each record a walk passes, in order. It may move the file's position.
class Visitor {
   public:
    virtual ~Visitor() = default;
    virtual void plane(int frame, int plane, off_t jpeg, uint32_t bytes) {}
    virtual void log(off_t text, uint32_t bytes) {}
};

struct Extent {
    off_t end = 0;  // bytes up to and including the end record (or the last plane)
    size_t log_bytes = 0;
    int planes = 0, log_records = 0;
};

// Goes through a stream record by record. It ends at the end record, or at the first record that is
// not the next in order (a run cut short: what follows is preallocated space that may hold an earlier
// run's records), the same rule as split_stream.py.
Extent walk(int fd, Visitor *visitor = nullptr);

struct Located {
    off_t offset;
    uint32_t bytes;
};
std::optional<Located> find_plane(int fd, int frame, int plane);

// "012_Gr.jpg", as the listings name a plane.
struct PlaneName {
    int frame, plane;
};
std::optional<PlaneName> parse_plane_name(const char *name);

}  // namespace stream
