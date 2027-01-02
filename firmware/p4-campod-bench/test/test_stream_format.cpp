// A recording's file, written with stream_format.cpp and walked back.
#include "../main/stream_format.hpp"

#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;

static constexpr uint32_t kRun = 0x1234567, kEarlier = 0x7654321;

static Label label_of(int frame)
{
    return {.sensor_frame = (uint32_t)frame + 100, .pulse = (uint32_t)frame + 50, .second = (uint32_t)frame + 1798176000,
            .exposure_lines = 38, .offset_us = 1.5f, .end_us = 1000000ll * frame, .window_us = 0, .lines = 0};
}

static uint32_t jpeg_bytes(int frame, int plane) { return 300 + 500 * plane + frame; }

static void add(Bytes &file, const uint8_t *header, const std::string &payload)
{
    const size_t at = file.size();
    file.resize(at + stream::record_bytes(payload.size()));
    memcpy(&file[at], header, stream::kHeader);
    memcpy(&file[at + stream::kHeader], payload.data(), payload.size());
}

static void add_plane(Bytes &file, int frame, int plane, uint32_t run = kRun)
{
    uint8_t h[stream::kHeader];
    const std::string jpeg = "\xff\xd8" + std::string(jpeg_bytes(frame, plane) - 2, (char)('a' + plane));
    stream::write_plane_header(h, run, frame, plane, jpeg.size(), label_of(frame));
    add(file, h, jpeg);
}

static void add_log(Bytes &file, int sequence, const std::string &text, uint32_t run = kRun)
{
    uint8_t h[stream::kHeader];
    stream::write_log_header(h, run, sequence, text.size());
    add(file, h, text);
}

static void add_commits(Bytes &file, stream::Commits &c)
{
    file.resize(file.size() + stream::kSector);
    c.take(&file[file.size() - stream::kSector], kRun);
}

static void commit_good(stream::Commits &c, int frame)
{
    uint32_t bytes[4];
    for (int p = 0; p < 4; p++) {
        bytes[p] = jpeg_bytes(frame, p);
    }
    assert(c.add(stream::kGood, frame, label_of(frame), bytes));
}

static int open_with(const Bytes &file)
{
    char name[] = "/tmp/streamXXXXXX";
    const int fd = mkstemp(name);
    unlink(name);
    assert(write(fd, file.data(), file.size()) == (ssize_t)file.size());
    return fd;
}

static stream::Extent walk(const Bytes &file)
{
    const int fd = open_with(file);
    const stream::Extent e = stream::walk(fd);
    close(fd);
    return e;
}

int main(int argc, char **argv)
{
    // The layout, in the README's words.
    uint8_t h[stream::kHeader];
    memset(h, 0xff, sizeof(h));
    stream::write_plane_header(h, 9, 7, 2, 0x01020304, {.sensor_frame = 5, .pulse = 6, .second = 8, .exposure_lines = 0,
                                                        .offset_us = 0, .end_us = 0, .window_us = 0, .lines = 0});
    const uint8_t want[] = {'P', '4', 'P', 'L', 7, 0, 0, 0, 2, 0, 0, 0, 4, 3, 2, 1, 9, 0,
                            0,   0,   5,   0,   0, 0, 6, 0, 0, 0, 8, 0, 0, 0, 0};
    assert(memcmp(h, want, sizeof(want)) == 0 && h[sizeof(h) - 1] == 0);
    assert(stream::record_bytes(384) == 512 && stream::record_bytes(385) == 1024);

    // As the writer does it: a frame's commit in front of the next one's first plane, the last with the end.
    // Frame 1 is overwritten after two planes, and a frame after it was never split. The log goes on from an
    // earlier file's.
    Bytes file;
    stream::Commits c;
    add_log(file, 4, "boot\n");
    for (int f = 0; f < 3; f++) {
        add_commits(file, c);
        for (int p = 0; p < (f == 1 ? 2 : 4); p++) {
            add_plane(file, f, p);
        }
        if (f == 1) {
            assert(c.add(stream::kOverwritten, 1, label_of(1), nullptr));
            assert(c.add(stream::kNeverSplit, stream::kNoFrame, label_of(7), nullptr));
        } else {
            commit_good(c, f);
        }
    }
    add_log(file, 5, std::string(600, 'x'));
    const Bytes cut = file;
    add_commits(file, c);
    assert(c.empty());
    file.resize(file.size() + stream::kSector);
    stream::write_end_record(&file[file.size() - stream::kSector], 2);
    const size_t whole = file.size();
    add_plane(file, 3, 0);  // an earlier recording's, past the end record

    const int fd = open_with(file);
    struct Fates : stream::Visitor {
        std::string seen;
        void commit(const stream::Commit &c) override { seen += std::to_string(c.fate) + ":" + std::to_string(c.sensor_frame) + " "; }
    } fates;
    const stream::Extent e = stream::walk(fd, &fates);
    assert(e.end == (off_t)whole && e.ended && e.planes == 10 && e.good == 2 && e.log_records == 2 && e.log_bytes == 605);
    assert(fates.seen == "1:100 2:101 3:107 1:102 ");
    const auto at = stream::find_plane(fd, 2, 2);
    char b[2];
    assert(at && at->bytes == jpeg_bytes(2, 2) && pread(fd, b, 1, at->offset + at->bytes - 1) == 1 && b[0] == 'c');
    assert(!stream::find_plane(fd, 1, 0));  // not a frame, though its planes are there
    assert(!stream::find_plane(fd, 3, 0));
    close(fd);

    // Cut short, over an earlier recording's records.
    for (int kind = 0; kind < 3; kind++) {
        Bytes f = cut;
        if (kind == 0) {
            add_plane(f, 3, 0, kEarlier);
        } else if (kind == 1) {
            add_log(f, 6, "stale", kEarlier);
        } else {
            add_commits(f, c);
            f[f.size() - 10] ^= 1;  // a commit that did not all get there
        }
        const stream::Extent s = walk(f);
        assert(s.end == (off_t)cut.size() && !s.ended && s.good == 1);
    }

    // More than a sector of them, and more than there is room for.
    for (size_t i = 0; i < stream::Commits::kMost; i++) {
        commit_good(c, i);
    }
    assert(!c.add(stream::kGood, 0, label_of(0), nullptr));
    Bytes many;
    while (!c.empty()) {
        add_commits(many, c);
    }
    assert(many.size() == stream::Commits::kMostSectors * stream::kSector);
    assert(walk(many).good == (int)stream::Commits::kMost);

    const auto name = stream::parse_plane_name("012_Gr.jpg");
    assert(name && name->frame == 12 && name->plane == 1);
    assert(!stream::parse_plane_name("log.txt") && !stream::parse_plane_name("012_X.jpg"));
    if (argc > 1) {  // for split_stream.py to read
        std::ofstream(argv[1], std::ios::binary).write((const char *)file.data(), file.size());
    }
    puts("stream_format: ok");
}
