#pragma once

#include "types.h"

#include <winhttp.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace rime {

enum class UpdateCheckState : uint8_t {
    Idle = 0,
    Checking = 1,
    UpToDate = 2,
    UpdateAvailable = 3,
    Failed = 4
};

// Lightweight on-demand GitHub Releases update checker (0 background polling, 0 threads when unused).
// Runs a single async WinHTTP GET only when the user clicks "Check Updates".
class UpdateChecker {
public:
    static constexpr const wchar_t* kCurrentVersion = L"1.2.0";
    static constexpr const wchar_t* kReleasesUrl = L"https://github.com/qu3zel/RIME/releases/latest";

    UpdateChecker() noexcept = default;
    ~UpdateChecker() noexcept { Shutdown(); }

    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;

    void CheckAsync() noexcept {
        if (state_.load(std::memory_order_acquire) == UpdateCheckState::Checking) {
            return;
        }
        JoinThread();
        stopRequested_.store(false, std::memory_order_release);
        state_.store(UpdateCheckState::Checking, std::memory_order_release);
        threadHandle_ = CreateThread(nullptr, 0, &UpdateChecker::ThreadEntry, this, 0, nullptr);
        if (!threadHandle_) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
        }
    }

    UpdateCheckState GetState() const noexcept {
        return state_.load(std::memory_order_acquire);
    }

    void CopyLatestTag(wchar_t* outBuf, size_t outCap) const noexcept {
        if (!outBuf || outCap == 0) return;
        AcquireSRWLockShared(&lock_);
        wcsncpy_s(outBuf, outCap, latestTag_, _TRUNCATE);
        ReleaseSRWLockShared(&lock_);
    }

    void Shutdown() noexcept {
        JoinThread();
    }

private:
    void JoinThread() noexcept {
        stopRequested_.store(true, std::memory_order_release);
        CloseActiveHttpHandles();
        if (threadHandle_) {
            WaitForSingleObject(threadHandle_, 3000);
            CloseHandle(threadHandle_);
            threadHandle_ = nullptr;
        }
    }

    void CloseActiveHttpHandles() noexcept {
        AcquireSRWLockExclusive(&lock_);
        HINTERNET req = activeReq_;
        HINTERNET conn = activeConn_;
        HINTERNET sess = activeSession_;
        activeReq_ = nullptr;
        activeConn_ = nullptr;
        activeSession_ = nullptr;
        ReleaseSRWLockExclusive(&lock_);

        if (req) WinHttpCloseHandle(req);
        if (conn) WinHttpCloseHandle(conn);
        if (sess) WinHttpCloseHandle(sess);
    }

    static bool ParseSemVer(const char* s, int* maj, int* min, int* pat) noexcept {
        if (!s) return false;
        while (*s == 'v' || *s == 'V' || *s == ' ') ++s;
        int a = 0, b = 0, c = 0;
        if (std::sscanf(s, "%d.%d.%d", &a, &b, &c) >= 2) {
            *maj = a; *min = b; *pat = c;
            return true;
        }
        return false;
    }

    static DWORD WINAPI ThreadEntry(LPVOID param) noexcept {
        if (auto* self = static_cast<UpdateChecker*>(param)) {
            self->RunCheck();
        }
        return 0;
    }

    void RunCheck() noexcept {
        HINTERNET session = WinHttpOpen(
            L"Rime/1.2.0 (Windows)",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
        if (!session) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }
        WinHttpSetTimeouts(session, 4000, 4000, 4000, 5000);

        AcquireSRWLockExclusive(&lock_);
        activeSession_ = session;
        ReleaseSRWLockExclusive(&lock_);

        HINTERNET conn = stopRequested_.load(std::memory_order_acquire)
                             ? nullptr
                             : WinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (conn) {
            AcquireSRWLockExclusive(&lock_);
            activeConn_ = conn;
            ReleaseSRWLockExclusive(&lock_);
        }
        HINTERNET req = (conn && !stopRequested_.load(std::memory_order_acquire)) ? WinHttpOpenRequest(
            conn, L"GET", L"/repos/qu3zel/RIME/releases/latest",
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        if (req) {
            AcquireSRWLockExclusive(&lock_);
            activeReq_ = req;
            ReleaseSRWLockExclusive(&lock_);
        }

        bool ok = false;
        char body[8192]{};
        size_t total = 0;
        if (req && !stopRequested_.load(std::memory_order_acquire) &&
            WinHttpSendRequest(req, L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1L),
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD statusCode = 0;
            DWORD statusSize = sizeof(statusCode);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
            if (statusCode == 200) {
                while (total + 1 < sizeof(body) && !stopRequested_.load(std::memory_order_acquire)) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
                    const DWORD toRead = static_cast<DWORD>(std::min<size_t>(avail, sizeof(body) - 1 - total));
                    DWORD got = 0;
                    if (!WinHttpReadData(req, body + total, toRead, &got) || got == 0) break;
                    total += got;
                }
                body[total] = '\0';
                ok = (total > 16);
            }
        }

        CloseActiveHttpHandles();

        if (stopRequested_.load(std::memory_order_acquire)) {
            return;
        }
        if (!ok) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        const char* tagKey = std::strstr(body, "\"tag_name\"");
        const char* q1 = tagKey ? std::strchr(tagKey + 10, '"') : nullptr;
        const char* q2 = q1 ? std::strchr(q1 + 1, '"') : nullptr;
        if (!q1 || !q2 || (q2 - (q1 + 1)) <= 0 || (q2 - (q1 + 1)) >= 30) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        char tagAscii[32]{};
        const size_t tagLen = static_cast<size_t>(q2 - (q1 + 1));
        std::memcpy(tagAscii, q1 + 1, tagLen);
        tagAscii[tagLen] = '\0';

        int curMaj = 1, curMin = 2, curPat = 0;
        int remMaj = 0, remMin = 0, remPat = 0;
        if (!ParseSemVer(tagAscii, &remMaj, &remMin, &remPat)) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        wchar_t tagWide[32]{};
        MultiByteToWideChar(CP_UTF8, 0, tagAscii, -1, tagWide, static_cast<int>(std::size(tagWide)));
        tagWide[std::size(tagWide) - 1] = L'\0';
        AcquireSRWLockExclusive(&lock_);
        wcsncpy_s(latestTag_, tagWide, _TRUNCATE);
        ReleaseSRWLockExclusive(&lock_);

        const bool newer = (remMaj > curMaj) ||
                           (remMaj == curMaj && remMin > curMin) ||
                           (remMaj == curMaj && remMin == curMin && remPat > curPat);
        state_.store(newer ? UpdateCheckState::UpdateAvailable : UpdateCheckState::UpToDate,
                     std::memory_order_release);
    }

    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    wchar_t latestTag_[32]{};
    std::atomic<UpdateCheckState> state_{UpdateCheckState::Idle};
    std::atomic<bool> stopRequested_{false};
    HINTERNET activeSession_ = nullptr;
    HINTERNET activeConn_ = nullptr;
    HINTERNET activeReq_ = nullptr;
    HANDLE threadHandle_ = nullptr;
};

}  // namespace rime
