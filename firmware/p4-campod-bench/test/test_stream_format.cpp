// A small recording, written with stream_format.cpp and walked back.
#include "../main/stream_format.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <unistd.h>

using Bytes = std::vector<uint8_t>;

static void add(Bytes &file, uint8_t *header, const std::string &payload)
{
    size_t at = file.size();
    file.resize(at + stream::record_bytes(payload.size()));
    memcpy(&file[at], header, stream::kHeader);
    memcpy(&file[at + stream::kHeader], payload.data(), payload.size());
}

static void add_plane(Bytes &file, int frame, int plane)
{
    uint8_t h[stream::kHeader];
    std::string jpeg(300 + 500 * plane + frame, (char)('a' + plane));
    stream::write_plane_header(h, frame, plane, jpeg.size());
    add(file, h, jpeg);
}

static void add_log(Bytes &file, int sequence, const std::string &text)
{
    uint8_t h[stream::kHeader];
    stream::write_log_header(h, sequence, text.size());
    add(file, h, text);
}

static int open_with(const Bytes &file)
{
    char name[] = "/tmp/streamXXXXXX";
    int fd = mkstemp(name);
    unlink(name);
    assert(write(fd, file.data(), file.size()) == (ssize_t)file.size());
    return fd;
}

int main()
{
    // The layout, in the README's words: magic, then three little-endian words, then zeros.
    uint8_t h[stream::kHeader];
    memset(h, 0xff, sizeof(h));
    stream::write_plane_header(h, 7, 2, 0x01020304);
    const uint8_t want[] = {'P', '4', 'P', 'L', 7, 0, 0, 0, 2, 0, 0, 0, 4, 3, 2, 1, 0};
    assert(memcmp(h, want, sizeof(want)) == 0 && h[sizeof(h) - 1] == 0);
    assert(stream::record_bytes(384) == 512 && stream::record_bytes(385) == 1024);

    Bytes file;
    add_log(file, 0, "boot\n");
    for (int p = 0; p < 4; p++) {
        add_plane(file, 0, p);
    }
    add_log(file, 1, std::string(600, 'x'));
    for (int p = 0; p < 4; p++) {
        add_plane(file, 1, p);
    }
    const size_t unfinished = file.size();
    Bytes cut = file;
    file.resize(file.size() + stream::kSector);
    stream::write_end_record(&file[unfinished], 2);
    const size_t whole = file.size();
    add_plane(file, 2, 0);  // an earlier run's, past the end record

    int fd = open_with(file);
    stream::Extent e = stream::walk(fd);
    assert(e.end == (off_t)whole && e.planes == 8 && e.log_records == 2 && e.log_bytes == 605);

    auto at = stream::find_plane(fd, 1, 2);
    assert(at && at->bytes == 1301);
    char c[2];
    assert(pread(fd, c, 1, at->offset) == 1 && c[0] == 'c');
    assert(pread(fd, c, 1, at->offset + at->bytes - 1) == 1 && c[0] == 'c');
    assert(!stream::find_plane(fd, 2, 0));
    close(fd);

    // A run cut short, over an earlier one's records: out of order, so not this run's.
    add_plane(cut, 5, 0);
    fd = open_with(cut);
    assert(stream::walk(fd).end == (off_t)unfinished);
    close(fd);
    cut.resize(unfinished);
    add_log(cut, 0, "stale");
    fd = open_with(cut);
    assert(stream::walk(fd).end == (off_t)unfinished);
    close(fd);

    auto name = stream::parse_plane_name("012_Gr.jpg");
    assert(name && name->frame == 12 && name->plane == 1);
    assert(!stream::parse_plane_name("log.txt") && !stream::parse_plane_name("012_X.jpg"));
    puts("stream_format: ok");
}
