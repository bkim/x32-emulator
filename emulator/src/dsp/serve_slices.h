// Run a stretch of audio in short slices, serving host requests between them,
// so a blocking DSP read from QEMU does not wait for the whole stretch.
#pragma once

#include <algorithm>

namespace x32::dsp {

// run(n) advances n sample frames; serve() handles pending requests and returns
// false once the host has gone, which ends the run early.
template <class Run, class Serve>
bool run_in_slices(unsigned frames, unsigned slice, Run&& run, Serve&& serve) {
    while (frames > 0) {
        const unsigned n = std::min(frames, slice);
        run(n);
        frames -= n;
        if (!serve()) return false;
    }
    return true;
}

} // namespace x32::dsp
