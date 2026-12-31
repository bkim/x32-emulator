// The DSP server's side of the card bridge: card audio travels in blocks of
// sample frames, so the server makes two socket calls per block, not per sample.
//
// Packet, both directions: u32 magic 'CRD2', seq, frames, channels (32), then
// frames * 32 floats. The bridge answers each packet with one of the same size.
// A block of 1 is the original one-packet-per-sample protocol.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <vector>

namespace x32::dsp {

class CardLink {
public:
    static constexpr std::uint32_t kMagic = 0x32445243u;
    static constexpr unsigned kChannels = 32, kMaxBlock = 1024;
    using Frame = std::array<float, kChannels>;

    explicit CardLink(unsigned block = 1)
        : block_(block < 1 ? 1 : block > kMaxBlock ? kMaxBlock : block) {}

    // Exchange one sample frame. send(ptr, len) and recv(ptr, len) must not
    // block; they return the bytes moved, 0 for a closed connection and a
    // negative value for "try again". Returns false when the link is dead.
    template <class Send, class Recv>
    bool tick(const float* out, float* in, Send&& send, Recv&& recv) {
        const auto* o = reinterpret_cast<const unsigned char*>(out);
        tx_.insert(tx_.end(), o, o + kFrameBytes);
        if (++collected_ == block_) {
            const std::uint32_t hdr[4] = {kMagic, seq_++, block_, kChannels};
            const auto* h = reinterpret_cast<const unsigned char*>(hdr);
            tx_.insert(tx_.end() - std::ptrdiff_t(block_ * kFrameBytes), h, h + 16);
            ready_ += 16 + block_ * kFrameBytes;
            collected_ = 0;
        }
        if (ready_) {
            const long n = send(tx_.data(), ready_);
            if (n == 0) return false;
            if (n > 0) {
                tx_.erase(tx_.begin(), tx_.begin() + n);
                ready_ -= std::size_t(n);
            }
        }
        if (tick_++ % block_ == 0 && !receive(recv)) return false;

        // Start once two blocks are queued, so a late reply is not a gap.
        if (!playing_ && q_.size() >= 2 * std::size_t(block_)) playing_ = true;
        if (playing_ && q_.empty()) playing_ = false;
        if (playing_) {
            last_ = q_.front();
            q_.pop_front();
        }
        std::memcpy(in, last_.data(), kFrameBytes);
        return true;
    }

    std::uint64_t frames_sent() const { return std::uint64_t(seq_) * block_; }
    std::uint64_t frames_received() const { return received_; }

private:
    static constexpr std::size_t kFrameBytes = kChannels * sizeof(float);

    template <class Recv>
    bool receive(Recv&& recv) {
        unsigned char chunk[4096];
        for (int reads = 0; reads < 64; ++reads) {  // until it would block
            const long n = recv(chunk, sizeof(chunk));
            if (n == 0) return false;
            if (n < 0) break;
            rx_.insert(rx_.end(), chunk, chunk + n);
        }
        std::size_t used = 0;
        while (rx_.size() - used >= 16) {
            std::uint32_t hdr[4];
            std::memcpy(hdr, rx_.data() + used, 16);
            if (hdr[0] != kMagic || hdr[2] < 1 || hdr[2] > kMaxBlock || hdr[3] != kChannels)
                return false;
            const std::size_t size = 16 + hdr[2] * kFrameBytes;
            if (rx_.size() - used < size) break;
            for (std::uint32_t i = 0; i < hdr[2]; ++i) {
                Frame f;
                std::memcpy(f.data(), rx_.data() + used + 16 + i * kFrameBytes, kFrameBytes);
                q_.push_back(f);
                ++received_;
            }
            used += size;
        }
        rx_.erase(rx_.begin(), rx_.begin() + std::ptrdiff_t(used));
        while (q_.size() > 8 * std::size_t(block_) + 8) q_.pop_front();  // bound the delay
        return true;
    }

    unsigned block_, collected_ = 0;
    std::uint32_t seq_ = 0;
    std::uint64_t tick_ = 0, received_ = 0;
    std::size_t ready_ = 0;  // bytes of tx_ that are complete packets
    std::vector<unsigned char> tx_, rx_;
    std::deque<Frame> q_;
    Frame last_{};
    bool playing_ = false;
};

} // namespace x32::dsp
