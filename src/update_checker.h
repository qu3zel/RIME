#pragma once

#include "types.h"

#include <objbase.h>
#include <shellapi.h>
#include <winhttp.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <new>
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
    static constexpr const wchar_t* kCurrentVersion = L"1.4.2";
    static constexpr int kCurMajor = 1;
    static constexpr int kCurMinor = 4;
    static constexpr int kCurPatch = 2;
    static constexpr const wchar_t* kReleasesUrl = L"https://github.com/qu3zel/RIME/releases/latest";

    UpdateChecker() noexcept : shared_(std::make_shared<SharedState>()) {}
    ~UpdateChecker() noexcept { Shutdown(); }

    UpdateChecker(const UpdateChecker&) = delete;
    UpdateChecker& operator=(const UpdateChecker&) = delete;

    void CheckAsync() noexcept {
        if (!shared_) return;
        const UpdateCheckState st = shared_->state.load(std::memory_order_acquire);
        if (st == UpdateCheckState::Checking || st == UpdateCheckState::Downloading) {
            return;
        }
        JoinThread(false);
        shared_ = std::make_shared<SharedState>();
        shared_->state.store(UpdateCheckState::Checking, std::memory_order_release);
        auto* ctx = new (std::nothrow) WorkerCtx{shared_, false};
        if (!ctx) {
            shared_->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }
        threadHandle_ = CreateThread(nullptr, 0, &UpdateChecker::ThreadEntry, ctx, 0, nullptr);
        if (!threadHandle_) {
            delete ctx;
            shared_->state.store(UpdateCheckState::Failed, std::memory_order_release);
        }
    }

    // Downloads the latest Rime.exe asset, validates its PE signature, stages atomic swap & relaunch.
    // Falls back cleanly to opening GitHub Releases in browser if no direct asset URL is available.
    void DownloadAndApplyAsync() noexcept {
        if (!shared_) return;
        const UpdateCheckState st = shared_->state.load(std::memory_order_acquire);
        if (st == UpdateCheckState::Downloading || st == UpdateCheckState::Checking) {
            return;
        }
        wchar_t urlCheck[512]{};
        wchar_t tagCopy[32]{};
        AcquireSRWLockShared(&shared_->lock);
        wcsncpy_s(urlCheck, shared_->assetDownloadUrl, _TRUNCATE);
        wcsncpy_s(tagCopy, shared_->latestTag, _TRUNCATE);
        ReleaseSRWLockShared(&shared_->lock);
        if (urlCheck[0] == L'\0') {
            ShellExecuteW(nullptr, L"open", kReleasesUrl, nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }

        JoinThread(false);
        shared_ = std::make_shared<SharedState>();
        AcquireSRWLockExclusive(&shared_->lock);
        wcsncpy_s(shared_->assetDownloadUrl, urlCheck, _TRUNCATE);
        wcsncpy_s(shared_->latestTag, tagCopy, _TRUNCATE);
        ReleaseSRWLockExclusive(&shared_->lock);
        shared_->state.store(UpdateCheckState::Downloading, std::memory_order_release);
        auto* ctx = new (std::nothrow) WorkerCtx{shared_, true};
        if (!ctx) {
            shared_->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }
        threadHandle_ = CreateThread(nullptr, 0, &UpdateChecker::ThreadEntry, ctx, 0, nullptr);
        if (!threadHandle_) {
            delete ctx;
            shared_->state.store(UpdateCheckState::Failed, std::memory_order_release);
        }
    }

    UpdateCheckState GetState() const noexcept {
        return shared_ ? shared_->state.load(std::memory_order_acquire) : UpdateCheckState::Idle;
    }

    int GetDownloadProgress() const noexcept {
        return shared_ ? shared_->downloadPct.load(std::memory_order_acquire) : 0;
    }

    bool ConsumeRestartRequested() noexcept {
        return shared_ ? shared_->restartRequested.exchange(false, std::memory_order_acq_rel) : false;
    }

    void CopyLatestTag(wchar_t* outBuf, size_t outCap) const noexcept {
        if (!outBuf || outCap == 0) return;
        if (!shared_) {
            outBuf[0] = L'\0';
            return;
        }
        AcquireSRWLockShared(&shared_->lock);
        wcsncpy_s(outBuf, outCap, shared_->latestTag, _TRUNCATE);
        ReleaseSRWLockShared(&shared_->lock);
    }

    void Shutdown() noexcept {
        JoinThread(true);
    }

    static bool BuildSelfUpdateCmdLine(
        const wchar_t* cmdPath,
        const wchar_t* newExe,
        const wchar_t* curExe,
        wchar_t* outBuf,
        size_t outCap) noexcept {
        if (!cmdPath || !newExe || !curExe || !outBuf || outCap == 0) return false;
        // cmd.exe /c requires single '%' (%i), NOT batch-file '%%i'.
        return _snwprintf_s(
                   outBuf,
                   outCap,
                   _TRUNCATE,
                   L"\"%s\" /c for /L %%i in (1,1,24) do (move /Y \"%s\" \"%s\" >nul 2>nul && (start \"\" \"%s\" & exit /b 0) || ping -n 2 127.0.0.1 >nul)",
                   cmdPath, newExe, curExe, curExe) >= 0;
    }

    static bool ParseSemVer(const char* s, int* maj, int* min, int* pat) noexcept {
        if (!s || !maj || !min || !pat) return false;
        while (*s == 'v' || *s == 'V' || *s == ' ') ++s;
        int a = 0, b = 0, c = 0;
        if (std::sscanf(s, "%d.%d.%d", &a, &b, &c) >= 2 && a >= 0 && b >= 0 && c >= 0) {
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
    struct ScopedHttpHandle {
        HINTERNET h = nullptr;
        explicit ScopedHttpHandle(HINTERNET handle = nullptr) noexcept : h(handle) {}
        ~ScopedHttpHandle() noexcept { if (h) WinHttpCloseHandle(h); }
        ScopedHttpHandle(const ScopedHttpHandle&) = delete;
        ScopedHttpHandle& operator=(const ScopedHttpHandle&) = delete;
        explicit operator bool() const noexcept { return h != nullptr; }
    };

    static HINTERNET OpenWinHttpSession() noexcept {
        HINTERNET s = WinHttpOpen(
            L"Rime/1.4.2 (Windows)",
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
        if (!s) {
            s = WinHttpOpen(
                L"Rime/1.4.2 (Windows)",
                WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME,
                WINHTTP_NO_PROXY_BYPASS,
                0);
        }
        return s;
    }

    static void OpenReleasesPageSafe() noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        ShellExecuteW(nullptr, L"open", kReleasesUrl, nullptr, nullptr, SW_SHOWNORMAL);
        if (SUCCEEDED(hr)) {
            CoUninitialize();
        }
    }

    struct SharedState {
        mutable SRWLOCK lock = SRWLOCK_INIT;
        wchar_t latestTag[32]{};
        wchar_t assetDownloadUrl[512]{};
        std::atomic<UpdateCheckState> state{UpdateCheckState::Idle};
        std::atomic<int> downloadPct{0};
        std::atomic<bool> stopRequested{false};
        std::atomic<bool> restartRequested{false};
    };

    struct WorkerCtx {
        std::shared_ptr<SharedState> shared;
        bool isDownloadJob = false;
    };

    void JoinThread(bool waitForExit) noexcept {
        if (shared_) {
            shared_->stopRequested.store(true, std::memory_order_release);
        }
        if (threadHandle_) {
            if (waitForExit) {
                WaitForSingleObject(threadHandle_, 5000);
            }
            CloseHandle(threadHandle_);
            threadHandle_ = nullptr;
        }
    }

    static DWORD WINAPI ThreadEntry(LPVOID param) noexcept {
        std::unique_ptr<WorkerCtx> ctx(static_cast<WorkerCtx*>(param));
        if (ctx && ctx->shared) {
            if (ctx->isDownloadJob) {
                RunDownloadAndApply(ctx->shared);
            } else {
                RunCheck(ctx->shared);
            }
        }
        return 0;
    }

    static void RunCheck(const std::shared_ptr<SharedState>& st) noexcept {
        ScopedHttpHandle session(OpenWinHttpSession());
        if (!session) {
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }
        WinHttpSetTimeouts(session.h, 3500, 3500, 3500, 4500);

        ScopedHttpHandle conn(st->stopRequested.load(std::memory_order_acquire)
                                  ? nullptr
                                  : WinHttpConnect(session.h, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
        ScopedHttpHandle req((conn && !st->stopRequested.load(std::memory_order_acquire))
                                 ? WinHttpOpenRequest(
                                       conn.h, L"GET", L"/repos/qu3zel/RIME/releases/latest",
                                       nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                 : nullptr);

        bool ok = false;
        std::vector<char> body(65536, '\0');
        size_t total = 0;
        if (req && !st->stopRequested.load(std::memory_order_acquire) &&
            WinHttpSendRequest(req.h, L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1L),
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req.h, nullptr)) {
            DWORD statusCode = 0;
            DWORD statusSize = sizeof(statusCode);
            WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
            if (statusCode == 200) {
                while (total + 1 < body.size() && !st->stopRequested.load(std::memory_order_acquire)) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(req.h, &avail) || avail == 0) break;
                    const DWORD toRead = static_cast<DWORD>(std::min<size_t>(avail, body.size() - 1 - total));
                    DWORD got = 0;
                    if (!WinHttpReadData(req.h, body.data() + total, toRead, &got) || got == 0) break;
                    total += got;
                }
                body[total] = '\0';
                ok = (total > 16);
            }
        }

        if (st->stopRequested.load(std::memory_order_acquire)) {
            return;
        }
        if (!ok) {
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        const char* tagKey = std::strstr(body.data(), "\"tag_name\"");
        const char* q1 = tagKey ? std::strchr(tagKey + 10, '"') : nullptr;
        const char* q2 = q1 ? std::strchr(q1 + 1, '"') : nullptr;
        if (!q1 || !q2 || (q2 - (q1 + 1)) <= 0 || (q2 - (q1 + 1)) >= 30) {
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        char tagAscii[32]{};
        const size_t tagLen = static_cast<size_t>(q2 - (q1 + 1));
        std::memcpy(tagAscii, q1 + 1, tagLen);
        tagAscii[tagLen] = '\0';

        int remMaj = 0, remMin = 0, remPat = 0;
        if (!ParseSemVer(tagAscii, &remMaj, &remMin, &remPat)) {
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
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
        AcquireSRWLockExclusive(&st->lock);
        wcsncpy_s(st->latestTag, tagWide, _TRUNCATE);
        wcsncpy_s(st->assetDownloadUrl, dlUrlWide, _TRUNCATE);
        ReleaseSRWLockExclusive(&st->lock);

        const bool newer = (remMaj > kCurMajor) ||
                           (remMaj == kCurMajor && remMin > kCurMinor) ||
                           (remMaj == kCurMajor && remMin == kCurMinor && remPat > kCurPatch);
        st->state.store(newer ? UpdateCheckState::UpdateAvailable : UpdateCheckState::UpToDate,
                        std::memory_order_release);
    }

    static void RunDownloadAndApply(const std::shared_ptr<SharedState>& st) noexcept {
        wchar_t url[512]{};
        AcquireSRWLockShared(&st->lock);
        wcsncpy_s(url, st->assetDownloadUrl, _TRUNCATE);
        ReleaseSRWLockShared(&st->lock);

        URL_COMPONENTSW uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostName[192]{};
        wchar_t urlPath[384]{};
        uc.lpszHostName = hostName;
        uc.dwHostNameLength = static_cast<DWORD>(std::size(hostName));
        uc.lpszUrlPath = urlPath;
        uc.dwUrlPathLength = static_cast<DWORD>(std::size(urlPath));
        if (!WinHttpCrackUrl(url, 0, 0, &uc) || hostName[0] == L'\0' || uc.nScheme != INTERNET_SCHEME_HTTPS) {
            OpenReleasesPageSafe();
            st->state.store(UpdateCheckState::UpdateAvailable, std::memory_order_release);
            return;
        }

        std::vector<uint8_t> exeBytes;
        bool downloadOk = false;
        {
            ScopedHttpHandle session(OpenWinHttpSession());
            if (!session) {
                st->state.store(UpdateCheckState::Failed, std::memory_order_release);
                return;
            }
            WinHttpSetTimeouts(session.h, 4000, 4000, 4000, 6000);

            ScopedHttpHandle conn(st->stopRequested.load(std::memory_order_acquire)
                                      ? nullptr
                                      : WinHttpConnect(session.h, hostName, uc.nPort, 0));
            const DWORD reqFlags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0u;
            ScopedHttpHandle req((conn && !st->stopRequested.load(std::memory_order_acquire))
                                     ? WinHttpOpenRequest(conn.h, L"GET", urlPath, nullptr, WINHTTP_NO_REFERER,
                                                          WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags)
                                     : nullptr);

            if (req && !st->stopRequested.load(std::memory_order_acquire) &&
                WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(req.h, nullptr)) {
                DWORD statusCode = 0, statusSize = sizeof(statusCode);
                WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
                DWORD contentLen = 0, clSize = sizeof(contentLen);
                const bool hasContentLen = WinHttpQueryHeaders(
                    req.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                    WINHTTP_HEADER_NAME_BY_INDEX, &contentLen, &clSize, WINHTTP_NO_HEADER_INDEX) != FALSE;

                if (statusCode == 200 && (!hasContentLen || contentLen <= 16u * 1024u * 1024u)) {
                    exeBytes.reserve((hasContentLen && contentLen > 0) ? contentLen : (1024u * 1024u));
                    uint8_t chunk[16384]{};
                    bool cleanEof = false;
                    while (!st->stopRequested.load(std::memory_order_acquire)) {
                        DWORD avail = 0;
                        if (!WinHttpQueryDataAvailable(req.h, &avail)) {
                            break;  // Network error -> NOT clean EOF
                        }
                        if (avail == 0) {
                            cleanEof = true;
                            break;
                        }
                        const DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(sizeof(chunk)));
                        DWORD got = 0;
                        if (!WinHttpReadData(req.h, chunk, toRead, &got)) {
                            break;  // Network error -> NOT clean EOF
                        }
                        if (got == 0) {
                            cleanEof = true;
                            break;
                        }
                        if (exeBytes.size() + got > 16u * 1024u * 1024u) {
                            exeBytes.clear();
                            break;
                        }
                        exeBytes.insert(exeBytes.end(), chunk, chunk + got);
                        if (hasContentLen && contentLen > 0) {
                            st->downloadPct.store(std::clamp(static_cast<int>((exeBytes.size() * 100u) / contentLen), 1, 99),
                                                  std::memory_order_relaxed);
                        }
                    }
                    const bool lengthMatches = !hasContentLen || (contentLen == 0) ||
                                               (exeBytes.size() == static_cast<size_t>(contentLen));
                    downloadOk = cleanEof && lengthMatches &&
                                 ValidatePeExecutable(exeBytes.data(), exeBytes.size());
                }
            }
        }

        if (st->stopRequested.load(std::memory_order_acquire)) return;

        if (!downloadOk) {
            OpenReleasesPageSafe();
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        wchar_t curExe[MAX_PATH]{};
        const DWORD exeLen = GetModuleFileNameW(nullptr, curExe, MAX_PATH);
        if (exeLen == 0 || exeLen >= MAX_PATH - 16) {
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }

        wchar_t newExe[MAX_PATH]{};
        if (_snwprintf_s(newExe, std::size(newExe), _TRUNCATE, L"%s.new.exe", curExe) < 0) {
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }
        {
            UniqueHandle f(CreateFileW(newExe, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (!f) {
                // Read-only folder fallback (e.g. Program Files): open Releases page gracefully
                OpenReleasesPageSafe();
                st->state.store(UpdateCheckState::Failed, std::memory_order_release);
                return;
            }
            DWORD written = 0;
            if (!WriteFile(f.Get(), exeBytes.data(), static_cast<DWORD>(exeBytes.size()), &written, nullptr) ||
                written != static_cast<DWORD>(exeBytes.size())) {
                f.Reset();
                DeleteFileW(newExe);
                st->state.store(UpdateCheckState::Failed, std::memory_order_release);
                return;
            }
        }

        // Resolve %SystemRoot%\System32\cmd.exe explicitly and wait/retry until exiting process releases Rime.exe.
        wchar_t sysDir[MAX_PATH]{};
        wchar_t cmdPath[MAX_PATH + 16]{};
        if (GetSystemDirectoryW(sysDir, static_cast<UINT>(std::size(sysDir))) > 0) {
            _snwprintf_s(cmdPath, std::size(cmdPath), _TRUNCATE, L"%s\\cmd.exe", sysDir);
        } else {
            wcsncpy_s(cmdPath, L"cmd.exe", _TRUNCATE);
        }
        wchar_t cmdLine[MAX_PATH * 4 + 256]{};
        if (!BuildSelfUpdateCmdLine(cmdPath, newExe, curExe, cmdLine, std::size(cmdLine))) {
            DeleteFileW(newExe);
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(cmdPath, cmdLine, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            DeleteFileW(newExe);
            st->state.store(UpdateCheckState::Failed, std::memory_order_release);
            return;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);

        st->downloadPct.store(100, std::memory_order_release);
        st->restartRequested.store(true, std::memory_order_release);
        st->state.store(UpdateCheckState::ReadyToRestart, std::memory_order_release);
    }

    std::shared_ptr<SharedState> shared_;
    HANDLE threadHandle_ = nullptr;
};

}  // namespace rime
