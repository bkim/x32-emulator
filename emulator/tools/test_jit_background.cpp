// Unit test for compiling DSP code in the background.
//
// When the firmware first reaches code that is not compiled yet (picking a new effect type does
// this), the engine runs the C++ compiler for seconds. The audio thread must not wait for it.
// Also checks that the list of words sent to the console stays small.
#include "../src/dsp/sharc_core.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

using x32::dsp::SharcCore;
using Clock = std::chrono::steady_clock;

static int failures = 0;
#define CHECK(cond)                                                   \
    do {                                                              \
        if (!(cond)) {                                                \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                               \
        }                                                             \
    } while (0)

static constexpr std::uint32_t kA = 0x90100;
static constexpr std::uint64_t kAdd = 0x013e0000188cull;  // R8 = R8 + R12
static constexpr std::uint64_t kSub = 0x013e0000288cull;  // R8 = R8 - R12
static constexpr std::uint64_t kJump = 0x063e00000000ull;
static constexpr std::uint64_t kSlice = 5541;             // one 48 kHz sample
static constexpr double kMaxSliceMs = 20.0;               // the output buffer holds about 21 ms

static double ms_since(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

// A core that has compiled the loop at kA and then moves on to an unknown loop at `at`.
static std::unique_ptr<SharcCore> at_new_code(std::uint32_t at) {
    auto c = std::make_unique<SharcCore>();
    c->reset();
    c->jit_background = true;
    c->ram_write48(kA, kAdd);
    c->ram_write48(kA + 1, kJump | kA);
    c->pc = kA;
    c->r[12] = 1;
    CHECK(c->compile_jit());
    c->run_cycles(kSlice);
    c->write48(at, kAdd);
    c->write48(at + 1, kJump | at);
    c->pc = at;
    c->r[8] = 0;
    return c;
}

static bool compiled(const SharcCore& c, std::uint32_t at) {
    return c.jit_run && !c.jit_dirty && c.jit_in_cfg[at];
}

// Runs slices until `at` is compiled; returns the longest slice and counts the steps.
static double run_until_compiled(SharcCore& c, std::uint32_t at, std::uint64_t* steps) {
    double longest = 0;
    const auto start = Clock::now();
    while (!compiled(c, at) && ms_since(start) < 60000) {
        const auto t = Clock::now();
        *steps += c.run_cycles(kSlice);
        longest = std::max(longest, ms_since(t));
        std::this_thread::sleep_for(std::chrono::microseconds(20));
    }
    return longest;
}

int main() {
    const auto cache = std::filesystem::temp_directory_path() /
                       ("x32_jit_test_" + std::to_string(Clock::now().time_since_epoch().count()));
    setenv("X32_JIT_CACHE", cache.c_str(), 1);  // nothing compiled yet

    {
        constexpr std::uint32_t kNew = 0x90800;
        auto c = at_new_code(kNew);
        std::uint64_t steps = 0;
        const double longest = run_until_compiled(*c, kNew, &steps);
        std::printf("new code: longest slice %.1f ms\n", longest);
        CHECK(compiled(*c, kNew));
        CHECK(longest < kMaxSliceMs);
        steps += c->run_cycles(kSlice);
        CHECK(static_cast<std::uint32_t>(c->r[8]) == (steps + 1) / 2);  // nothing lost or repeated
    }
    {
        // The code changes while its old version is being compiled.
        constexpr std::uint32_t kChanged = 0x90a00;
        auto c = at_new_code(kChanged);
        for (int i = 0; i < 20; ++i) c->run_cycles(kSlice);  // starts the compile
        CHECK(!compiled(*c, kChanged));
        c->write48(kChanged, kSub);
        c->pc = kChanged;
        c->r[8] = 1000000000;
        std::uint64_t steps = 0;
        const double longest = run_until_compiled(*c, kChanged, &steps);
        std::printf("changed code: longest slice %.1f ms\n", longest);
        CHECK(compiled(*c, kChanged));
        CHECK(longest < kMaxSliceMs);
        steps += c->run_cycles(kSlice);
        CHECK(static_cast<std::uint32_t>(c->r[8]) == 1000000000 - (steps + 1) / 2);
    }
    {
        // Code between two known parts is compiled ahead, since the firmware reaches it only
        // through jump tables. If it turns out to be data, the core stops doing that.
        constexpr std::uint32_t kGap = 0x90a00, kEnd = 0x90c00;
        auto c = std::make_unique<SharcCore>();
        c->reset();
        c->jit_background = c->jit_fill_gaps = true;
        c->write48(kA, kAdd);
        c->write48(kA + 1, kJump | kEnd);
        c->write48(kGap, kAdd);
        c->write48(kGap + 1, kJump | kGap);
        c->write48(kEnd, kAdd);
        c->write48(kEnd + 1, kJump | kA);
        c->pc = kA;
        CHECK(c->compile_jit());
        CHECK(compiled(*c, kGap));
        CHECK(!compiled(*c, kGap + 2));  // empty memory
        c->write48(kGap, kSub);
        CHECK(!c->jit_fill_gaps);
        CHECK(c->compile_jit());
        CHECK(!compiled(*c, kGap));
        CHECK(compiled(*c, kEnd));
    }
    {
        // Compiling leaves data memory alone: a page marked as holding code makes every write
        // to it slow.
        auto c = at_new_code(0x90c80);
        CHECK(c->compile_jit());
        CHECK(c->dm_page_aliased[0xb8000 >> SharcCore::kPageShift] == 0);
    }
    {
        // Words sent to the console: 1 million is under a minute of meters.
        auto c = std::make_unique<SharcCore>();
        c->reset();
        for (std::uint32_t i = 0; i < 1000000; ++i) c->write_dm(0x1003, i);
        CHECK(c->spi_txshift == 999999);
        CHECK(c->spi_tx.capacity() <= 1024);
    }
    std::filesystem::remove_all(cache);
    if (!failures) std::printf("all background compile tests passed\n");
    return failures ? 1 : 0;
}
