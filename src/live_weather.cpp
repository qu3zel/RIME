#include "live_weather.h"

#include <winhttp.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

namespace rime {

namespace {

bool HttpGetUtf8(
    const wchar_t* host,
    const wchar_t* path,
    char* outBuf,
    size_t outBufSize,
    SRWLOCK* sessionLock,
    void** activeSessionSlot,
    HANDLE stopEvent) noexcept {
    if (!outBuf || outBufSize < 2) {
        return false;
    }
    outBuf[0] = '\0';
    if (stopEvent && WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) {
        return false;
    }

    HINTERNET hSession = WinHttpOpen(
        L"RimeDesktopWeather/1.1",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        return false;
    }

    if (sessionLock && activeSessionSlot) {
        AcquireSRWLockExclusive(sessionLock);
        if (stopEvent && WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) {
            ReleaseSRWLockExclusive(sessionLock);
            WinHttpCloseHandle(hSession);
            return false;
        }
        *activeSessionSlot = hSession;
        ReleaseSRWLockExclusive(sessionLock);
    }

    WinHttpSetTimeouts(hSession, 5000, 6000, 6000, 8000);

    HINTERNET hConnect = WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = nullptr;
    bool ok = false;

    if (hConnect) {
        hRequest = WinHttpOpenRequest(
            hConnect,
            L"GET",
            path,
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE);
    }

    if (hRequest &&
        WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        if (WinHttpQueryHeaders(
                hRequest,
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX,
                &statusCode,
                &statusSize,
                WINHTTP_NO_HEADER_INDEX) &&
            statusCode >= 200 && statusCode < 300) {
            size_t totalRead = 0;
            while (totalRead + 1 < outBufSize) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) {
                    break;
                }
                const DWORD toRead = static_cast<DWORD>(std::min<size_t>(avail, outBufSize - 1 - totalRead));
                DWORD actuallyRead = 0;
                if (!WinHttpReadData(hRequest, outBuf + totalRead, toRead, &actuallyRead) || actuallyRead == 0) {
                    break;
                }
                totalRead += actuallyRead;
            }
            outBuf[totalRead] = '\0';
            ok = (totalRead > 2);
        }
    }

    if (hRequest) {
        WinHttpCloseHandle(hRequest);
    }
    if (hConnect) {
        WinHttpCloseHandle(hConnect);
    }

    HINTERNET toClose = hSession;
    if (sessionLock && activeSessionSlot) {
        AcquireSRWLockExclusive(sessionLock);
        if (*activeSessionSlot == hSession) {
            *activeSessionSlot = nullptr;
        } else {
            // Shutdown() already took ownership and closed hSession to abort the blocking call.
            toClose = nullptr;
        }
        ReleaseSRWLockExclusive(sessionLock);
    }
    if (toClose) {
        WinHttpCloseHandle(toClose);
    }
    return ok;
}

const char* FindJsonValueStart(const char* json, const char* key) noexcept {
    char pattern[64]{};
    std::snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char* p = std::strstr(json, pattern);
    if (!p) {
        return nullptr;
    }
    p += std::strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    if (*p != ':') {
        return nullptr;
    }
    ++p;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    return p;
}

bool ExtractJsonDouble(const char* json, const char* key, double* outVal) noexcept {
    const char* p = FindJsonValueStart(json, key);
    if (!p || !outVal) {
        return false;
    }
    if (*p == '"') {
        ++p;
    }
    char* endPtr = nullptr;
    const double val = std::strtod(p, &endPtr);
    if (endPtr == p) {
        return false;
    }
    *outVal = val;
    return true;
}

bool ExtractJsonString(const char* json, const char* key, char* outStr, size_t outSize) noexcept {
    const char* p = FindJsonValueStart(json, key);
    if (!p || *p != '"' || !outStr || outSize < 2) {
        return false;
    }
    ++p;
    size_t i = 0;
    while (*p != '\0' && *p != '"' && i + 1 < outSize) {
        if (*p == '\\' && *(p + 1) != '\0') {
            ++p;
        }
        outStr[i++] = *p++;
    }
    outStr[i] = '\0';
    return i > 0;
}

void UrlEncodeAsciiQuery(const wchar_t* src, wchar_t* dst, size_t dstCount) noexcept {
    if (!dst || dstCount < 2) {
        return;
    }
    char utf8[192]{};
    WideCharToMultiByte(CP_UTF8, 0, src, -1, utf8, static_cast<int>(sizeof(utf8)), nullptr, nullptr);
    size_t out = 0;
    for (size_t i = 0; utf8[i] != '\0' && out + 4 < dstCount; ++i) {
        const unsigned char c = static_cast<unsigned char>(utf8[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            dst[out++] = static_cast<wchar_t>(c);
        } else {
            static constexpr wchar_t kHex[] = L"0123456789ABCDEF";
            dst[out++] = L'%';
            dst[out++] = kHex[(c >> 4) & 0x0Fu];
            dst[out++] = kHex[c & 0x0Fu];
        }
    }
    dst[out] = L'\0';
}

const wchar_t* DescribeWmoCode(int code) noexcept {
    if (code >= 95) return L"Thunderstorm";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return L"Snow";
    if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return L"Rain";
    if (code >= 51 && code <= 57) return L"Drizzle";
    if (code == 45 || code == 48) return L"Fog";
    if (code >= 1 && code <= 3) return L"Cloudy";
    return L"Clear";
}

}  // namespace

void LiveWeatherClient::SetEnabled(bool enabled, const wchar_t* optionalCity) noexcept {
    wchar_t newCity[64]{};
    if (optionalCity && optionalCity[0] != L'\0') {
        wcsncpy_s(newCity, optionalCity, _TRUNCATE);
    }

    if (!enabled) {
        if (enabled_) {
            Shutdown();
        }
        AcquireSRWLockExclusive(&lock_);
        wcsncpy_s(configuredCity_, newCity, _TRUNCATE);
        ReleaseSRWLockExclusive(&lock_);
        return;
    }

    // If the worker is already running and the user cycled cities in the UI,
    // update the city atomically and wake the worker with ZERO UI thread blocking!
    if (enabled_ && threadHandle_ && wakeupEvent_) {
        HINTERNET abortSession = nullptr;
        bool changed = false;
        AcquireSRWLockExclusive(&lock_);
        if (std::wcscmp(newCity, configuredCity_) != 0) {
            wcsncpy_s(configuredCity_, newCity, _TRUNCATE);
            ++cityGeneration_;
            hasPendingUpdate_ = false;
            wcsncpy_s(statusText_, L"Live: Syncing weather...", _TRUNCATE);
            abortSession = static_cast<HINTERNET>(activeHttpSession_);
            activeHttpSession_ = nullptr;
            changed = true;
        }
        ReleaseSRWLockExclusive(&lock_);

        if (changed) {
            if (abortSession) {
                WinHttpCloseHandle(abortSession);
            }
            SetEvent(wakeupEvent_.Get());
        }
        return;
    }

    Shutdown();
    AcquireSRWLockExclusive(&lock_);
    wcsncpy_s(configuredCity_, newCity, _TRUNCATE);
    ++cityGeneration_;
    wcsncpy_s(statusText_, L"Live: Syncing weather...", _TRUNCATE);
    ReleaseSRWLockExclusive(&lock_);

    stopEvent_.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    wakeupEvent_.Reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!stopEvent_ || !wakeupEvent_) {
        stopEvent_.Reset();
        wakeupEvent_.Reset();
        SetStatusText(L"");
        return;
    }

    HANDLE hThread = CreateThread(nullptr, 0, &LiveWeatherClient::ThreadProc, this, 0, nullptr);
    if (!hThread) {
        stopEvent_.Reset();
        wakeupEvent_.Reset();
        SetStatusText(L"");
        return;
    }

    SetThreadPriority(hThread, THREAD_PRIORITY_BELOW_NORMAL);
    threadHandle_.Reset(hThread);
    enabled_ = true;
}

void LiveWeatherClient::Shutdown() noexcept {
    if (stopEvent_) {
        SetEvent(stopEvent_.Get());
    }
    // Abort any in-flight blocking WinHTTP call immediately so thread join never stalls on exit.
    HINTERNET abortSession = nullptr;
    AcquireSRWLockExclusive(&lock_);
    abortSession = static_cast<HINTERNET>(activeHttpSession_);
    activeHttpSession_ = nullptr;
    ReleaseSRWLockExclusive(&lock_);
    if (abortSession) {
        WinHttpCloseHandle(abortSession);
    }

    if (threadHandle_) {
        WaitForSingleObject(threadHandle_.Get(), 5000);
        threadHandle_.Reset();
    }
    stopEvent_.Reset();
    wakeupEvent_.Reset();
    enabled_ = false;

    AcquireSRWLockExclusive(&lock_);
    hasPendingUpdate_ = false;
    statusText_[0] = L'\0';
    ReleaseSRWLockExclusive(&lock_);
}

void LiveWeatherClient::SetStatusText(const wchar_t* text) noexcept {
    AcquireSRWLockExclusive(&lock_);
    wcsncpy_s(statusText_, text ? text : L"", _TRUNCATE);
    ReleaseSRWLockExclusive(&lock_);
}

void LiveWeatherClient::CopyStatusText(wchar_t* dst, size_t dstCount) const noexcept {
    if (!dst || dstCount == 0) {
        return;
    }
    AcquireSRWLockShared(&lock_);
    wcsncpy_s(dst, dstCount, statusText_, _TRUNCATE);
    ReleaseSRWLockShared(&lock_);
}

bool LiveWeatherClient::ConsumePendingSnapshot(LiveWeatherSnapshot* outSnap) noexcept {
    if (!outSnap) {
        return false;
    }
    bool ready = false;
    AcquireSRWLockExclusive(&lock_);
    if (hasPendingUpdate_) {
        *outSnap = latestSnap_;
        hasPendingUpdate_ = false;
        ready = true;
    }
    ReleaseSRWLockExclusive(&lock_);
    return ready;
}

DWORD WINAPI LiveWeatherClient::ThreadProc(LPVOID param) noexcept {
    if (auto* self = static_cast<LiveWeatherClient*>(param)) {
        self->WorkerLoop();
    }
    return 0;
}

bool LiveWeatherClient::FetchAndBuildSnapshot(LiveWeatherSnapshot& outSnap) noexcept {
    double lat = 0.0;
    double lon = 0.0;
    char cityUtf8[64]{};
    char buf[4096]{};

    bool haveCoords = false;

    wchar_t cityQuery[64]{};
    AcquireSRWLockShared(&lock_);
    wcsncpy_s(cityQuery, configuredCity_, _TRUNCATE);
    ReleaseSRWLockShared(&lock_);

    // 1. Optional custom city geocoding via Open-Meteo Geocoding API
    if (cityQuery[0] != L'\0') {
        wchar_t encodedCity[192]{};
        UrlEncodeAsciiQuery(cityQuery, encodedCity, std::size(encodedCity));
        wchar_t geoPath[320]{};
        swprintf_s(geoPath, L"/v1/search?name=%s&count=1&format=json", encodedCity);
        if (HttpGetUtf8(L"geocoding-api.open-meteo.com", geoPath, buf, sizeof(buf), &lock_, &activeHttpSession_, stopEvent_.Get())) {
            if (ExtractJsonDouble(buf, "latitude", &lat) && ExtractJsonDouble(buf, "longitude", &lon)) {
                ExtractJsonString(buf, "name", cityUtf8, sizeof(cityUtf8));
                haveCoords = true;
            }
        }
    }

    // 2. Automatic IP geolocation fallback (HTTPS, no API key)
    if (!haveCoords) {
        if (HttpGetUtf8(L"get.geojs.io", L"/v1/ip/geo.json", buf, sizeof(buf), &lock_, &activeHttpSession_, stopEvent_.Get())) {
            if (ExtractJsonDouble(buf, "latitude", &lat) && ExtractJsonDouble(buf, "longitude", &lon)) {
                ExtractJsonString(buf, "city", cityUtf8, sizeof(cityUtf8));
                haveCoords = true;
            }
        }
    }

    if (!haveCoords) {
        return false;
    }

    if (cityUtf8[0] == '\0') {
        strncpy_s(cityUtf8, "Local", _TRUNCATE);
    }

    // 3. Fetch real-time current weather from Open-Meteo (HTTPS, zero API key)
    wchar_t wxPath[320]{};
    swprintf_s(
        wxPath,
        L"/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code,wind_speed_10m,wind_direction_10m,precipitation,snowfall",
        lat,
        lon);

    if (!HttpGetUtf8(L"api.open-meteo.com", wxPath, buf, sizeof(buf), &lock_, &activeHttpSession_, stopEvent_.Get())) {
        return false;
    }

    // Narrow to the "current":{...} object so we don't accidentally match "current_units".
    const char* currentObj = std::strstr(buf, "\"current\"");
    if (!currentObj) {
        return false;
    }
    const char* brace = std::strchr(currentObj, '{');
    if (!brace) {
        return false;
    }

    double tempC = 0.0;
    double wmoDouble = 0.0;
    double windKmh = 8.0;
    double windDeg = 270.0;
    double precipMm = 0.0;
    double snowCm = 0.0;

    ExtractJsonDouble(brace, "temperature_2m", &tempC);
    ExtractJsonDouble(brace, "weather_code", &wmoDouble);
    ExtractJsonDouble(brace, "wind_speed_10m", &windKmh);
    ExtractJsonDouble(brace, "wind_direction_10m", &windDeg);
    ExtractJsonDouble(brace, "precipitation", &precipMm);
    ExtractJsonDouble(brace, "snowfall", &snowCm);

    const int wmo = static_cast<int>(std::lround(wmoDouble));

    // Convert meteorological wind direction + km/h speed into horizontal Rime wind [-0.95..+0.95]
    const float windRad = static_cast<float>(windDeg) * (3.14159265f / 180.0f);
    const float windStrength = std::clamp(static_cast<float>(windKmh) / 42.0f, 0.08f, 0.95f);
    float horizSign = -std::sin(windRad);
    if (std::abs(horizSign) < 0.22f) {
        horizSign = (horizSign >= 0.0f) ? 0.22f : -0.22f;
    }
    const float mappedWind = std::clamp(horizSign * windStrength, -0.95f, 0.95f);
    const float mappedGust = std::clamp(static_cast<float>(windKmh) / 52.0f, 0.12f, 0.92f);

    outSnap = LiveWeatherSnapshot{};
    outSnap.valid = true;
    outSnap.temperatureC = static_cast<float>(tempC);
    outSnap.wmoCode = wmo;
    outSnap.windDirection = mappedWind;
    outSnap.gustiness = mappedGust;

    MultiByteToWideChar(CP_UTF8, 0, cityUtf8, -1, outSnap.city, static_cast<int>(std::size(outSnap.city)));
    outSnap.city[std::size(outSnap.city) - 1] = L'\0';

    // Map real-world WMO condition into Rime weather parameters
    if (wmo >= 95) {
        // Thunderstorm
        outSnap.kind = WeatherKind::Rain;
        outSnap.preset = PresetId::HeavyStorm;
        outSnap.particleCount = 1320;
        outSnap.fallSpeed = 1.90f;
        outSnap.stormLightning = true;
    } else if (snowCm > 0.05 || (wmo >= 71 && wmo <= 77) || wmo == 85 || wmo == 86) {
        // Real snowfall!
        outSnap.kind = WeatherKind::Snow;
        outSnap.stormLightning = false;
        if (windKmh >= 30.0 || wmo == 75 || wmo == 86) {
            outSnap.preset = PresetId::Blizzard;
            outSnap.particleCount = 1350;
            outSnap.fallSpeed = 1.65f;
        } else if (wmo == 73 || snowCm > 0.4) {
            outSnap.preset = PresetId::HeavySnow;
            outSnap.particleCount = 920;
            outSnap.fallSpeed = 1.05f;
        } else {
            outSnap.preset = PresetId::GentleSnow;
            outSnap.particleCount = 460;
            outSnap.fallSpeed = 0.78f;
        }
    } else if (precipMm > 0.05 || (wmo >= 51 && wmo <= 67) || (wmo >= 80 && wmo <= 82)) {
        // Real rain / drizzle!
        outSnap.kind = WeatherKind::Rain;
        outSnap.stormLightning = false;
        if (precipMm >= 2.5 || wmo == 65 || wmo == 82) {
            outSnap.preset = PresetId::HeavyStorm;
            outSnap.particleCount = 1180;
            outSnap.fallSpeed = 1.75f;
        } else {
            outSnap.preset = PresetId::LightRain;
            outSnap.particleCount = 560;
            outSnap.fallSpeed = 1.18f;
        }
    } else {
        // Clear / Cloudy / Fog: reflect real wind with subtle light ambient snow (below freezing) or gentle drift
        outSnap.kind = WeatherKind::Snow;
        outSnap.preset = PresetId::GentleSnow;
        outSnap.particleCount = (tempC <= 2.0) ? 380u : 220u;
        outSnap.fallSpeed = 0.68f;
        outSnap.stormLightning = false;
    }

    swprintf_s(
        outSnap.statusText,
        L"Live: %s · %.0f\x00B0C · %s",
        outSnap.city,
        static_cast<double>(outSnap.temperatureC),
        DescribeWmoCode(wmo));
    return true;
}

void LiveWeatherClient::WorkerLoop() noexcept {
    HANDLE waitHandles[2] = {stopEvent_.Get(), wakeupEvent_.Get()};
    while (stopEvent_ && WaitForSingleObject(stopEvent_.Get(), 0) != WAIT_OBJECT_0) {
        AcquireSRWLockShared(&lock_);
        const uint32_t startGen = cityGeneration_;
        ReleaseSRWLockShared(&lock_);

        LiveWeatherSnapshot snap{};
        DWORD waitMs = 15u * 60u * 1000u;  // 15-minute refresh on success

        const bool ok = FetchAndBuildSnapshot(snap);

        bool cityChangedMidFlight = false;
        AcquireSRWLockExclusive(&lock_);
        cityChangedMidFlight = (cityGeneration_ != startGen);
        if (!cityChangedMidFlight) {
            if (ok) {
                latestSnap_ = snap;
                hasPendingUpdate_ = true;
                wcsncpy_s(statusText_, snap.statusText, _TRUNCATE);
            } else {
                wcsncpy_s(statusText_, L"Live: Offline (retrying)", _TRUNCATE);
                waitMs = 60u * 1000u;  // Retry after 60 seconds if offline
            }
        }
        ReleaseSRWLockExclusive(&lock_);

        if (cityChangedMidFlight) {
            continue;
        }

        if (!stopEvent_ || !wakeupEvent_) {
            break;
        }
        const DWORD waitRes = WaitForMultipleObjects(2, waitHandles, FALSE, waitMs);
        if (waitRes == WAIT_OBJECT_0) {
            break;
        }
    }
}

}  // namespace rime
