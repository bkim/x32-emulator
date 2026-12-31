// Capture buffer between a CoreAudio input device and the DSP server's card port.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

namespace cardbridge {

constexpr int kChannels = 32;
using Frame = std::array<float, kChannels>;

// The device clock and the emulator clock drift apart, so the buffer waits for
// `prefill` frames before it starts, and drops back to that level if it ever
// holds more than `max_fill`.
class FrameRing {
public:
    FrameRing(std::size_t prefill, std::size_t max_fill)
        : prefill_(prefill), max_fill_(max_fill) {}

    void push(const float* interleaved, std::size_t frames, int channels) {
        std::lock_guard<std::mutex> lock(mu_);
        for (std::size_t i = 0; i < frames; ++i) {
            Frame f{};
            for (int c = 0; c < channels && c < kChannels; ++c)
                f[c] = interleaved[i * channels + c];
            q_.push_back(f);
        }
        if (q_.size() > max_fill_) {
            while (q_.size() > prefill_) {
                q_.pop_front();
                ++drops_;
            }
        }
    }

    void pop(float* out) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!running_ && q_.size() >= prefill_) running_ = true;
        if (running_ && q_.empty()) {
            running_ = false;
            ++underruns_;
        }
        Frame f{};
        if (running_) {
            f = q_.front();
            q_.pop_front();
        }
        for (int c = 0; c < kChannels; ++c) out[c] = f[c];
    }

    std::uint64_t drops() {
        std::lock_guard<std::mutex> lock(mu_);
        return drops_;
    }
    std::uint64_t underruns() {
        std::lock_guard<std::mutex> lock(mu_);
        return underruns_;
    }

private:
    std::mutex mu_;
    std::deque<Frame> q_;
    std::size_t prefill_, max_fill_;
    bool running_ = false;
    std::uint64_t drops_ = 0, underruns_ = 0;
};

}  // namespace cardbridge
