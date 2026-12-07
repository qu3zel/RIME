#pragma once

#include "types.h"

namespace rime {

// Zero-dependency Windows WASAPI loopback 1024-point Radix-2 FFT spectrum & musical beat analyzer.
// Spawns a low-priority capture thread ONLY while enabled; 0% CPU and zero threads when disabled.
class AudioReactor {
public:
    AudioReactor() noexcept = default;
    ~AudioReactor() noexcept { Shutdown(); }

    AudioReactor(const AudioReactor&) = delete;
    AudioReactor& operator=(const AudioReactor&) = delete;

    void SetEnabled(bool enabled) noexcept;
    bool IsEnabled() const noexcept { return enabled_; }
    void Shutdown() noexcept;

    // Copies the latest 28-band spectrum + bass/mid/treble/beat snapshot (thread-safe, zero alloc).
    void CopyAudioFrame(AudioFrameData* outFrame) const noexcept;

private:
    static DWORD WINAPI ThreadProc(LPVOID param) noexcept;
    void CaptureLoop() noexcept;

    bool enabled_ = false;
    UniqueHandle stopEvent_;
    UniqueHandle threadHandle_;

    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    AudioFrameData latestFrame_{};
};

}  // namespace rime
