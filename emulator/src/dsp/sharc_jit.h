#pragma once

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "dsp/sharc_core.h"

namespace x32::dsp {

// Builds and loads a cached native .dylib for all reachable instructions in
// `core`, setting `core.jit_run`. Safe to call multiple times; unchanged code
// hashes hit the in-memory and /tmp/x32_jit_cache dylib cache in microseconds.
bool jit_compile(SharcCore& core);

// One compile, working on its own copy of the program memory so that it can run while the core
// carries on.
struct JitBuild {
    explicit JitBuild(const SharcCore& core);

    // Input
    std::vector<std::uint64_t> pm; // stale where pm_page_valid is 0; see load_word
    std::vector<std::uint8_t> pm_page_valid;
    std::vector<std::uint32_t> dm;
    std::vector<std::uint8_t> is_code;
    std::vector<std::uint32_t> seeds; // where to start looking for code
    bool fill_gaps = false;

    // Output
    SharcCore::JitRunFn run = nullptr;
    bool no_compiler = false;
    bool has_t13a = false;
    std::vector<std::uint8_t> in_cfg;
    std::vector<std::uint8_t> is_leader;

    bool build();
    // Hands the result to the core. Returns false if the compiled code has changed since.
    bool install(SharcCore& core);

private:
    void load_word(std::uint32_t a);
};

// A JitBuild running on its own thread.
struct JitJob {
    explicit JitJob(const SharcCore& core);
    ~JitJob();
    JitJob(const JitJob&) = delete;
    JitJob& operator=(const JitJob&) = delete;

    JitBuild build;
    bool ok = false;
    std::atomic<bool> done{false}; // `build` and `ok` belong to the job's thread until this is set

private:
    std::thread thread_;
};

} // namespace x32::dsp
