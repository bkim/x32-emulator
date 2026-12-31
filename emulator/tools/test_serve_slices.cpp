// Unit tests for running audio in slices with host requests served between them.
#include "../src/dsp/serve_slices.h"

#include <cstdio>
#include <vector>

static int failures = 0;
#define CHECK(cond)                                                   \
    do {                                                              \
        if (!(cond)) {                                                \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                               \
        }                                                             \
    } while (0)

int main() {
    using x32::dsp::run_in_slices;
    std::vector<int> log;  // positive: frames run, 0: requests served
    auto run = [&](unsigned n) { log.push_back(static_cast<int>(n)); };
    auto serve = [&] { log.push_back(0); return true; };

    CHECK(run_in_slices(40, 16, run, serve));
    CHECK((log == std::vector<int>{16, 0, 16, 0, 8, 0}));

    log.clear();
    CHECK(run_in_slices(0, 16, run, serve));
    CHECK(log.empty());

    // A failed serve (client gone) stops the audio run.
    log.clear();
    auto gone = [&] { log.push_back(0); return false; };
    CHECK(!run_in_slices(48, 16, run, gone));
    CHECK((log == std::vector<int>{16, 0}));

    if (!failures) std::printf("all slice tests passed\n");
    return failures ? 1 : 0;
}
