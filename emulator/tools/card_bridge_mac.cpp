// Feed a multichannel macOS input device (e.g. BlackHole 16ch) into the
// emulator's 32-channel expansion card (x32emu dsp-server --card-bridge).
//
//   card_bridge_mac --connect HOST:PORT [--device NAME] [--tones] [--prefill FRAMES]
//
// The server sends packets of one or more sample frames (dsp-server
// --card-block) and we answer each with as many, so the emulator sets the pace. --tones replaces the device with test signals.
#include "card_bridge_core.h"

#include <CoreAudio/CoreAudio.h>
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <sched.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t kMagic = 0x32445243u;  // 'CRD2'

struct Header {
    std::uint32_t magic, seq, frames, channels;
};
constexpr std::uint32_t kMaxBlock = 1024;

// Input buffer: --prefill frames are collected before playback starts, and at
// most four times that is held. It delays audio on the way into the console
// only. 2048 is ~43 ms; the server takes audio in bursts.
std::unique_ptr<cardbridge::FrameRing> ring;
std::atomic<std::uint64_t> captured{0};  // frames delivered by the device

template <class T>
bool get_prop(AudioObjectID obj, AudioObjectPropertySelector sel, T& out,
              AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    AudioObjectPropertyAddress addr{sel, scope, kAudioObjectPropertyElementMain};
    UInt32 size = sizeof(T);
    return AudioObjectGetPropertyData(obj, &addr, 0, nullptr, &size, &out) == noErr;
}

int input_channels(AudioDeviceID dev) {
    AudioObjectPropertyAddress addr{kAudioDevicePropertyStreamConfiguration,
                                    kAudioObjectPropertyScopeInput,
                                    kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(dev, &addr, 0, nullptr, &size) != noErr) return 0;
    std::vector<char> raw(size);
    auto* list = reinterpret_cast<AudioBufferList*>(raw.data());
    if (AudioObjectGetPropertyData(dev, &addr, 0, nullptr, &size, list) != noErr) return 0;
    int n = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i) n += list->mBuffers[i].mNumberChannels;
    return n;
}

std::string device_name(AudioDeviceID dev) {
    CFStringRef cf = nullptr;
    if (!get_prop(dev, kAudioObjectPropertyName, cf) || !cf) return "";
    char buf[256] = {};
    CFStringGetCString(cf, buf, sizeof(buf), kCFStringEncodingUTF8);
    CFRelease(cf);
    return buf;
}

AudioDeviceID find_input(const std::string& name) {
    AudioObjectPropertyAddress addr{kAudioHardwarePropertyDevices,
                                    kAudioObjectPropertyScopeGlobal,
                                    kAudioObjectPropertyElementMain};
    UInt32 size = 0;
    AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &addr, 0, nullptr, &size);
    std::vector<AudioDeviceID> ids(size / sizeof(AudioDeviceID));
    AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, nullptr, &size, ids.data());
    for (AudioDeviceID id : ids)
        if (device_name(id) == name && input_channels(id) > 0) return id;
    return kAudioObjectUnknown;
}

OSStatus capture(AudioObjectID, const AudioTimeStamp*, const AudioBufferList* in,
                 const AudioTimeStamp*, AudioBufferList*, const AudioTimeStamp*, void*) {
    if (!in || in->mNumberBuffers == 0 || in->mBuffers[0].mNumberChannels == 0) return noErr;
    const UInt32 frames =
        in->mBuffers[0].mDataByteSize / (sizeof(float) * in->mBuffers[0].mNumberChannels);
    static std::vector<float> merged;
    merged.assign(std::size_t(frames) * cardbridge::kChannels, 0.0f);
    int base = 0;  // a device may split its channels over several streams
    for (UInt32 b = 0; b < in->mNumberBuffers; ++b) {
        const int n = in->mBuffers[b].mNumberChannels;
        const float* src = static_cast<const float*>(in->mBuffers[b].mData);
        for (UInt32 i = 0; i < frames; ++i)
            for (int c = 0; c < n && base + c < cardbridge::kChannels; ++c)
                merged[i * cardbridge::kChannels + base + c] = src[i * n + c];
        base += n;
    }
    ring->push(merged.data(), frames, cardbridge::kChannels);
    captured += frames;
    return noErr;
}

bool start_capture(const std::string& name) {
    const AudioDeviceID dev = find_input(name);
    if (dev == kAudioObjectUnknown) {
        std::fprintf(stderr, "card-bridge: no input device named '%s'\n", name.c_str());
        return false;
    }
    Float64 rate = 0;
    get_prop(dev, kAudioDevicePropertyNominalSampleRate, rate);
    if (rate != 48000.0) {
        std::fprintf(stderr, "card-bridge: '%s' runs at %.0f Hz; set it to 48000 Hz\n",
                     name.c_str(), rate);
        return false;
    }
    AudioDeviceIOProcID proc = nullptr;
    if (AudioDeviceCreateIOProcID(dev, capture, nullptr, &proc) != noErr ||
        AudioDeviceStart(dev, proc) != noErr) {
        std::fprintf(stderr, "card-bridge: could not start '%s'\n", name.c_str());
        return false;
    }
    std::fprintf(stderr, "card-bridge: capturing %d channels from '%s'\n",
                 input_channels(dev), name.c_str());
    return true;
}

int connect_to(const std::string& host, int port) {
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(static_cast<uint16_t>(port));
    if (inet_pton(AF_INET, host.c_str(), &sa.sin_addr) != 1) return -1;
    for (int attempt = 0; attempt < 100; ++attempt) {
        const int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0) {
            const int one = 1;
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            return fd;
        }
        close(fd);
        usleep(100000);
    }
    return -1;
}

bool read_all(int fd, void* p, std::size_t n) {
    auto* b = static_cast<char*>(p);
    while (n) {
        const ssize_t got = recv(fd, b, n, 0);
        if (got <= 0) return false;
        b += got;
        n -= static_cast<std::size_t>(got);
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    std::string target, device = "BlackHole 16ch";
    bool tones = false;
    long prefill = 2048;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--connect" && i + 1 < argc) target = argv[++i];
        else if (a == "--device" && i + 1 < argc) device = argv[++i];
        else if (a == "--tones") tones = true;
        else if (a == "--prefill" && i + 1 < argc) {
            char* end = nullptr;
            prefill = std::strtol(argv[++i], &end, 10);
            if (*end || prefill < 64 || prefill > 65536) {
                std::fprintf(stderr, "card-bridge: --prefill must be 64-65536 frames\n");
                return 2;
            }
        }
        else {
            std::fprintf(stderr, "usage: %s --connect HOST:PORT [--device NAME] [--tones] [--prefill FRAMES]\n", argv[0]);
            return 2;
        }
    }
    const auto colon = target.rfind(':');
    if (colon == std::string::npos) {
        std::fprintf(stderr, "card-bridge: --connect HOST:PORT is required\n");
        return 2;
    }
    ring = std::make_unique<cardbridge::FrameRing>(prefill, 4 * prefill);
    std::signal(SIGPIPE, SIG_IGN);
    if (!tones && !start_capture(device)) return 1;
    const int fd = connect_to(target.substr(0, colon), std::atoi(target.c_str() + colon + 1));
    if (fd < 0) {
        std::fprintf(stderr, "card-bridge: cannot connect to %s\n", target.c_str());
        return 1;
    }

    // This loop carries the audio, so ordinary work must not hold it up. A QoS class would have
    // no effect in a background process.
    sched_param sp{};
    sp.sched_priority = sched_get_priority_max(SCHED_RR);
    if (pthread_setschedparam(pthread_self(), SCHED_RR, &sp) != 0)
        std::fprintf(stderr, "card-bridge: could not raise the thread priority\n");

    Header head{};
    std::vector<float> from_console;
    std::vector<char> reply;
    std::uint64_t n = 0, logged = 0;
    std::uint32_t seq = 0;
    while (read_all(fd, &head, sizeof(head))) {
        if (head.magic != kMagic || head.channels != cardbridge::kChannels ||
            head.frames < 1 || head.frames > kMaxBlock) {
            std::fprintf(stderr, "card-bridge: bad packet from server\n");
            return 1;
        }
        from_console.resize(std::size_t(head.frames) * cardbridge::kChannels);
        const std::size_t bytes = from_console.size() * sizeof(float);
        if (!read_all(fd, from_console.data(), bytes)) break;

        const Header out{kMagic, seq++, head.frames, cardbridge::kChannels};
        reply.resize(sizeof(out) + bytes);
        std::memcpy(reply.data(), &out, sizeof(out));
        for (std::uint32_t i = 0; i < head.frames; ++i, ++n) {
            float samples[cardbridge::kChannels] = {};
            if (tones) {
                // 1 kHz on channels 1-16; channel k (from 0) peaks at -(6 + 3k) dBFS.
                const double s = std::sin(2.0 * M_PI * double(n % 48) / 48.0);
                for (int k = 0; k < 16; ++k)
                    samples[k] = float(s * std::pow(10.0, -(6.0 + 3.0 * k) / 20.0));
            } else {
                ring->pop(samples);
            }
            std::memcpy(reply.data() + sizeof(out) + i * sizeof(samples), samples, sizeof(samples));
        }
        if (!tones && n / 480000 != logged) {  // every 10 s of emulator audio
            logged = n / 480000;
            std::fprintf(stderr, "card-bridge: %llu s, %llu dropped, %llu underruns\n",
                         static_cast<unsigned long long>(n / 48000),
                         static_cast<unsigned long long>(ring->drops()),
                         static_cast<unsigned long long>(ring->underruns()));
        }
        if (send(fd, reply.data(), reply.size(), 0) != static_cast<ssize_t>(reply.size())) break;
    }
    std::fprintf(stderr, "card-bridge: done (%llu frames, %llu captured, %llu dropped, %llu underruns)\n",
                 static_cast<unsigned long long>(n),
                 static_cast<unsigned long long>(captured.load()),
                 static_cast<unsigned long long>(ring->drops()),
                 static_cast<unsigned long long>(ring->underruns()));
    close(fd);
    return 0;
}
