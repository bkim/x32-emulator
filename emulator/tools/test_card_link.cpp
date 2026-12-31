// Unit tests for the DSP server's side of the card bridge link.
#include "../src/dsp/card_link.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

static int failures = 0;
#define CHECK(cond)                                                   \
    do {                                                              \
        if (!(cond)) {                                                \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                               \
        }                                                             \
    } while (0)

using x32::dsp::CardLink;
using Bytes = std::vector<unsigned char>;

// A reply packet whose frame i carries `first + i` on every channel.
static Bytes reply(unsigned frames, float first) {
    const std::uint32_t hdr[4] = {0x32445243u, 0, frames, 32};
    Bytes b(16 + frames * 128);
    std::memcpy(b.data(), hdr, 16);
    for (unsigned i = 0; i < frames; ++i)
        for (unsigned c = 0; c < 32; ++c) {
            const float v = first + float(i);
            std::memcpy(&b[16 + (i * 32 + c) * 4], &v, 4);
        }
    return b;
}

struct Wire {
    Bytes sent, incoming;
    std::size_t send_limit = 1 << 20, recv_limit = 1 << 20;
    int sends = 0, recvs = 0;
    long send(const unsigned char* p, std::size_t n) {
        ++sends;
        n = std::min(n, send_limit);
        sent.insert(sent.end(), p, p + n);
        return long(n);
    }
    long recv(unsigned char* p, std::size_t n) {
        ++recvs;
        n = std::min({n, recv_limit, incoming.size()});
        if (!n) return -1;  // would block
        std::memcpy(p, incoming.data(), n);
        incoming.erase(incoming.begin(), incoming.begin() + long(n));
        return long(n);
    }
};

static bool tick(CardLink& link, Wire& w, float out_value, float* in) {
    float out[32];
    for (float& v : out) v = out_value;
    return link.tick(
        out, in, [&](const unsigned char* p, std::size_t n) { return w.send(p, n); },
        [&](unsigned char* p, std::size_t n) { return w.recv(p, n); });
}

int main() {
    float in[32] = {};
    {  // one packet per block, not per sample
        CardLink link(4);
        Wire w;
        for (int i = 0; i < 8; ++i) CHECK(tick(link, w, float(i), in));
        CHECK(w.sends == 2);
        CHECK(w.sent.size() == 2 * (16 + 4 * 128));
        std::uint32_t hdr[4];
        std::memcpy(hdr, &w.sent[16 + 4 * 128], 16);
        CHECK(hdr[0] == 0x32445243u && hdr[1] == 1 && hdr[2] == 4 && hdr[3] == 32);
        float v;
        std::memcpy(&v, &w.sent[16 + 3 * 128], 4);
        CHECK(v == 3.0f);
    }
    {  // input waits for two blocks, then plays every frame once, in order,
       // even when the socket hands it over in pieces
        CardLink link(4);
        Wire w;
        w.recv_limit = 100;
        w.incoming = reply(4, 1);
        const Bytes b = reply(4, 5);
        w.incoming.insert(w.incoming.end(), b.begin(), b.end());
        std::vector<float> got;
        for (int i = 0; i < 40; ++i) {
            CHECK(tick(link, w, 0, in));
            if (in[0] != 0 && (got.empty() || in[0] != got.back())) got.push_back(in[0]);
        }
        CHECK((got == std::vector<float>{1, 2, 3, 4, 5, 6, 7, 8}));
        CHECK(in[31] == 8.0f);  // holds the last frame when nothing arrives
    }
    {  // a packet split across two arrivals is put back together
        CardLink link(1);
        Wire w;
        const Bytes b = reply(2, 7);
        w.incoming.assign(b.begin(), b.begin() + 100);
        CHECK(tick(link, w, 0, in));
        w.incoming.assign(b.begin() + 100, b.end());
        CHECK(tick(link, w, 0, in));
        CHECK(in[0] == 7.0f);
    }
    {  // a partial send is finished later, not lost
        CardLink link(1);
        Wire w;
        w.send_limit = 50;
        for (int i = 0; i < 12; ++i) CHECK(tick(link, w, 2.0f, in));
        CHECK(w.sent.size() >= 2 * 144);
        std::uint32_t second[4];
        std::memcpy(second, &w.sent[144], 16);
        CHECK(second[0] == 0x32445243u);
    }
    {  // a closed connection or a bad packet ends the link
        CardLink link(1);
        Wire w;
        float out[32] = {};
        CHECK(!link.tick(
            out, in, [&](const unsigned char* p, std::size_t n) { return w.send(p, n); },
            [](unsigned char*, std::size_t) { return 0L; }));
        CardLink link2(1);
        Wire bad;
        bad.incoming.assign(144, 0x55);
        CHECK(!tick(link2, bad, 0, in));
    }
    if (!failures) std::printf("all card link tests passed\n");
    return failures ? 1 : 0;
}
