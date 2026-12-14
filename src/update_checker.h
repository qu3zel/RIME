#pragma once

#include "types.h"

#include <shellapi.h>
#include <winhttp.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <vector>

namespace rime {

enum class UpdateCheckState : uint8_t {
    Idle = 0,
    Checking = 1,
    UpToDate = 2,
    UpdateAvailable = 3,
    Downloading = 4,
    ReadyToRestart = 5,
    Failed = 6
};

// Lightweight on-demand GitHub Releases checker + one-click PE-verified in-app self-updater.
// Zero background network polling, 0 threads when idle.
class UpdateChecker {
public:
    static constexpr const wchar_t* kCurrentVersion = L"1.3.1";
    static constexpr int kCurMajor = 1;
    static constexpr int kCurMinor = 3;
    static constexpr int kCurPatch = 0;
    static constexpr const wchar_t* kReleasesUrl = L"https://github.com/qu3zel/RIME/releases/latest";

    UpdateChecker() noexcept = default;
    ~UpdateChecker() noexcept { Shutdown(); }

    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;

    void CheckAsync() noexcept {
        const UpdateCheckState st = state_.load(std::memory_order_acquire);
        if (st == UpdateCheckState::Checking || st == UpdateCheckState::Downloading) {
            return;
        }
        JoinThread();
        stopRequested_.store(false, std::memory_order_release);
        downloadPct_.store(0, std::memory_order_release);
        isDownloadJob_ = false;
        state_.store(UpdateCheckState::Checking, std::memory_order_release);
        threadHandle_ = CreateThread(nullptr, 0, &UpdateChecker::ThreadEntry, this, 0, nullptr);
        if (!threadHandle_) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
        }
    }

    // Downloads the latest Rime.exe asset, validates its PE signature, stages atomic swap & relaunch.
    // Falls back cleanly to opening GitHub Releases in browser if no direct asset URL is available.
    void DownloadAndApplyAsync() noexcept {
        const UpdateCheckState st = state_.load(std::memory_order_acquire);
        if (st == UpdateCheckState::Downloading || st == UpdateCheckState::Checking) {
            return;
        }
        wchar_t urlCheck[512]{};
        AcquireSRWLockShared(&lock_);
        wcsncpy_s(urlCheck, assetDownloadUrl_, _TRUNCATE);
        ReleaseSRWLockShared(&lock_);
        if (urlCheck[0] == L'\0') {
            ShellExecuteW(nullptr, L"open", kReleasesUrl, nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }

        JoinThread();
        stopRequested_.store(false, std::memory_order_release);
        downloadPct_.store(0, std::memory_order_release);
        isDownloadJob_ = true;
        state_.store(UpdateCheckState::Downloading, std::memory_order_release);
        threadHandle_ = CreateThread(nullptr, 0, &UpdateChecker::ThreadEntry, this, 0, nullptr);
        if (!threadHandle_) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
        }
    }

    UpdateCheckState GetState() const noexcept {
        return state_.load(std::memory_order_acquire);
    }

    int GetDownloadProgress() const noexcept {
        return downloadPct_.load(std::memory_order_acquire);
    }

    bool ConsumeRestartRequested() noexcept {
        return restartRequested_.exchange(false, std::memory_order_acq_rel);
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

    static bool ParseSemVer(const char* s, int* maj, int* min, int* pat) noexcept {
        if (!s || !maj || !min || !pat) return false;
        while (*s == 'v' || *s == 'V' || *s == ' ') ++s;
        int a = 0, b = 0, c = 0;
        if (std::sscanf(s, "%d.%d.%d", &a, &b, &c) >= 2) {
            *maj = a; *min = b; *pat = c;
            return true;
        }
        return false;
    }

    static bool ValidatePeExecutable(const uint8_t* data, size_t size) noexcept {
        if (!data || size < 100u * 1024u || size > 16u * 1024u * 1024u) {
            return false;
        }
        if (data[0] != 'M' || data[1] != 'Z') {
            return false;
        }
        uint32_t peOffset = 0;
        std::memcpy(&peOffset, data + 0x3C, sizeof(peOffset));
        if (peOffset < 0x40u || static_cast<size_t>(peOffset) + 4u > size) {
            return false;
        }
        return data[peOffset] == 'P' && data[peOffset + 1] == 'E' &&
               data[peOffset + 2] == 0 && data[peOffset + 3] == 0;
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

    static DWORD WINAPI ThreadEntry(LPVOID param) noexcept {
        if (auto* self = static_cast<UpdateChecker*>(param)) {
            if (self->isDownloadJob_) {
                self->RunDownloadAndApply();
            } else {
                self->RunCheck();
            }
        }
        return 0;
    }

    void RunCheck() noexcept {
        HINTERNET session = WinHttpOpen(
            L"Rime/1.3.1 (Windows)",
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
        std::vector<char> body(65536, '\0');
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
                while (total + 1 < body.size() && !stopRequested_.load(std::memory_order_acquire)) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
                    const DWORD toRead = static_cast<DWORD>(std::min<size_t>(avail, body.size() - 1 - total));
                    DWORD got = 0;
                    if (!WinHttpReadData(req, body.data() + total, toRead, &got) || got == 0) break;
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

        const char* tagKey = std::strstr(body.data(), "\"tag_name\"");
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

        int remMaj = 0, remMin = 0, remPat = 0;
        if (!ParseSemVer(tagAscii, &remMaj, &remMin, &remPat)) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        // Extract direct Rime.exe release asset URL for one-click in-app self-update
        wchar_t dlUrlWide[512]{};
        const char* searchPos = body.data();
        while (const char* dlKey = std::strstr(searchPos, "\"browser_download_url\"")) {
            const char* u1 = std::strchr(dlKey + 22, '"');
            const char* u2 = u1 ? std::strchr(u1 + 1, '"') : nullptr;
            if (!u1 || !u2) break;
            const size_t uLen = static_cast<size_t>(u2 - (u1 + 1));
            if (uLen > 12 && uLen < 500 &&
                std::strncmp(u1 + 1, "https://", 8) == 0 &&
                uLen >= 4 && _strnicmp(u2 - 4, ".exe", 4) == 0) {
                char urlAscii[512]{};
                std::memcpy(urlAscii, u1 + 1, uLen);
                urlAscii[uLen] = '\0';
                MultiByteToWideChar(CP_UTF8, 0, urlAscii, -1, dlUrlWide, static_cast<int>(std::size(dlUrlWide)));
                dlUrlWide[std::size(dlUrlWide) - 1] = L'\0';
                break;
            }
            searchPos = u2 + 1;
        }

        wchar_t tagWide[32]{};
        MultiByteToWideChar(CP_UTF8, 0, tagAscii, -1, tagWide, static_cast<int>(std::size(tagWide)));
        tagWide[std::size(tagWide) - 1] = L'\0';
        AcquireSRWLockExclusive(&lock_);
        wcsncpy_s(latestTag_, tagWide, _TRUNCATE);
        wcsncpy_s(assetDownloadUrl_, dlUrlWide, _TRUNCATE);
        ReleaseSRWLockExclusive(&lock_);

        const bool newer = (remMaj > kCurMajor) ||
                           (remMaj == kCurMajor && remMin > kCurMinor) ||
                           (remMaj == kCurMajor && remMin == kCurMinor && remPat > kCurPatch);
        state_.store(newer ? UpdateCheckState::UpdateAvailable : UpdateCheckState::UpToDate,
                     std::memory_order_release);
    }

    void RunDownloadAndApply() noexcept {
        wchar_t url[512]{};
        AcquireSRWLockShared(&lock_);
        wcsncpy_s(url, assetDownloadUrl_, _TRUNCATE);
        ReleaseSRWLockShared(&lock_);

        URL_COMPONENTSW uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostName[192]{};
        wchar_t urlPath[384]{};
        uc.lpszHostName = hostName;
        uc.dwHostNameLength = static_cast<DWORD>(std::size(hostName));
        uc.lpszUrlPath = urlPath;
        uc.dwUrlPathLength = static_cast<DWORD>(std::size(urlPath));
        if (!WinHttpCrackUrl(url, 0, 0, &uc) || hostName[0] == L'\0') {
            ShellExecuteW(nullptr, L"open", kReleasesUrl, nullptr, nullptr, SW_SHOWNORMAL);
            state_.store(UpdateCheckState::UpdateAvailable, std::memory_order_release);
            return;
        }

        HINTERNET session = WinHttpOpen(L"Rime/1.3.1 (Windows)", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }
        WinHttpSetTimeouts(session, 6000, 6000, 6000, 15000);
        AcquireSRWLockExclusive(&lock_);
        activeSession_ = session;
        ReleaseSRWLockExclusive(&lock_);

        HINTERNET conn = stopRequested_.load(std::memory_order_acquire)
                             ? nullptr
                             : WinHttpConnect(session, hostName, uc.nPort, 0);
        if (conn) {
            AcquireSRWLockExclusive(&lock_);
            activeConn_ = conn;
            ReleaseSRWLockExclusive(&lock_);
        }
        const DWORD reqFlags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0u;
        HINTERNET req = (conn && !stopRequested_.load(std::memory_order_acquire))
                            ? WinHttpOpenRequest(conn, L"GET", urlPath, nullptr, WINHTTP_NO_REFERER,
                                                 WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags)
                            : nullptr;
        if (req) {
            AcquireSRWLockExclusive(&lock_);
            activeReq_ = req;
            ReleaseSRWLockExclusive(&lock_);
        }

        std::vector<uint8_t> exeBytes;
        bool downloadOk = false;
        if (req && !stopRequested_.load(std::memory_order_acquire) &&
            WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD statusCode = 0, statusSize = sizeof(statusCode);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
            DWORD contentLen = 0, clSize = sizeof(contentLen);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &contentLen, &clSize, WINHTTP_NO_HEADER_INDEX);

            if (statusCode == 200 && contentLen <= 16u * 1024u * 1024u) {
                exeBytes.reserve(contentLen > 0 ? contentLen : (1024u * 1024u));
                uint8_t chunk[16384]{};
                while (!stopRequested_.load(std::memory_order_acquire)) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
                    const DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(sizeof(chunk)));
                    DWORD got = 0;
                    if (!WinHttpReadData(req, chunk, toRead, &got) || got == 0) break;
                    if (exeBytes.size() + got > 16u * 1024u * 1024u) {
                        exeBytes.clear();
                        break;
                    }
                    exeBytes.insert(exeBytes.end(), chunk, chunk + got);
                    if (contentLen > 0) {
                        downloadPct_.store(std::clamp(static_cast<int>((exeBytes.size() * 100u) / contentLen), 1, 99),
                                           std::memory_order_relaxed);
                    }
                }
                downloadOk = ValidatePeExecutable(exeBytes.data(), exeBytes.size());
            }
        }

        CloseActiveHttpHandles();
        if (stopRequested_.load(std::memory_order_acquire)) return;

        if (!downloadOk) {
            ShellExecuteW(nullptr, L"open", kReleasesUrl, nullptr, nullptr, SW_SHOWNORMAL);
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        wchar_t curExe[MAX_PATH]{};
        const DWORD exeLen = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
        if (exeLen == 0 || exeLen >= MAX_PATH - 16) {
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        wchar_t newExe[MAX_PATH]{};
        swprintf_s(newExe, L"%s.new.exe", curExe);
        {
            UniqueHandle f(CreateFileW(newExe, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (!f) {
                // Read-only folder fallback (e.g. Program Files): open Releases page gracefully
                ShellExecuteW(nullptr, L"open", kReleasesUrl, nullptr, nullptr, SW_SHOWNORMAL);
                state_.store(UpdateCheckState::Failed, std::memory_order_release);
                return;
            }
            DWORD written = 0;
            if (!WriteFile(f.Get(), exeBytes.data(), static_cast<DWORD>(exeBytes.size()), &written, nullptr) ||
                written != static_cast<DWORD>(exeBytes.size())) {
                f.Reset();
                DeleteFileW(newExe);
                state_.store(UpdateCheckState::Failed, std::memory_order_release);
                return;
            }
        }

        // Resolve %SystemRoot%\System32\cmd.exe explicitly and wait/retry until exiting process releases Rime.exe.
        wchar_t sysDir[MAX_PATH]{};
        wchar_t cmdPath[MAX_PATH + 16]{};
        if (GetSystemDirectoryW(sysDir, static_cast<UINT>(std::size(sysDir))) > 0) {
            swprintf_s(cmdPath, L"%s\\cmd.exe", sysDir);
        } else {
            wcsncpy_s(cmdPath, L"cmd.exe", _TRUNCATE);
        }
        wchar_t cmdArgs[MAX_PATH * 3 + 192]{};
        swprintf_s(
            cmdArgs,
            L"/c for /L %%i in (1,1,24) do (move /Y \"%s\" \"%s\" >nul 2>nul && (start \"\" \"%s\" & exit /b 0) || ping -n 2 127.0.0.1 >nul)",
            newExe, curExe, curExe);
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.lpVerb = L"open";
        sei.lpFile = cmdPath;
        sei.lpParameters = cmdArgs;
        sei.nShow = SW_HIDE;
        if (!ShellExecuteExW(&sei)) {
            DeleteFileW(newExe);
            state_.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        downloadPct_.store(100, std::memory_order_release);
        restartRequested_.store(true, std::memory_order_release);
        state_.store(UpdateCheckState::ReadyToRestart, std::memory_order_release);
    }

    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    wchar_t latestTag_[32]{};
    wchar_t assetDownloadUrl_[512]{};
    std::atomic<UpdateCheckState> state_{UpdateCheckState::Idle};
    std::atomic<int> downloadPct_{0};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> restartRequested_{false};
    bool isDownloadJob_ = false;
    HINTERNET activeSession_ = nullptr;
    HINTERNET activeConn_ = nullptr;
    HINTERNET activeReq_ = nullptr;
    HANDLE threadHandle_ = nullptr;
};

}  // namespace rime
