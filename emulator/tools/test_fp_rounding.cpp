// Unit test for the SHARC float rounding mode (MODE1 bit 15, TRUNC).
//
// The console firmware runs both DSPs with TRUNC set. Slow envelopes depend on it: each pass
// subtracts less than half a unit in the last place, so round-to-nearest returns the old value
// and the envelope never moves (the Precision Limiter's gain reduction stayed lit).
#include "../src/dsp/sharc_core.h"

#include <cfenv>
#include <cstdio>
#include <cstring>
#include <memory>

using x32::dsp::SharcCore;

static int failures = 0;
#define CHECK(cond)                                                   \
    do {                                                              \
        if (!(cond)) {                                                \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                               \
        }                                                             \
    } while (0)

static std::uint32_t bits(float f) { std::uint32_t u; std::memcpy(&u, &f, 4); return u; }
static float flt(std::uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }

static constexpr std::uint32_t kPc = 0x90100;
static constexpr std::uint32_t kTrunc = 1u << 15;
static constexpr float kStart = 0.0625596493f;  // the limiter's stuck gain
static constexpr float kStep = -2.04995776e-9f; // its release step, under half an ulp

// Runs `op` followed by a jump back to it for `passes` rounds.
static std::unique_ptr<SharcCore> run(std::uint64_t op, std::uint32_t mode1, int passes, bool jit) {
    auto c = std::make_unique<SharcCore>();
    c->reset();
    c->jit_disabled = !jit;
    c->ram_write48(kPc, op);
    c->ram_write48(kPc + 1, 0x063e00000000ull | kPc);  // JUMP kPc
    c->pc = kPc;
    c->mode1 = mode1;
    c->r[8] = bits(kStart);
    c->r[12] = bits(kStep);
    c->r[11] = bits(1.75f);
    c->r[4] = 0;
    if (jit) CHECK(c->compile_jit());
    c->run_cycles(static_cast<std::uint64_t>(passes) * 2);
    CHECK(c->unsupported == 0);
    return c;
}

int main() {
    constexpr std::uint64_t kAdd = 0x013e0008188cull;    // F8 = F8 + F12
    constexpr std::uint64_t kFixBy = 0x013e000d91b4ull;  // R1 = FIX F11 BY R4
    for (bool jit : {false, true}) {
        std::printf("%s\n", jit ? "jit" : "interpreter");
        // Rounding to nearest: the step is lost.
        CHECK(run(kAdd, 0, 1000, jit)->r[8] == bits(kStart));
        // Truncating: every pass moves one ulp towards zero.
        const std::uint32_t got = run(kAdd, kTrunc, 1000, jit)->r[8];
        CHECK(got == bits(kStart) - 1000);
        CHECK(flt(got) < kStart);
        // FIX follows the same bit.
        CHECK(run(kFixBy, 0, 1, jit)->r[1] == 2);
        CHECK(run(kFixBy, kTrunc, 1, jit)->r[1] == 1);
        // The caller's own rounding mode is left alone.
        CHECK(std::fegetround() == FE_TONEAREST);
    }
    if (!failures) std::printf("all rounding tests passed\n");
    return failures ? 1 : 0;
}
