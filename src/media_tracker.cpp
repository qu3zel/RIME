#include "media_tracker.h"

#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>

#include <algorithm>
#include <cstring>
#include <cwchar>

namespace rime {

namespace {

// Dynamically resolved combase.dll WinRT entry points (zero static runtimeobject.dll import required).
struct WinRtApi {
    using FnRoInitialize = HRESULT(WINAPI*)(RO_INIT_TYPE);
    using FnRoUninitialize = void(WINAPI*)();
    using FnRoGetActivationFactory = HRESULT(WINAPI*)(HSTRING, REFIID, void**);
    using FnWinCreateString = HRESULT(WINAPI*)(LPCWSTR, UINT32, HSTRING*);
    using FnWinDeleteString = HRESULT(WINAPI*)(HSTRING);
    using FnWinGetStringRawBuffer = PCWSTR(WINAPI*)(HSTRING, UINT32*);

    HMODULE combase = nullptr;
    FnRoInitialize RoInitialize = nullptr;
    FnRoUninitialize RoUninitialize = nullptr;
    FnRoGetActivationFactory RoGetActivationFactory = nullptr;
    FnWinCreateString WindowsCreateString = nullptr;
    FnWinDeleteString WindowsDeleteString = nullptr;
    FnWinGetStringRawBuffer WindowsGetStringRawBuffer = nullptr;

    bool Load() noexcept {
        combase = GetModuleHandleW(L"combase.dll");
        if (!combase) {
            combase = LoadLibraryW(L"combase.dll");
        }
        if (!combase) return false;
        auto loadFn = [&](auto& dst, const char* name) noexcept {
            FARPROC p = GetProcAddress(combase, name);
            std::memcpy(&dst, &p, sizeof(dst));
        };
        loadFn(RoInitialize, "RoInitialize");
        loadFn(RoUninitialize, "RoUninitialize");
        loadFn(RoGetActivationFactory, "RoGetActivationFactory");
        loadFn(WindowsCreateString, "WindowsCreateString");
        loadFn(WindowsDeleteString, "WindowsDeleteString");
        loadFn(WindowsGetStringRawBuffer, "WindowsGetStringRawBuffer");
        return RoInitialize && RoUninitialize && RoGetActivationFactory &&
               WindowsCreateString && WindowsDeleteString && WindowsGetStringRawBuffer;
    }
};

// Exact immutable Windows 10/11 ABI IIDs verified from Windows.Media.winmd
constexpr GUID kIidIAsyncInfo = {
    0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}
};
constexpr GUID kIidSessionManagerStatics = {
    0x2050C4EE, 0x11A0, 0x57DE, {0xAE, 0xD7, 0xC9, 0x7C, 0x70, 0x33, 0x82, 0x45}
};
constexpr GUID kIidSessionManager = {
    0xCACE8EAC, 0xE86E, 0x504A, {0xAB, 0x31, 0x5F, 0xF8, 0xFF, 0x1B, 0xCE, 0x49}
};
constexpr GUID kIidMediaProperties = {
    0x68856CF6, 0xADB4, 0x54B2, {0xAC, 0x16, 0x05, 0x83, 0x79, 0x07, 0xAC, 0xB6}
};

// Standard COM vtable slot dispatcher (100% immune to C++ devirtualization UB at -O3 / LTO!)
template <typename FnPtr>
inline FnPtr GetVtblSlot(void* comObj, size_t slotIndex) noexcept {
    void** vtbl = nullptr;
    std::memcpy(&vtbl, comObj, sizeof(vtbl));
    FnPtr fn = nullptr;
    std::memcpy(&fn, &vtbl[slotIndex], sizeof(fn));
    return fn;
}

inline void ComRelease(void* obj) noexcept {
    if (obj) {
        static_cast<IUnknown*>(obj)->Release();
    }
}

// Polls a WinRT IAsyncOperation<T> to completion with clean stop-event cancellation (max ~600ms).
bool WaitForAsyncOp(void* asyncOp, HANDLE stopEvent, void** outResult) noexcept {
    if (!asyncOp || !outResult) return false;
    *outResult = nullptr;

    void* asyncInfo = nullptr;
    if (FAILED(static_cast<IUnknown*>(asyncOp)->QueryInterface(kIidIAsyncInfo, &asyncInfo)) || !asyncInfo) {
        return false;
    }

    using FnGetStatus = HRESULT(STDMETHODCALLTYPE*)(void*, int*);
    using FnCancel = HRESULT(STDMETHODCALLTYPE*)(void*);
    using FnClose = HRESULT(STDMETHODCALLTYPE*)(void*);
    using FnGetResults = HRESULT(STDMETHODCALLTYPE*)(void*, void**);

    const auto fnGetStatus = GetVtblSlot<FnGetStatus>(asyncInfo, 7);
    const auto fnCancel    = GetVtblSlot<FnCancel>(asyncInfo, 9);
    const auto fnClose     = GetVtblSlot<FnClose>(asyncInfo, 10);
    const auto fnGetRes    = GetVtblSlot<FnGetResults>(asyncOp, 8);

    int status = 0;
    bool completed = false;
    for (int tries = 0; tries < 60; ++tries) {
        if (FAILED(fnGetStatus(asyncInfo, &status))) break;
        if (status == 1) {  // AsyncStatus::Completed
            completed = true;
            break;
        }
        if (status != 0) {
            break;
        }
        if (stopEvent && WaitForSingleObject(stopEvent, 10) == WAIT_OBJECT_0) {
            fnCancel(asyncInfo);
            break;
        }
    }

    bool ok = false;
    if (completed) {
        ok = SUCCEEDED(fnGetRes(asyncOp, outResult)) && (*outResult != nullptr);
    } else if (status == 0) {
        fnCancel(asyncInfo);  // Required by WinRT IAsyncInfo before Close() on a still-running op
    }
    fnClose(asyncInfo);
    ComRelease(asyncInfo);
    return ok;
}

void CopyHStringToBuf(const WinRtApi& api, HSTRING hs, wchar_t* dst, size_t dstCap) noexcept {
    if (!dst || dstCap == 0) return;
    dst[0] = L'\0';
    if (!hs) return;
    UINT32 len = 0;
    const wchar_t* raw = api.WindowsGetStringRawBuffer(hs, &len);
    if (raw && len > 0) {
        const size_t n = std::min<size_t>(static_cast<size_t>(len), dstCap - 1u);
        std::wmemcpy(dst, raw, n);
        dst[n] = L'\0';
    }
}

}  // namespace

void MediaTracker::SetEnabled(bool enabled) noexcept {
    const bool prev = enabled_.exchange(enabled, std::memory_order_acq_rel);
    if (enabled && !prev) {
        stopEvent_.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!stopEvent_) {
            enabled_.store(false, std::memory_order_release);
            return;
        }
        HANDLE hThread = CreateThread(nullptr, 0, &MediaTracker::ThreadEntry, this, 0, nullptr);
        if (!hThread) {
            stopEvent_.Reset();
            enabled_.store(false, std::memory_order_release);
            return;
        }
        SetThreadPriority(hThread, THREAD_PRIORITY_BELOW_NORMAL);
        threadHandle_.Reset(hThread);
    } else if (!enabled && prev) {
        Shutdown();
    }
}

void MediaTracker::Shutdown() noexcept {
    enabled_.store(false, std::memory_order_release);
    if (stopEvent_) {
        SetEvent(stopEvent_.Get());
    }
    if (threadHandle_) {
        WaitForSingleObject(threadHandle_.Get(), 1500);
        threadHandle_.Reset();
    }
    stopEvent_.Reset();

    AcquireSRWLockExclusive(&lock_);
    latest_ = MediaNowPlaying{};
    ReleaseSRWLockExclusive(&lock_);
}

void MediaTracker::CopyNowPlaying(MediaNowPlaying* out) const noexcept {
    if (!out) return;
    AcquireSRWLockShared(&lock_);
    *out = latest_;
    ReleaseSRWLockShared(&lock_);
}

void MediaTracker::SendMediaCommand(MediaCommand cmd) noexcept {
    WORD vk = VK_MEDIA_PLAY_PAUSE;
    if (cmd == MediaCommand::Next) {
        vk = VK_MEDIA_NEXT_TRACK;
    } else if (cmd == MediaCommand::Previous) {
        vk = VK_MEDIA_PREV_TRACK;
    }
    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

DWORD WINAPI MediaTracker::ThreadEntry(LPVOID param) noexcept {
    if (auto* self = static_cast<MediaTracker*>(param)) {
        self->PollLoop();
    }
    return 0;
}

void MediaTracker::PollLoop() noexcept {
    WinRtApi api{};
    if (!api.Load()) {
        return;
    }
    const HRESULT roHr = api.RoInitialize(RO_INIT_MULTITHREADED);
    const bool roInited = SUCCEEDED(roHr);

    auto shouldStop = [&]() noexcept -> bool {
        return !stopEvent_ || WaitForSingleObject(stopEvent_.Get(), 0) == WAIT_OBJECT_0;
    };

    using FnOutVoid    = HRESULT(STDMETHODCALLTYPE*)(void*, void**);
    using FnOutInt     = HRESULT(STDMETHODCALLTYPE*)(void*, int*);
    using FnOutHString = HRESULT(STDMETHODCALLTYPE*)(void*, HSTRING*);

    void* manager = nullptr;
    DWORD retryMs = 2000;
    while (!manager && !shouldStop()) {
        static constexpr wchar_t kClassName[] =
            L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
        HSTRING cls = nullptr;
        if (SUCCEEDED(api.WindowsCreateString(kClassName, static_cast<UINT32>(std::wcslen(kClassName)), &cls)) && cls) {
            void* statics = nullptr;
            if (SUCCEEDED(api.RoGetActivationFactory(cls, kIidSessionManagerStatics, &statics)) && statics) {
                void* op = nullptr;
                const auto fnReqAsync = GetVtblSlot<FnOutVoid>(statics, 6);  // RequestAsync
                if (SUCCEEDED(fnReqAsync(statics, &op)) && op) {
                    void* res = nullptr;
                    if (WaitForAsyncOp(op, stopEvent_.Get(), &res) && res) {
                        static_cast<IUnknown*>(res)->QueryInterface(kIidSessionManager, &manager);
                        ComRelease(res);
                    }
                    ComRelease(op);
                }
                ComRelease(statics);
            }
            api.WindowsDeleteString(cls);
        }
        if (!manager && !shouldStop()) {
            if (WaitForSingleObject(stopEvent_.Get(), retryMs) == WAIT_OBJECT_0) {
                break;
            }
            retryMs = std::min<DWORD>(retryMs + 2000u, 8000u);
        }
    }

    if (manager) {
        const auto fnGetCurrentSession = GetVtblSlot<FnOutVoid>(manager, 6);
        while (!shouldStop()) {
            MediaNowPlaying snap{};
            void* session = nullptr;
            if (SUCCEEDED(fnGetCurrentSession(manager, &session)) && session) {
                snap.hasSession = true;

                // Slot 9: GetPlaybackInfo -> Slot 7: get_PlaybackStatus (4 == Playing)
                void* pb = nullptr;
                const auto fnGetPb = GetVtblSlot<FnOutVoid>(session, 9);
                if (SUCCEEDED(fnGetPb(session, &pb)) && pb) {
                    int st = 0;
                    const auto fnPbStatus = GetVtblSlot<FnOutInt>(pb, 7);
                    if (SUCCEEDED(fnPbStatus(pb, &st))) {
                        snap.playing = (st == 4);
                    }
                    ComRelease(pb);
                }

                // Slot 7: TryGetMediaPropertiesAsync -> get_Title [6], get_Artist [9]
                void* propsOp = nullptr;
                const auto fnTryProps = GetVtblSlot<FnOutVoid>(session, 7);
                if (SUCCEEDED(fnTryProps(session, &propsOp)) && propsOp) {
                    void* propsRaw = nullptr;
                    if (WaitForAsyncOp(propsOp, stopEvent_.Get(), &propsRaw) && propsRaw) {
                        void* props = nullptr;
                        if (SUCCEEDED(static_cast<IUnknown*>(propsRaw)->QueryInterface(kIidMediaProperties, &props)) && props) {
                            const auto fnGetTitle  = GetVtblSlot<FnOutHString>(props, 6);
                            const auto fnGetArtist = GetVtblSlot<FnOutHString>(props, 9);
                            HSTRING hTitle = nullptr;
                            HSTRING hArtist = nullptr;
                            if (SUCCEEDED(fnGetTitle(props, &hTitle)) && hTitle) {
                                CopyHStringToBuf(api, hTitle, snap.title, std::size(snap.title));
                                api.WindowsDeleteString(hTitle);
                            }
                            if (SUCCEEDED(fnGetArtist(props, &hArtist)) && hArtist) {
                                CopyHStringToBuf(api, hArtist, snap.artist, std::size(snap.artist));
                                api.WindowsDeleteString(hArtist);
                            }
                            ComRelease(props);
                        }
                        ComRelease(propsRaw);
                    }
                    ComRelease(propsOp);
                }
                ComRelease(session);
            }

            AcquireSRWLockExclusive(&lock_);
            latest_ = snap;
            ReleaseSRWLockExclusive(&lock_);

            if (WaitForSingleObject(stopEvent_.Get(), 1250) == WAIT_OBJECT_0) {
                break;
            }
        }
        ComRelease(manager);
    }

    if (roInited) {
        api.RoUninitialize();
    }
}

}  // namespace rime
