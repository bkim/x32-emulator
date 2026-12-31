// Unit tests for the capture buffer used by card_bridge_mac.
#include "card_bridge_core.h"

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

// Frame n of an interleaved test signal: channel c holds n*100 + c.
static std::vector<float> make(int first, int n, int ch) {
    std::vector<float> v;
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < ch; ++c) v.push_back(float((first + i) * 100 + c));
    return v;
}

static void silent_until_prefilled() {
    cardbridge::FrameRing ring(/*prefill=*/4, /*max_fill=*/8);
    float out[cardbridge::kChannels];
    auto in = make(1, 3, 2);
    ring.push(in.data(), 3, 2);
    ring.pop(out);
    CHECK(out[0] == 0.0f && out[1] == 0.0f);
    in = make(4, 1, 2);
    ring.push(in.data(), 1, 2);
    ring.pop(out);
    CHECK(out[0] == 100.0f && out[1] == 101.0f);
}

static void keeps_channel_order_and_zeroes_the_rest() {
    cardbridge::FrameRing ring(1, 8);
    float out[cardbridge::kChannels];
    for (float& s : out) s = 9.0f;
    auto in = make(1, 1, 16);
    ring.push(in.data(), 1, 16);
    ring.pop(out);
    for (int c = 0; c < 16; ++c) CHECK(out[c] == float(100 + c));
    for (int c = 16; c < cardbridge::kChannels; ++c) CHECK(out[c] == 0.0f);
}

static void skips_ahead_when_too_far_behind() {
    cardbridge::FrameRing ring(2, 4);
    float out[cardbridge::kChannels];
    auto in = make(1, 10, 1);
    ring.push(in.data(), 10, 1);
    ring.pop(out);
    CHECK(out[0] == 900.0f);  // only the newest prefill (2) frames are kept
    CHECK(ring.drops() == 8);
}

static void refills_after_running_dry() {
    cardbridge::FrameRing ring(2, 8);
    float out[cardbridge::kChannels];
    auto in = make(1, 2, 1);
    ring.push(in.data(), 2, 1);
    ring.pop(out);
    ring.pop(out);
    ring.pop(out);
    CHECK(out[0] == 0.0f);
    CHECK(ring.underruns() == 1);
    in = make(3, 1, 1);
    ring.push(in.data(), 1, 1);
    ring.pop(out);
    CHECK(out[0] == 0.0f);  // one frame is below the prefill of 2
}

int main() {
    silent_until_prefilled();
    keeps_channel_order_and_zeroes_the_rest();
    skips_ahead_when_too_far_behind();
    refills_after_running_dry();
    std::printf(failures ? "%d check(s) failed\n" : "all buffer tests passed\n", failures);
    return failures ? 1 : 0;
}
