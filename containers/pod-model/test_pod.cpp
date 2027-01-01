// The rules in pod.cpp, and the log's buffer.
#include <cassert>
#include <cstdio>
#include <cstdlib>

#include "log_buffer.hpp"
#include "pod.hpp"

using namespace pod;

struct Fake : Device {
    std::vector<std::string> said;
    std::vector<File> files{{"a.p4s", 1}, {"b.p4s", 2}};
    int restarts = 0;
    const char *wrong = nullptr;
    void log(std::string_view line) override { said.emplace_back(line); }
    Status status() override
    {
        Status s;
        s.offset_us = -12.5f;
        s.good = 7;
        return s;
    }
    void time(uint64_t, uint64_t) override {}
    void restart() override { restarts++; }
    std::vector<File> list() override { return files; }
    bool remove(const std::string &n) override
    {
        return std::erase_if(files, [&n](const File &f) { return f.name == n; }) == 1;
    }
    const char *update_begin() override { return wrong; }
    const char *update_write(const uint8_t *, size_t) override { return nullptr; }
    const char *update_end() override { return wrong; }
    void update_abandon() override {}
};

static void test_pod()
{
    Fake d;
    Setting exposure("exposure_lines", 1, 20000, 38);
    Pod p(d, {"test", {}, 0, 1, 3}, {&exposure});

    // Retained: said again, it changes nothing and logs nothing.
    assert(p.want("flight-1").ok() && p.to_record() == "flight-1");
    const size_t n = d.said.size();
    assert(p.want("flight-1").ok() && d.said.size() == n);
    assert(p.want("no/slash").error == Result::kInvalid && p.to_record() == "flight-1");
    assert(p.want("next").error == Result::kInvalid);
    assert(p.want(std::string(33, 'x')).error == Result::kInvalid);

    assert(p.set("exposure_lines", 760).ok() && exposure == 760 && d.said.size() == n + 1);
    assert(p.set("exposure_lines", 760).ok() && d.said.size() == n + 1);
    assert(p.set("exposure_lines", 0).error == Result::kInvalid && exposure == 760);
    assert(p.set("nothing", 1).error == Result::kNotFound);

    // Recording: the card is left alone, and no update.
    std::vector<File> files;
    assert(p.list(&files).ok() && files.size() == 2);
    assert(!p.begin_recording("flight-2") && p.begin_recording("flight-1"));
    Status s = p.take_status();
    assert(s.doing == Doing::kRecording && s.recording == "flight-1" && s.why.empty() && s.good == 7);
    assert(p.list(&files).error == Result::kBusy && p.remove("a.p4s").error == Result::kBusy);
    assert(p.update_begin("x").error == Result::kBusy);
    p.not_recording("the time");
    s = p.take_status();
    assert(s.doing == Doing::kWaiting && s.why == "the time" && s.recording.empty());
    assert(p.remove("a.p4s").ok() && p.remove("a.p4s").error == Result::kNotFound);

    // Updating: nothing is to be recorded until it is over.
    d.wrong = "no";
    assert(p.update_begin("x").error == Result::kFailed && p.to_record() == "flight-1");
    d.wrong = nullptr;
    assert(p.update_begin("x").ok() && p.to_record().empty() && !p.begin_recording("flight-1"));
    assert(p.update_begin("x").error == Result::kBusy && p.list(&files).error == Result::kBusy);
    assert(p.take_status().why == "taking an update");
    p.update_abandon("x");
    assert(p.to_record() == "flight-1");
    assert(p.update_begin("x").ok() && p.update_end().ok() && d.restarts == 1);

    s = {};
    s.wanted = "a\"b";
    s.offset_us = -1.5f;
    s.card_mounted = true;
    const std::string json = to_json(s), line = to_log_line(s);
    assert(json.starts_with("{\"wanted\": \"a\\\"b\", \"doing\": \"idle\"") && json.ends_with("}"));
    assert(json.find("\"card_mounted\": true") != json.npos && json.find("\"offset_us\": -1.50") != json.npos);
    assert(line.starts_with("status wanted=\"a\\\"b\" doing=\"idle\"") && line.find(" card_mounted=1 ") != line.npos);
}

static void test_log()
{
    char memory[64], out[64];
    LogBuffer log(memory, sizeof(memory));
    auto take = [&](size_t room) { return std::string(out, log.take(out, room)); };
    log.add(1, "one", false);
    log.add(2, "two\nlines", true);
    assert(take(10) == "t=1 one\n" && take(64) == "t=2 two lines\n" && take(64).empty());
    assert(log.take_for_bus() == "two lines" && !log.take_for_bus());

    // Against a plain model of it: lines of every length, round and round the buffer.
    srand(1);
    std::deque<std::string> want;
    size_t held = 0, dropped = 0;
    for (int i = 0; i < 20000; i++) {
        if (rand() % 3) {
            const std::string text(rand() % 20, (char)('a' + i % 26)), line = "t=" + std::to_string(i) + " " + text + "\n";
            log.add(i, text, false);
            for (; held + line.size() > sizeof(memory); dropped++) {
                held -= want.front().size();
                want.pop_front();
            }
            want.push_back(line);
            held += line.size();
        } else {
            std::string expect;
            if (dropped) {
                expect = "log lines_dropped=" + std::to_string(dropped) + "\n";
            }
            for (dropped = 0; !want.empty() && expect.size() + want.front().size() <= sizeof(out); want.pop_front()) {
                expect += want.front();
                held -= want.front().size();
            }
            assert(take(sizeof(out)) == expect);
        }
    }
}

int main()
{
    test_pod();
    test_log();
    puts("pod, log_buffer: ok");
}
