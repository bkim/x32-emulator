// Tests StatsWriter: a stuck disk must not hold up the caller, and the last text must be written.
// c++ -std=c++20 -O2 -Isrc tools/test_stats_writer.cpp -o /tmp/t_stats && /tmp/t_stats
#include "dsp/stats_writer.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <string>
#include <thread>

#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

static std::string read_file(const fs::path& p) {
    std::ifstream f(p);
    return {std::istreambuf_iterator<char>(f), {}};
}

static void check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    std::fflush(stdout);
    if (!ok) _exit(1);  // a failing case may leave a thread stuck, so do not join it
}

int main() {
    char name[] = "/tmp/x32_stats_XXXXXX";
    const fs::path dir = mkdtemp(name);

    {
        const fs::path out = dir / "plain.txt";
        x32::dsp::StatsWriter w(out.string());
        w.submit("a=1\n");
        for (int i = 0; i < 200 && !fs::exists(out); ++i) std::this_thread::sleep_for(10ms);
        check(read_file(out) == "a=1\n", "a submitted text reaches the file");
        w.finish("a=2\n");
        check(read_file(out) == "a=2\n", "finish() has written its text when it returns");
    }
    {
        // Opening a FIFO for writing blocks until someone reads it, like a disk that hangs.
        const fs::path out = dir / "stuck.txt";
        const std::string tmp = out.string() + ".tmp";
        check(mkfifo(tmp.c_str(), 0600) == 0, "made a file that blocks its writer");
        x32::dsp::StatsWriter w(out.string());
        auto calls = std::async(std::launch::async, [&] {
            for (int i = 0; i < 100; ++i) w.submit("n=" + std::to_string(i) + "\n");
        });
        check(calls.wait_for(2s) == std::future_status::ready, "submit() does not wait for a stuck disk");
        std::this_thread::sleep_for(100ms);  // let the writer reach the stuck file
        std::thread reader([&] { read_file(tmp); });
        w.finish("last=1\n");
        reader.join();
        check(read_file(out) == "last=1\n", "the last text is written once the disk recovers");
    }
    fs::remove_all(dir);
    std::puts("stats_writer: all passed");
}
