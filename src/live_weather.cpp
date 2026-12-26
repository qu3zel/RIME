#include "live_weather.h"

#include <winhttp.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <new>

namespace rime {

namespace {

bool HttpGetUtf8(
    const wchar_t* host,
    const wchar_t* path,
    char* outBuf,
    size_t outBufSize,
    HANDLE stopEvent) noexcept {
    if (!outBuf || outBufSize < 2) {
        return false;
    }
    outBuf[0] = '\0';
    if (stopEvent && WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) {
        return false;
    }

    HINTERNET hSession = WinHttpOpen(
        L"RimeDesktopWeather/1.4",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        hSession = WinHttpOpen(
            L"RimeDesktopWeather/1.4",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
        if (!hSession) {
            return false;
        }
    }

    WinHttpSetTimeouts(hSession, 3500, 4000, 4000, 5000);

    HINTERNET hConnect = (stopEvent && WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0)
                             ? nullptr
                             : WinHttpConnect(hSession, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = nullptr;
    bool ok = false;

    if (hConnect && (!stopEvent || WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0)) {
        hRequest = WinHttpOpenRequest(
            hConnect,
            L"GET",
            path,
            nullptr,
            WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE);
    }

    if (hRequest && (!stopEvent || WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0) &&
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
            while (totalRead + 1 < outBufSize &&
                   (!stopEvent || WaitForSingleObject(stopEvent, 0) != WAIT_OBJECT_0)) {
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
    WinHttpCloseHandle(hSession);
    return ok;
}

const char* FindJsonValueStart(const char* json, const char* key) noexcept {
    char pattern[64]{};
    std::snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const size_t patLen = std::strlen(pattern);
    const char* cursor = json;
    while (const char* p = std::strstr(cursor, pattern)) {
        const char* after = p + patLen;
        while (*after == ' ' || *after == '\t' || *after == '\r' || *after == '\n') {
            ++after;
        }
        if (*after == ':') {
            ++after;
            while (*after == ' ' || *after == '\t' || *after == '\r' || *after == '\n') {
                ++after;
            }
            return after;
        }
        cursor = p + patLen;
    }
    return nullptr;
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
    if (endPtr == p || !std::isfinite(val)) {
        return false;
    }
    *outVal = val;
    return true;
}

bool ParseHex4(const char* p, uint32_t* outVal) noexcept {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        const char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
        else return false;
    }
    *outVal = v;
    return true;
}

void AppendUtf8Codepoint(uint32_t cp, char* outStr, size_t outSize, size_t* ioIdx) noexcept {
    if (!outStr || !ioIdx) return;
    if (cp <= 0x7Fu) {
        if (*ioIdx + 1 < outSize) outStr[(*ioIdx)++] = static_cast<char>(cp);
    } else if (cp <= 0x7FFu) {
        if (*ioIdx + 2 < outSize) {
            outStr[(*ioIdx)++] = static_cast<char>(0xC0u | (cp >> 6));
            outStr[(*ioIdx)++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    } else if (cp <= 0xFFFFu) {
        if (*ioIdx + 3 < outSize) {
            outStr[(*ioIdx)++] = static_cast<char>(0xE0u | (cp >> 12));
            outStr[(*ioIdx)++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            outStr[(*ioIdx)++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    } else if (cp <= 0x10FFFFu) {
        if (*ioIdx + 4 < outSize) {
            outStr[(*ioIdx)++] = static_cast<char>(0xF0u | (cp >> 18));
            outStr[(*ioIdx)++] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
            outStr[(*ioIdx)++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            outStr[(*ioIdx)++] = static_cast<char>(0x80u | (cp & 0x3Fu));
        }
    }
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
            if (*p == 'u') {
                uint32_t cp = 0;
                if (ParseHex4(p + 1, &cp)) {
                    p += 5;
                    if (cp >= 0xD800u && cp <= 0xDBFFu && p[0] == '\\' && p[1] == 'u') {
                        uint32_t low = 0;
                        if (ParseHex4(p + 2, &low) && low >= 0xDC00u && low <= 0xDFFFu) {
                            cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                            p += 6;
                        }
                    }
                    AppendUtf8Codepoint(cp, outStr, outSize, &i);
                    continue;
                }
            }
            outStr[i++] = *p++;
            continue;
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
        if (shared_) {
            AcquireSRWLockExclusive(&shared_->lock);
            wcsncpy_s(shared_->configuredCity, newCity, _TRUNCATE);
            ReleaseSRWLockExclusive(&shared_->lock);
        }
        return;
    }

    // If the worker is already running and the user cycled cities in the UI,
    // update the city atomically and wake the worker with ZERO UI thread blocking!
    if (enabled_ && shared_ && threadHandle_ && shared_->wakeupEvent) {
        bool changed = false;
        AcquireSRWLockExclusive(&shared_->lock);
        if (std::wcscmp(newCity, shared_->configuredCity) != 0) {
            wcsncpy_s(shared_->configuredCity, newCity, _TRUNCATE);
            ++shared_->cityGeneration;
            shared_->hasPendingUpdate = false;
            wcsncpy_s(shared_->statusText, L"Live: Syncing weather...", _TRUNCATE);
            changed = true;
        }
        ReleaseSRWLockExclusive(&shared_->lock);

        if (changed) {
            SetEvent(shared_->wakeupEvent.Get());
        }
        return;
    }

    Shutdown();
    auto st = std::make_shared<SharedState>();
    wcsncpy_s(st->configuredCity, newCity, _TRUNCATE);
    st->cityGeneration = 1;
    wcsncpy_s(st->statusText, L"Live: Syncing weather...", _TRUNCATE);
    st->stopEvent.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    st->wakeupEvent.Reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!st->stopEvent || !st->wakeupEvent) {
        return;
    }

    auto* holder = new (std::nothrow) std::shared_ptr<SharedState>(st);
    if (!holder) {
        return;
    }
    HANDLE hThread = CreateThread(nullptr, 0, &LiveWeatherClient::ThreadProc, holder, 0, nullptr);
    if (!hThread) {
        delete holder;
        return;
    }

    SetThreadPriority(hThread, THREAD_PRIORITY_BELOW_NORMAL);
    shared_ = std::move(st);
    threadHandle_.Reset(hThread);
    enabled_ = true;
}

void LiveWeatherClient::Shutdown() noexcept {
    if (shared_) {
        if (shared_->stopEvent) {
            SetEvent(shared_->stopEvent.Get());
        }
        AcquireSRWLockExclusive(&shared_->lock);
        shared_->hasPendingUpdate = false;
        shared_->statusText[0] = L'\0';
        ReleaseSRWLockExclusive(&shared_->lock);
    }
    if (threadHandle_) {
        WaitForSingleObject(threadHandle_.Get(), 5000);
        threadHandle_.Reset();
    }
    // Release our reference; if a slow OS DNS/WinHTTP call is still unwinding,
    // the worker owns its own shared_ptr copy so it never dereferences destroyed memory.
    shared_.reset();
    enabled_ = false;
}

void LiveWeatherClient::SetStatusText(const wchar_t* text) noexcept {
    if (!shared_) return;
    AcquireSRWLockExclusive(&shared_->lock);
    wcsncpy_s(shared_->statusText, text ? text : L"", _TRUNCATE);
    ReleaseSRWLockExclusive(&shared_->lock);
}

void LiveWeatherClient::CopyStatusText(wchar_t* dst, size_t dstCount) const noexcept {
    if (!dst || dstCount == 0) {
        return;
    }
    if (!shared_) {
        dst[0] = L'\0';
        return;
    }
    AcquireSRWLockShared(&shared_->lock);
    wcsncpy_s(dst, dstCount, shared_->statusText, _TRUNCATE);
    ReleaseSRWLockShared(&shared_->lock);
}

bool LiveWeatherClient::ConsumePendingSnapshot(LiveWeatherSnapshot* outSnap) noexcept {
    if (!outSnap || !shared_) {
        return false;
    }
    bool ready = false;
    AcquireSRWLockExclusive(&shared_->lock);
    if (shared_->hasPendingUpdate) {
        *outSnap = shared_->latestSnap;
        shared_->hasPendingUpdate = false;
        ready = true;
    }
    ReleaseSRWLockExclusive(&shared_->lock);
    return ready;
}

DWORD WINAPI LiveWeatherClient::ThreadProc(LPVOID param) noexcept {
    std::unique_ptr<std::shared_ptr<SharedState>> holder(
        static_cast<std::shared_ptr<SharedState>*>(param));
    if (holder && *holder) {
        WorkerLoop(*holder);
    }
    return 0;
}

bool LiveWeatherClient::FetchAndBuildSnapshot(
    const std::shared_ptr<SharedState>& st,
    uint32_t expectedGen,
    LiveWeatherSnapshot& outSnap) noexcept {
    double lat = 0.0;
    double lon = 0.0;
    char cityUtf8[64]{};
    char buf[4096]{};

    bool haveCoords = false;

    auto isStale = [&]() noexcept -> bool {
        if (st->stopEvent && WaitForSingleObject(st->stopEvent.Get(), 0) == WAIT_OBJECT_0) return true;
        AcquireSRWLockShared(&st->lock);
        const bool stale = (st->cityGeneration != expectedGen);
        ReleaseSRWLockShared(&st->lock);
        return stale;
    };

    wchar_t cityQuery[64]{};
    AcquireSRWLockShared(&st->lock);
    wcsncpy_s(cityQuery, st->configuredCity, _TRUNCATE);
    ReleaseSRWLockShared(&st->lock);

    // 1. Optional custom city geocoding via Open-Meteo Geocoding API
    if (cityQuery[0] != L'\0') {
        wchar_t encodedCity[192]{};
        UrlEncodeAsciiQuery(cityQuery, encodedCity, std::size(encodedCity));
        wchar_t geoPath[320]{};
        _snwprintf_s(geoPath, std::size(geoPath), _TRUNCATE, L"/v1/search?name=%s&count=1&format=json", encodedCity);
        if (HttpGetUtf8(L"geocoding-api.open-meteo.com", geoPath, buf, sizeof(buf), st->stopEvent.Get())) {
            if (ExtractJsonDouble(buf, "latitude", &lat) && ExtractJsonDouble(buf, "longitude", &lon)) {
                ExtractJsonString(buf, "name", cityUtf8, sizeof(cityUtf8));
                haveCoords = true;
            }
        }
        if (isStale()) return false;
    }

    // 2. Automatic IP geolocation fallback (HTTPS, no API key)
    if (!haveCoords) {
        if (HttpGetUtf8(L"get.geojs.io", L"/v1/ip/geo.json", buf, sizeof(buf), st->stopEvent.Get())) {
            if (ExtractJsonDouble(buf, "latitude", &lat) && ExtractJsonDouble(buf, "longitude", &lon)) {
                ExtractJsonString(buf, "city", cityUtf8, sizeof(cityUtf8));
                haveCoords = true;
            }
        }
        if (isStale()) return false;
    }

    if (!haveCoords || !std::isfinite(lat) || !std::isfinite(lon) ||
        std::abs(lat) > 90.0 || std::abs(lon) > 180.0) {
        return false;
    }

    if (cityUtf8[0] == '\0') {
        strncpy_s(cityUtf8, "Local", _TRUNCATE);
    }

    // 3. Fetch real-time current weather from Open-Meteo (HTTPS, zero API key)
    wchar_t wxPath[320]{};
    _snwprintf_s(
        wxPath,
        std::size(wxPath),
        _TRUNCATE,
        L"/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code,wind_speed_10m,wind_direction_10m,precipitation,snowfall",
        lat,
        lon);

    if (!HttpGetUtf8(L"api.open-meteo.com", wxPath, buf, sizeof(buf), st->stopEvent.Get()) || isStale()) {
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

    if (!ExtractJsonDouble(brace, "temperature_2m", &tempC) ||
        !ExtractJsonDouble(brace, "weather_code", &wmoDouble)) {
        return false;
    }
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

void LiveWeatherClient::WorkerLoop(const std::shared_ptr<SharedState>& st) noexcept {
    HANDLE waitHandles[2] = {st->stopEvent.Get(), st->wakeupEvent.Get()};
    while (st->stopEvent && WaitForSingleObject(st->stopEvent.Get(), 0) != WAIT_OBJECT_0) {
        AcquireSRWLockShared(&st->lock);
        const uint32_t startGen = st->cityGeneration;
        ReleaseSRWLockShared(&st->lock);

        LiveWeatherSnapshot snap{};
        DWORD waitMs = 15u * 60u * 1000u;  // 15-minute refresh on success

        const bool ok = FetchAndBuildSnapshot(st, startGen, snap);

        bool cityChangedMidFlight = false;
        AcquireSRWLockExclusive(&st->lock);
        cityChangedMidFlight = (st->cityGeneration != startGen);
        if (!cityChangedMidFlight) {
            if (ok) {
                st->latestSnap = snap;
                st->hasPendingUpdate = true;
                wcsncpy_s(st->statusText, snap.statusText, _TRUNCATE);
            } else {
                wcsncpy_s(st->statusText, L"Live: Offline (retrying)", _TRUNCATE);
                waitMs = 60u * 1000u;  // Retry after 60 seconds if offline
            }
        }
        ReleaseSRWLockExclusive(&st->lock);

        if (cityChangedMidFlight) {
            if (st->wakeupEvent) ResetEvent(st->wakeupEvent.Get());
            continue;
        }

        if (!st->stopEvent || !st->wakeupEvent) {
            break;
        }
        const DWORD waitRes = WaitForMultipleObjects(2, waitHandles, FALSE, waitMs);
        if (waitRes == WAIT_OBJECT_0) {
            break;
        }
    }
}

}  // namespace rime
