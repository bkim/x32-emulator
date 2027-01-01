#pragma once

#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

namespace x32::dsp {

// Writes the statistics file on its own thread, so that a slow disk cannot hold up the audio.
// Only the newest text matters: one that is still waiting is replaced by the next.
class StatsWriter {
public:
    explicit StatsWriter(std::string path)
        : path_(std::move(path)), tmp_(path_ + ".tmp"), thread_([this] { run(); }) {}
    ~StatsWriter() { stop(); }
    StatsWriter(const StatsWriter&) = delete;
    StatsWriter& operator=(const StatsWriter&) = delete;

    // Never waits. Skips this text in the rare case that the writer is just taking the last one.
    void submit(std::string_view text) {
        {
            std::unique_lock<std::mutex> lk(mu_, std::try_to_lock);
            if (!lk) return;
            pending_.assign(text);
            has_pending_ = true;
        }
        cv_.notify_one();
    }

    // Writes this text, waits until it is written and ends the thread.
    void finish(std::string_view text) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            pending_.assign(text);
            has_pending_ = true;
        }
        stop();
    }

private:
    void stop() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
        }
        cv_.notify_one();
        if (thread_.joinable()) thread_.join();
    }

    void run() {
        std::string text;
        std::unique_lock<std::mutex> lk(mu_);
        for (;;) {
            cv_.wait(lk, [this] { return has_pending_ || stop_; });
            if (!has_pending_) return;
            text.swap(pending_);
            has_pending_ = false;
            lk.unlock();
            write(text);
            lk.lock();
        }
    }

    // Written beside the file and then renamed, so readers never see half of it.
    void write(const std::string& text) {
        std::FILE* f = std::fopen(tmp_.c_str(), "w");
        if (!f) return;
        const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
        if (std::fclose(f) != 0 || !ok) return;
        std::error_code ec;
        std::filesystem::rename(tmp_, path_, ec);  // also replaces the old file on Windows
    }

    const std::string path_;
    const std::string tmp_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::string pending_;
    bool has_pending_ = false;
    bool stop_ = false;
    std::thread thread_;  // last, so that everything it uses exists before it starts
};

}  // namespace x32::dsp
