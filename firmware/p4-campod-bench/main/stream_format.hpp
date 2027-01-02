// The bytes of a recording's file: ../../p4-jpeg-bench/README.md, "The stream format". No ESP-IDF in here:
// test/ runs it on the host.
#pragma once

#include <sys/types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "label.hpp"

namespace stream {

inline constexpr size_t kSector = 512;  // every record starts on one
inline constexpr size_t kHeader = 128;  // a plane's or a log record's, one cache line before its bytes
inline constexpr const char *kPlaneNames[] = {"R", "Gr", "Gb", "B"};

// A plane's or a log record's length on the card.
constexpr size_t record_bytes(size_t payload)
{
    return (kHeader + payload + kSector - 1) / kSector * kSector;
}

// run_id is the recording's, in every record: another's is an earlier one's.
void write_plane_header(uint8_t *header, uint32_t run_id, uint32_t frame, uint32_t plane, uint32_t jpeg_bytes,
                        const Label &label);
void write_log_header(uint8_t *header, uint32_t run_id, uint32_t sequence, uint32_t text_bytes);
void write_end_record(uint8_t *sector, uint32_t frames);

// A frame exists once a commit says it is good. One that was lost gets a commit too, saying why.
enum Fate : uint32_t { kGood = 1, kOverwritten, kNeverSplit, kNotWritten };
inline constexpr uint32_t kNoFrame = UINT32_MAX;

struct Commit {
    uint32_t fate, frame, sensor_frame, pulse;
    float offset_us;
    uint32_t bytes[4], exposure_lines;
    int64_t end_us;
    uint32_t second, zero[3];
};
static_assert(sizeof(Commit) == 64);

// Commits waiting to be written, a sector of up to seven at a time.
class Commits {
   public:
    static constexpr size_t kMost = 64, kPerSector = 7, kMostSectors = kMost / kPerSector + 1;

    bool add(Fate fate, uint32_t frame, const Label &label, const uint32_t *bytes);  // false if there is no room
    void take(uint8_t *sector, uint32_t run_id);
    bool empty() const { return n_ == 0; }

   private:
    std::array<Commit, kMost> waiting_;
    size_t n_ = 0;
};

// Told of each record a walk passes, in order. It may move the file's position.
class Visitor {
   public:
    virtual ~Visitor() = default;
    virtual void plane(int frame, int plane, off_t jpeg, uint32_t bytes) {}
    virtual void log(off_t text, uint32_t bytes) {}
    virtual void commit(const Commit &c) {}
};

struct Extent {
    off_t end = 0;  // bytes up to and including the end record (or the last of this recording)
    size_t log_bytes = 0;
    int planes = 0, log_records = 0, good = 0;
    bool ended = false;  // it has its end record
};

// Goes through a file record by record. It ends at the end record, or at the first record that is not this
// recording's or not in order (one cut short: what follows is reserved space that may hold an earlier
// recording's), the same rule as split_stream.py.
Extent walk(int fd, Visitor *visitor = nullptr);

struct Located {
    off_t offset;
    uint32_t bytes;
};
std::optional<Located> find_plane(int fd, int frame, int plane);  // of a good frame

// "012_Gr.jpg", as the listings name a plane.
struct PlaneName {
    int frame, plane;
};
std::optional<PlaneName> parse_plane_name(const char *name);

}  // namespace stream
