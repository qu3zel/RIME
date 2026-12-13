#pragma once

#include "types.h"

namespace rime {

struct LiveWeatherSnapshot {
    bool valid = false;
    WeatherKind kind = WeatherKind::Snow;
    PresetId preset = PresetId::GentleSnow;
    uint32_t particleCount = 420;
    float fallSpeed = 0.85f;
    float windDirection = 0.12f;
    float gustiness = 0.25f;
    bool stormLightning = false;
    float temperatureC = 0.0f;
    int wmoCode = 0;
    wchar_t city[64]{};
    wchar_t statusText[128]{};
};

// Zero-dependency asynchronous Windows WinHTTP + Open-Meteo weather mirror.
// Makes zero network calls while disabled; refreshes every 15 minutes while enabled.
class LiveWeatherClient {
public:
    LiveWeatherClient() noexcept = default;
    ~LiveWeatherClient() noexcept { Shutdown(); }

    LiveWeatherClient(const LiveWeatherClient&) = delete;
    LiveWeatherClient& operator=(const LiveWeatherClient&) = delete;

    void SetEnabled(bool enabled, const wchar_t* optionalCity) noexcept;
    bool IsEnabled() const noexcept { return enabled_; }
    void Shutdown() noexcept;

    // Copies the latest status text (thread-safe).
    void CopyStatusText(wchar_t* dst, size_t dstCount) const noexcept;

    // Returns true once whenever a fresh live weather snapshot is ready to apply.
    bool ConsumePendingSnapshot(LiveWeatherSnapshot* outSnap) noexcept;

private:
    static DWORD WINAPI ThreadProc(LPVOID param) noexcept;
    void WorkerLoop() noexcept;
    bool FetchAndBuildSnapshot(LiveWeatherSnapshot& outSnap) noexcept;
    void SetStatusText(const wchar_t* text) noexcept;

    bool enabled_ = false;
    wchar_t configuredCity_[64]{};
    uint32_t cityGeneration_ = 0;

    UniqueHandle stopEvent_;
    UniqueHandle wakeupEvent_;
    UniqueHandle threadHandle_;

    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    void* activeHttpSession_ = nullptr;  // HINTERNET guarded by lock_ for instant Shutdown abort
    LiveWeatherSnapshot latestSnap_{};
    bool hasPendingUpdate_ = false;
    wchar_t statusText_[128]{};
};

}  // namespace rime
