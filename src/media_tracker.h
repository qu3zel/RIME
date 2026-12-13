#pragma once

#include "types.h"

#include <atomic>

namespace rime {

// Zero-dependency Windows System Media Transport Controls (SMTC) reader.
// Uses dynamically loaded combase.dll WinRT ABI (zero extra DLLs, zero C++/WinRT headers).
// Spawns a tiny background thread ONLY when enabled; 0% CPU and 0 threads when off or paused.
class MediaTracker {
public:
    MediaTracker() noexcept = default;
    ~MediaTracker() noexcept { Shutdown(); }

    MediaTracker(const MediaTracker&) = delete;
    MediaTracker& operator=(const MediaTracker&) = delete;

    void SetEnabled(bool enabled) noexcept;
    bool IsEnabled() const noexcept { return enabled_.load(std::memory_order_acquire); }
    void Shutdown() noexcept;

    // Copies the latest Now Playing metadata safely (lock-free read via SRWLOCK, zero heap alloc).
    void CopyNowPlaying(MediaNowPlaying* out) const noexcept;

private:
    static DWORD WINAPI ThreadEntry(LPVOID param) noexcept;
    void PollLoop() noexcept;

    std::atomic<bool> enabled_{false};
    UniqueHandle stopEvent_;
    UniqueHandle threadHandle_;

    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    MediaNowPlaying latest_{};
};

}  // namespace rime
