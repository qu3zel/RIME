#include "weather_engine.h"
#include "wallpaper_palette.h"
#include "i18n.h"

#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace rime {

namespace {

D2D1_RECT_F ComputeTargetMonitorLocalRect(
    const VirtualScreenBounds& screenBounds,
    bool hasMonitorClip,
    const RECT& monitorClipRect,
    bool hasCachedPrimaryMon,
    const RECT& cachedPrimaryMon,
    bool hasPrimaryWork,
    const RECT& primaryWork) noexcept {
    if (hasMonitorClip) {
        return D2D1::RectF(
            static_cast<float>(monitorClipRect.left - screenBounds.left),
            static_cast<float>(monitorClipRect.top - screenBounds.top),
            static_cast<float>(monitorClipRect.right - screenBounds.left),
            static_cast<float>(monitorClipRect.bottom - screenBounds.top));
    }
    if (hasCachedPrimaryMon) {
        return D2D1::RectF(
            static_cast<float>(cachedPrimaryMon.left - screenBounds.left),
            static_cast<float>(cachedPrimaryMon.top - screenBounds.top),
            static_cast<float>(cachedPrimaryMon.right - screenBounds.left),
            static_cast<float>(cachedPrimaryMon.bottom - screenBounds.top));
    }
    if (hasPrimaryWork) {
        return D2D1::RectF(
            static_cast<float>(primaryWork.left - screenBounds.left),
            static_cast<float>(primaryWork.top - screenBounds.top),
            static_cast<float>(primaryWork.right - screenBounds.left),
            static_cast<float>(primaryWork.bottom - screenBounds.top));
    }
    return D2D1::RectF(0.0f, 0.0f, static_cast<float>(screenBounds.width), static_cast<float>(screenBounds.height));
}

float ComputeHudScale(const D2D1_RECT_F& monRect) noexcept {
    const float h = std::max(1.0f, monRect.bottom - monRect.top);
    return std::clamp(h / 1080.0f, 0.85f, 1.85f);
}

bool PtInF(float x, float y, const D2D1_RECT_F& r) noexcept {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

}  // namespace

void WeatherEngine::SetLiveWeatherSummary(const wchar_t* text) noexcept {
    if (text && text[0] != L'\0') {
        wcsncpy_s(liveWeatherSummary_, text, _TRUNCATE);
    } else {
        liveWeatherSummary_[0] = L'\0';
    }
}

void WeatherEngine::ReleaseWallpaperResource() noexcept {
    wallpaperBitmap_.Reset();
    wallpaperDeviceGen_ = 0;
    wallpaperLoadAttempted_ = false;
}

bool WeatherEngine::EnsureHudTextResources() noexcept {
    if (fmtWidgetTime_ && fmtWidgetMeta_ && fmtWidgetMedia_ &&
        fmtZenTime_ && fmtZenPhase_ && fmtZenMeta_ && fmtZenDock_) {
        return true;
    }
    if (!hudDwriteFactory_) {
        if (FAILED(DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(hudDwriteFactory_.ReleaseAndGetAddressOf())))) {
            return false;
        }
    }

    auto makeFmt = [&](ComPtr<IDWriteTextFormat>& out, float size, DWRITE_FONT_WEIGHT weight,
                       DWRITE_TEXT_ALIGNMENT hAlign, DWRITE_PARAGRAPH_ALIGNMENT vAlign) -> bool {
        HRESULT hr = hudDwriteFactory_->CreateTextFormat(
            L"Segoe UI Variable Display",
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            size,
            L"",
            out.ReleaseAndGetAddressOf());
        if (FAILED(hr) || !out) {
            hr = hudDwriteFactory_->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                weight,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                size,
                L"",
                out.ReleaseAndGetAddressOf());
        }
        if (FAILED(hr) || !out) return false;
        out->SetTextAlignment(hAlign);
        out->SetParagraphAlignment(vAlign);
        out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return true;
    };

    const bool ok =
        makeFmt(fmtWidgetTime_,  54.0f, DWRITE_FONT_WEIGHT_EXTRA_LIGHT, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR) &&
        makeFmt(fmtWidgetMeta_,  13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR) &&
        makeFmt(fmtWidgetMedia_, 13.0f, DWRITE_FONT_WEIGHT_NORMAL,      DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
        makeFmt(fmtZenTime_,    124.0f, DWRITE_FONT_WEIGHT_EXTRA_LIGHT, DWRITE_TEXT_ALIGNMENT_CENTER,  DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
        makeFmt(fmtZenPhase_,    13.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,   DWRITE_TEXT_ALIGNMENT_CENTER,  DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
        makeFmt(fmtZenMeta_,     14.0f, DWRITE_FONT_WEIGHT_NORMAL,      DWRITE_TEXT_ALIGNMENT_CENTER,  DWRITE_PARAGRAPH_ALIGNMENT_CENTER) &&
        makeFmt(fmtZenDock_,     12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD,   DWRITE_TEXT_ALIGNMENT_CENTER,  DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    if (ok) {
        auto applyEllipsis = [&](IDWriteTextFormat* fmt) noexcept {
            if (!fmt) return;
            ComPtr<IDWriteInlineObject> ellipsis;
            if (SUCCEEDED(hudDwriteFactory_->CreateEllipsisTrimmingSign(fmt, ellipsis.ReleaseAndGetAddressOf())) && ellipsis) {
                constexpr DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                fmt->SetTrimming(&trim, ellipsis.Get());
            }
        };
        applyEllipsis(fmtWidgetMeta_.Get());
        applyEllipsis(fmtWidgetMedia_.Get());
        applyEllipsis(fmtZenMeta_.Get());
    }
    return ok;
}

bool WeatherEngine::EnsureWallpaperBitmap(ID2D1DeviceContext* ctx, uint32_t deviceGeneration) noexcept {
    if (!ctx) return false;
    if (wallpaperBitmap_ && wallpaperDeviceGen_ == deviceGeneration) {
        return true;
    }
    if (wallpaperLoadAttempted_ && wallpaperDeviceGen_ == deviceGeneration) {
        return false;
    }
    wallpaperBitmap_.Reset();
    wallpaperDeviceGen_ = deviceGeneration;
    wallpaperLoadAttempted_ = true;

    wchar_t path[MAX_PATH]{};
    if (!QueryCurrentWallpaperPath(path, std::size(path))) {
        return false;
    }

    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            __uuidof(IWICImagingFactory),
            reinterpret_cast<void**>(wic.ReleaseAndGetAddressOf()))) || !wic) {
        return false;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromFilename(
            path,
            nullptr,
            GENERIC_READ,
            WICDecodeMetadataCacheOnDemand,
            decoder.ReleaseAndGetAddressOf())) || !decoder) {
        return false;
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.ReleaseAndGetAddressOf())) || !frame) {
        return false;
    }

    // Clamp massive 8K wallpapers down to <= 3840x2160 during decode to keep VRAM minimal and crisp!
    UINT srcW = 0, srcH = 0;
    frame->GetSize(&srcW, &srcH);
    ComPtr<IWICBitmapSource> source(frame.Get());
    if (srcW > 3840u || srcH > 2160u) {
        const float scale = std::min(3840.0f / static_cast<float>(srcW), 2160.0f / static_cast<float>(srcH));
        const UINT dstW = std::max<UINT>(1u, static_cast<UINT>(static_cast<float>(srcW) * scale));
        const UINT dstH = std::max<UINT>(1u, static_cast<UINT>(static_cast<float>(srcH) * scale));
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic->CreateBitmapScaler(scaler.ReleaseAndGetAddressOf())) && scaler &&
            SUCCEEDED(scaler->Initialize(frame.Get(), dstW, dstH, WICBitmapInterpolationModeFant))) {
            source = ComPtr<IWICBitmapSource>(scaler.Get());
        }
    }

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(conv.ReleaseAndGetAddressOf())) || !conv ||
        FAILED(conv->Initialize(
            source.Get(),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0f,
            WICBitmapPaletteTypeCustom))) {
        return false;
    }

    D2D1_BITMAP_PROPERTIES1 bp{};
    bp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    bp.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    bp.dpiX = 96.0f;
    bp.dpiY = 96.0f;
    if (FAILED(ctx->CreateBitmapFromWicBitmap(conv.Get(), &bp, wallpaperBitmap_.ReleaseAndGetAddressOf()))) {
        wallpaperBitmap_.Reset();
        return false;
    }
    return true;
}

void WeatherEngine::RenderDesktopWidget(
    ID2D1Factory1* factory,
    ID2D1DeviceContext* ctx,
    const VirtualScreenBounds& screenBounds) noexcept {
    if (!factory || !ctx || !fxBrush_ || !settings_.desktopWidget) {
        return;
    }
    if (!settings_.widgetShowClock && !settings_.widgetShowMedia) {
        return;
    }
    if (!EnsureHudTextResources()) {
        return;
    }

    const float originX = static_cast<float>(screenBounds.left);
    const float originY = static_cast<float>(screenBounds.top);
    float workL = 0.0f;
    float workT = 0.0f;
    float workR = static_cast<float>(screenBounds.width);
    float workB = static_cast<float>(screenBounds.height);
    if (hasPrimaryWorkArea_) {
        workL = static_cast<float>(primaryWorkArea_.left) - originX;
        workT = static_cast<float>(primaryWorkArea_.top) - originY;
        workR = static_cast<float>(primaryWorkArea_.right) - originX;
        workB = static_cast<float>(primaryWorkArea_.bottom) - originY;
    } else if (hasMonitorClip_) {
        workL = static_cast<float>(monitorClipRect_.left) - originX;
        workT = static_cast<float>(monitorClipRect_.top) - originY;
        workR = static_cast<float>(monitorClipRect_.right) - originX;
        workB = static_cast<float>(monitorClipRect_.bottom) - originY;
    }

    const bool isCompact = (settings_.widgetStyle == DesktopWidgetStyle::Compact);
    const bool isMinimal = (settings_.widgetStyle == DesktopWidgetStyle::Minimal);
    const float kWidgetW = isCompact ? 356.0f : 360.0f;
    const float kWidgetH = isCompact ? 76.0f : (isMinimal ? 96.0f : 128.0f);
    constexpr float kPadX = 36.0f;
    constexpr float kPadY = 30.0f;
    const D2D1_RECT_F targetMon = ComputeTargetMonitorLocalRect(
        screenBounds, hasMonitorClip_, monitorClipRect_, hasCachedPrimaryMon_, cachedPrimaryMonitorRect_, hasPrimaryWorkArea_, primaryWorkArea_);
    const float uiScale = ComputeHudScale(targetMon);

    float anchorX = workL + kPadX * uiScale;
    float anchorY = workT + kPadY * uiScale;
    float drawX = anchorX;
    float drawY = anchorY;
    D2D1_RECT_F widgetBounds = D2D1::RectF(
        anchorX - 12.0f * uiScale,
        anchorY - 8.0f * uiScale,
        anchorX + (kWidgetW + 12.0f) * uiScale,
        anchorY + (kWidgetH + 8.0f) * uiScale);
    DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING;
    if (settings_.widgetPos == DesktopWidgetPos::TopCenter) {
        anchorX = 0.5f * (workL + workR);
        anchorY = workT + kPadY * uiScale;
        drawX = anchorX - 0.5f * kWidgetW;
        drawY = anchorY;
        widgetBounds = D2D1::RectF(
            anchorX - (0.5f * kWidgetW + 12.0f) * uiScale,
            anchorY - 8.0f * uiScale,
            anchorX + (0.5f * kWidgetW + 12.0f) * uiScale,
            anchorY + (kWidgetH + 8.0f) * uiScale);
        align = DWRITE_TEXT_ALIGNMENT_CENTER;
    } else if (settings_.widgetPos == DesktopWidgetPos::TopRight) {
        anchorX = workR - kPadX * uiScale;
        anchorY = workT + kPadY * uiScale;
        drawX = anchorX - kWidgetW;
        drawY = anchorY;
        widgetBounds = D2D1::RectF(
            anchorX - (kWidgetW + 12.0f) * uiScale,
            anchorY - 8.0f * uiScale,
            anchorX + 12.0f * uiScale,
            anchorY + (kWidgetH + 8.0f) * uiScale);
        align = DWRITE_TEXT_ALIGNMENT_TRAILING;
    } else if (settings_.widgetPos == DesktopWidgetPos::BottomLeft) {
        anchorX = workL + kPadX * uiScale;
        anchorY = workB - kPadY * uiScale;
        drawX = anchorX;
        drawY = anchorY - kWidgetH;
        widgetBounds = D2D1::RectF(
            anchorX - 12.0f * uiScale,
            anchorY - (kWidgetH + 8.0f) * uiScale,
            anchorX + (kWidgetW + 12.0f) * uiScale,
            anchorY + 8.0f * uiScale);
        align = DWRITE_TEXT_ALIGNMENT_LEADING;
    }

    bool fullyOccluded = false;
    const bool pushedMask = PushDesktopOnlyOcclusionLayer(factory, ctx, screenBounds, widgetBounds, &fullyOccluded);
    if (fullyOccluded) {
        return;
    }

    fmtWidgetTime_->SetTextAlignment(align);
    fmtWidgetMeta_->SetTextAlignment(align);
    fmtWidgetMedia_->SetTextAlignment(align);

    const bool tr = IsTurkishUi(settings_.uiLanguage);
    const float masterOpa = std::clamp(settings_.particleOpacity, 0.45f, 1.0f);
    ctx->SetTransform(D2D1::Matrix3x2F::Scale(uiScale, uiScale, D2D1::Point2F(anchorX, anchorY)));

    auto drawShadowedText = [&](const wchar_t* txt, IDWriteTextFormat* fmt, const D2D1_RECT_F& r, const D2D1_COLOR_F& col) {
        const UINT32 len = static_cast<UINT32>(std::wcslen(txt));
        if (len == 0) return;
        fxBrush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, col.a * 0.48f));
        ctx->DrawTextW(txt, len, fmt, D2D1::RectF(r.left, r.top + 1.5f, r.right, r.bottom + 1.5f), fxBrush_.Get(),
                       D2D1_DRAW_TEXT_OPTIONS_CLIP);
        fxBrush_->SetColor(col);
        ctx->DrawTextW(txt, len, fmt, r, fxBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };

    float curY = drawY;
    const SYSTEMTIME& st = (cachedHudLocalTime_.wYear != 0) ? cachedHudLocalTime_ : [&]() -> const SYSTEMTIME& {
        GetLocalTime(&cachedHudLocalTime_);
        return cachedHudLocalTime_;
    }();
    static constexpr const wchar_t* kDaysEn[7] = {L"SUN", L"MON", L"TUE", L"WED", L"THU", L"FRI", L"SAT"};
    static constexpr const wchar_t* kDaysTr[7] = {L"PAZ", L"PZT", L"SAL", L"ÇAR", L"PER", L"CUM", L"CMT"};
    static constexpr const wchar_t* kMonEn[12] = {L"JAN", L"FEB", L"MAR", L"APR", L"MAY", L"JUN", L"JUL", L"AUG", L"SEP", L"OCT", L"NOV", L"DEC"};
    static constexpr const wchar_t* kMonTr[12] = {L"OCA", L"ŞUB", L"MAR", L"NİS", L"MAY", L"HAZ", L"TEM", L"AĞU", L"EYL", L"EKİ", L"KAS", L"ARA"};
    const wchar_t* dayStr = tr ? kDaysTr[st.wDayOfWeek % 7] : kDaysEn[st.wDayOfWeek % 7];
    const wchar_t* monStr = tr ? kMonTr[(st.wMonth >= 1 && st.wMonth <= 12) ? (st.wMonth - 1) : 0]
                               : kMonEn[(st.wMonth >= 1 && st.wMonth <= 12) ? (st.wMonth - 1) : 0];
    wchar_t timeBuf[16]{};
    swprintf_s(timeBuf, L"%02u:%02u", st.wHour, st.wMinute);
    wchar_t metaBuf[128]{};
    if (settings_.liveWeather && liveWeatherSummary_[0] != L'\0') {
        swprintf_s(metaBuf, L"%s  %u %s   ·   %s", dayStr, st.wDay, monStr, liveWeatherSummary_);
    } else {
        swprintf_s(metaBuf, L"%s  %u %s", dayStr, st.wDay, monStr);
    }
    wchar_t trackBuf[180]{};
    const bool showMediaLine = settings_.widgetShowMedia && mediaFadeAlpha_ > 0.02f && mediaNowPlaying_.title[0] != L'\0';
    if (showMediaLine) {
        if (mediaNowPlaying_.artist[0] != L'\0') {
            swprintf_s(trackBuf, L"%s  %s — %s",
                       mediaNowPlaying_.playing ? L"♪" : L"⏸",
                       mediaNowPlaying_.title,
                       mediaNowPlaying_.artist);
        } else {
            swprintf_s(trackBuf, L"%s  %s",
                       mediaNowPlaying_.playing ? L"♪" : L"⏸",
                       mediaNowPlaying_.title);
        }
    }

    if (isCompact) {
        // Sleek frosted dark pill card: crisp clock left + date/weather & media stacked right
        const D2D1_RECT_F cardR = D2D1::RectF(drawX, drawY, drawX + kWidgetW, drawY + kWidgetH);
        const D2D1_COLOR_F acc = ComputeThemeAccentColor(1.0f);
        fxBrush_->SetColor(D2D1::ColorF(0.06f, 0.065f, 0.08f, 0.56f * masterOpa));
        ctx->FillRoundedRectangle(D2D1::RoundedRect(cardR, 14.0f, 14.0f), fxBrush_.Get());
        fxBrush_->SetColor(D2D1::ColorF(acc.r, acc.g, acc.b, 0.24f * masterOpa));
        ctx->DrawRoundedRectangle(D2D1::RoundedRect(cardR, 14.0f, 14.0f), fxBrush_.Get(), 1.0f);

        fmtWidgetTime_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        fmtWidgetMeta_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        fmtWidgetMedia_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

        if (settings_.widgetShowClock) {
            drawShadowedText(timeBuf, fmtWidgetTime_.Get(), D2D1::RectF(drawX + 14.0f, drawY + 7.0f, drawX + 162.0f, drawY + 68.0f),
                             D2D1::ColorF(0.97f, 0.965f, 0.95f, 0.95f * masterOpa));
            fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f * masterOpa));
            ctx->DrawLine(D2D1::Point2F(drawX + 162.0f, drawY + 16.0f), D2D1::Point2F(drawX + 162.0f, drawY + kWidgetH - 16.0f), fxBrush_.Get(), 1.0f);
            drawShadowedText(metaBuf, fmtWidgetMeta_.Get(),
                             D2D1::RectF(drawX + 174.0f, drawY + (showMediaLine ? 16.0f : 26.0f),
                                         drawX + kWidgetW - 12.0f, drawY + (showMediaLine ? 40.0f : 52.0f)),
                             D2D1::ColorF(0.90f, 0.90f, 0.88f, 0.78f * masterOpa));
            if (showMediaLine) {
                const float a = std::clamp(mediaFadeAlpha_ * masterOpa, 0.0f, 1.0f);
                drawShadowedText(trackBuf, fmtWidgetMedia_.Get(), D2D1::RectF(drawX + 174.0f, drawY + 39.0f, drawX + kWidgetW - 12.0f, drawY + 62.0f),
                                 D2D1::ColorF(0.96f, 0.95f, 0.92f, 0.86f * a));
            }
        } else if (showMediaLine) {
            const float a = std::clamp(mediaFadeAlpha_ * masterOpa, 0.0f, 1.0f);
            drawShadowedText(trackBuf, fmtWidgetMedia_.Get(), D2D1::RectF(drawX + 16.0f, drawY + 24.0f, drawX + kWidgetW - 16.0f, drawY + 52.0f),
                             D2D1::ColorF(0.96f, 0.95f, 0.92f, 0.90f * a));
        }
    } else {
        if (settings_.widgetShowClock) {
            drawShadowedText(timeBuf, fmtWidgetTime_.Get(), D2D1::RectF(drawX, curY, drawX + kWidgetW, curY + 60.0f),
                             D2D1::ColorF(0.97f, 0.965f, 0.95f, 0.95f * masterOpa));
            curY += 62.0f;

            if (!isMinimal) {
                drawShadowedText(metaBuf, fmtWidgetMeta_.Get(), D2D1::RectF(drawX, curY, drawX + kWidgetW, curY + 22.0f),
                                 D2D1::ColorF(0.90f, 0.90f, 0.88f, 0.72f * masterOpa));
                curY += 26.0f;
            }
        }

        // Discreet SMTC Now Playing line (fades in smoothly when media is active!)
        if (showMediaLine) {
            const float a = std::clamp(mediaFadeAlpha_ * masterOpa, 0.0f, 1.0f);
            drawShadowedText(trackBuf, fmtWidgetMedia_.Get(), D2D1::RectF(drawX, curY, drawX + kWidgetW, curY + 24.0f),
                             D2D1::ColorF(0.96f, 0.95f, 0.92f, 0.84f * a));
        }
    }

    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
    if (pushedMask) {
        ctx->PopLayer();
    }
}

void WeatherEngine::RenderZenWallpaperBackdrop(
    ID2D1DeviceContext* ctx,
    uint32_t deviceGeneration,
    const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || !fxBrush_) return;

    const D2D1_RECT_F fullRect = D2D1::RectF(0.0f, 0.0f, static_cast<float>(screenBounds.width), static_cast<float>(screenBounds.height));
    const D2D1_RECT_F monRect = ComputeTargetMonitorLocalRect(
        screenBounds, hasMonitorClip_, monitorClipRect_, hasCachedPrimaryMon_, cachedPrimaryMonitorRect_, hasPrimaryWorkArea_, primaryWorkArea_);
    const bool hasWallpaper = EnsureWallpaperBitmap(ctx, deviceGeneration) && wallpaperBitmap_;
    const bool wallpaperCoversAll = hasWallpaper &&
                                    monRect.left <= fullRect.left + 1.0f && monRect.top <= fullRect.top + 1.0f &&
                                    monRect.right >= fullRect.right - 1.0f && monRect.bottom >= fullRect.bottom - 1.0f;
    if (!wallpaperCoversAll) {
        // Warm obsidian base only when wallpaper is missing or doesn't span all monitors (avoids 100% redundant fill!)
        fxBrush_->SetColor(D2D1::ColorF(0.045f, 0.045f, 0.052f, 1.0f));
        ctx->FillRectangle(fullRect, fxBrush_.Get());
    }

    if (hasWallpaper) {
        const D2D1_SIZE_F bmpSz = wallpaperBitmap_->GetSize();
        const float monW = std::max(1.0f, monRect.right - monRect.left);
        const float monH = std::max(1.0f, monRect.bottom - monRect.top);
        if (bmpSz.width > 1.0f && bmpSz.height > 1.0f) {
            // Aspect-Fill (exact Windows "Fill" wallpaper framing with zero distortion)
            const float scale = std::max(monW / bmpSz.width, monH / bmpSz.height);
            const float cropW = monW / scale;
            const float cropH = monH / scale;
            const float srcX = 0.5f * (bmpSz.width - cropW);
            const float srcY = 0.5f * (bmpSz.height - cropH);
            const D2D1_RECT_F srcRect = D2D1::RectF(srcX, srcY, srcX + cropW, srcY + cropH);
            ctx->DrawBitmap(wallpaperBitmap_.Get(), monRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, srcRect);
        }
    }

    // Optional calm contrast veil (keeps typography razor-legible on bright wallpapers without looking muddy)
    const float scrimAlpha = settings_.zenDimWallpaper ? 0.42f : 0.14f;
    fxBrush_->SetColor(D2D1::ColorF(0.04f, 0.042f, 0.052f, scrimAlpha));
    ctx->FillRectangle(monRect, fxBrush_.Get());
}

D2D1_RECT_F WeatherEngine::ComputeZenDockButtonRect(int btnIndex, const VirtualScreenBounds& screenBounds) const noexcept {
    const D2D1_RECT_F mon = ComputeTargetMonitorLocalRect(
        screenBounds, hasMonitorClip_, monitorClipRect_, hasCachedPrimaryMon_, cachedPrimaryMonitorRect_, hasPrimaryWorkArea_, primaryWorkArea_);
    const float uiScale = ComputeHudScale(mon);
    const float cx = 0.5f * (mon.left + mon.right);
    const float dockW = 356.0f * uiScale;
    const float dockH = 40.0f * uiScale;
    const float dockL = cx - 0.5f * dockW;
    const float dockT = mon.bottom - 76.0f * uiScale;
    const float pad = 4.0f * uiScale;
    const float gap = 4.0f * uiScale;
    const float btnW = (dockW - pad * 2.0f - gap * 3.0f) / 4.0f;
    const float x0 = dockL + pad + static_cast<float>(btnIndex) * (btnW + gap);
    return D2D1::RectF(x0, dockT + pad, x0 + btnW, dockT + dockH - pad);
}

D2D1_RECT_F WeatherEngine::ComputeZenMediaButtonRect(int btnIndex, const VirtualScreenBounds& screenBounds) const noexcept {
    const D2D1_RECT_F mon = ComputeTargetMonitorLocalRect(
        screenBounds, hasMonitorClip_, monitorClipRect_, hasCachedPrimaryMon_, cachedPrimaryMonitorRect_, hasPrimaryWorkArea_, primaryWorkArea_);
    const float uiScale = ComputeHudScale(mon);
    const float cx = 0.5f * (mon.left + mon.right);
    const float barW = 138.0f * uiScale;
    const float barH = 30.0f * uiScale;
    const float barL = cx - 0.5f * barW;
    const float barT = mon.bottom - 114.0f * uiScale;
    const float pad = 3.0f * uiScale;
    const float gap = 3.0f * uiScale;
    const float btnW = (barW - pad * 2.0f - gap * 2.0f) / 3.0f;
    const float x0 = barL + pad + static_cast<float>(btnIndex) * (btnW + gap);
    return D2D1::RectF(x0, barT + pad, x0 + btnW, barT + barH - pad);
}

ZenDockAction WeatherEngine::HitTestZenDock(int localX, int localY, const VirtualScreenBounds& screenBounds) const noexcept {
    if (!pomodoroState_.zenFullscreen || zenDockAlpha_ <= 0.08f) return ZenDockAction::None;
    const float mx = static_cast<float>(localX);
    const float my = static_cast<float>(localY);
    static constexpr ZenDockAction kActions[4] = {
        ZenDockAction::TogglePause, ZenDockAction::Reset, ZenDockAction::Skip, ZenDockAction::Exit
    };
    for (int i = 0; i < 4; ++i) {
        if (PtInF(mx, my, ComputeZenDockButtonRect(i, screenBounds))) {
            return kActions[i];
        }
    }
    if (mediaNowPlaying_.hasSession) {
        static constexpr ZenDockAction kMediaActions[3] = {
            ZenDockAction::MediaPrev, ZenDockAction::MediaPlayPause, ZenDockAction::MediaNext
        };
        for (int i = 0; i < 3; ++i) {
            if (PtInF(mx, my, ComputeZenMediaButtonRect(i, screenBounds))) {
                return kMediaActions[i];
            }
        }
    }
    return ZenDockAction::None;
}

void WeatherEngine::RenderZenPomodoroHud(
    ID2D1DeviceContext* ctx,
    const VirtualScreenBounds& screenBounds) noexcept {
    if (!ctx || !fxBrush_ || !EnsureHudTextResources()) {
        return;
    }

    const D2D1_RECT_F mon = ComputeTargetMonitorLocalRect(
        screenBounds, hasMonitorClip_, monitorClipRect_, hasCachedPrimaryMon_, cachedPrimaryMonitorRect_, hasPrimaryWorkArea_, primaryWorkArea_);
    const float uiScale = ComputeHudScale(mon);
    const float cx = 0.5f * (mon.left + mon.right);
    const float cy = 0.5f * (mon.top + mon.bottom) - 18.0f * uiScale;
    const bool tr = IsTurkishUi(settings_.uiLanguage);

    ctx->SetTransform(D2D1::Matrix3x2F::Scale(uiScale, uiScale, D2D1::Point2F(cx, cy)));

    auto drawShadowedCenter = [&](const wchar_t* txt, IDWriteTextFormat* fmt, const D2D1_RECT_F& r, const D2D1_COLOR_F& col) {
        const UINT32 len = static_cast<UINT32>(std::wcslen(txt));
        if (len == 0) return;
        fxBrush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, col.a * 0.42f));
        ctx->DrawTextW(txt, len, fmt, D2D1::RectF(r.left, r.top + 2.0f, r.right, r.bottom + 2.0f), fxBrush_.Get());
        fxBrush_->SetColor(col);
        ctx->DrawTextW(txt, len, fmt, r, fxBrush_.Get());
    };

    // 0. Optional serene 4-4-4-4 Box Breathing Pacer halo during Zen Break phases
    const bool showBreathing = settings_.zenBreathingPacer && (pomodoroState_.phase != PomodoroPhase::Focus);
    const wchar_t* breathCue = nullptr;
    if (showBreathing) {
        const float cycle = std::fmod(breathingPhaseSec_, 16.0f);
        float expand = 0.0f;
        if (cycle < 4.0f) {
            const float u = cycle / 4.0f;
            expand = u * u * (3.0f - 2.0f * u);
            breathCue = tr ? L"NEFES AL  ·  4s" : L"INHALE  ·  4s";
        } else if (cycle < 8.0f) {
            expand = 1.0f;
            breathCue = tr ? L"TUT  ·  4s" : L"HOLD  ·  4s";
        } else if (cycle < 12.0f) {
            const float u = 1.0f - (cycle - 8.0f) / 4.0f;
            expand = u * u * (3.0f - 2.0f * u);
            breathCue = tr ? L"NEFES VER  ·  4s" : L"EXHALE  ·  4s";
        } else {
            expand = 0.0f;
            breathCue = tr ? L"DİNLEN  ·  4s" : L"REST  ·  4s";
        }
        const D2D1_COLOR_F acc = ComputeThemeAccentColor(1.0f);
        const float ringR = 148.0f + expand * 54.0f;
        fxBrush_->SetColor(D2D1::ColorF(acc.r, acc.g, acc.b, 0.06f + 0.08f * expand));
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), ringR, ringR), fxBrush_.Get());
        fxBrush_->SetColor(D2D1::ColorF(acc.r, acc.g, acc.b, 0.24f + 0.26f * expand));
        ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), ringR, ringR), fxBrush_.Get(), 1.5f);
        fxBrush_->SetColor(D2D1::ColorF(0.96f, 0.96f, 0.94f, 0.14f + 0.16f * expand));
        ctx->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), ringR - 14.0f, ringR - 14.0f), fxBrush_.Get(), 1.0f);
    }

    // 1. Tracked uppercase micro phase label (e.g. "DEEP FOCUS  ·  01 / 04")
    const int sessNum = std::clamp((pomodoroState_.completedSessions % 4) + 1, 1, 4);
    wchar_t phaseBuf[64]{};
    if (pomodoroState_.phase == PomodoroPhase::Focus) {
        swprintf_s(phaseBuf, Tr(tr, L"DEEP FOCUS   ·   0%d / 04", L"DERİN ODAK   ·   0%d / 04"), sessNum);
    } else if (pomodoroState_.phase == PomodoroPhase::ShortBreak) {
        wcsncpy_s(phaseBuf, Tr(tr, L"SHORT BREAK", L"KISA MOLA"), _TRUNCATE);
    } else {
        wcsncpy_s(phaseBuf, Tr(tr, L"LONG BREAK", L"UZUN MOLA"), _TRUNCATE);
    }
    drawShadowedCenter(phaseBuf, fmtZenPhase_.Get(), D2D1::RectF(cx - 260.0f, cy - 104.0f, cx + 260.0f, cy - 78.0f),
                       D2D1::ColorF(0.95f, 0.94f, 0.91f, 0.68f));

    // 2. Editorial ultra-light hairline timer numerals ("24 : 58")
    const int rem = std::max(0, pomodoroState_.remainingSec);
    const int mm = rem / 60;
    const int ss = rem % 60;
    const bool colonPulse = (!pomodoroState_.active || pomodoroState_.paused) || ((static_cast<int>(simTime_ * 2.0f) & 1) == 0);
    wchar_t clockBuf[24]{};
    swprintf_s(clockBuf, colonPulse ? L"%02d : %02d" : L"%02d   %02d", mm, ss);
    drawShadowedCenter(clockBuf, fmtZenTime_.Get(), D2D1::RectF(cx - 320.0f, cy - 72.0f, cx + 320.0f, cy + 68.0f),
                       D2D1::ColorF(0.98f, 0.975f, 0.96f, 0.96f));

    // 3. Razor-thin 2px progress track underneath
    const float barW = 248.0f;
    const float barL = cx - 0.5f * barW;
    const float barY = cy + 78.0f;
    const float progress = (pomodoroState_.totalSec > 0)
                               ? std::clamp(1.0f - (static_cast<float>(rem) / static_cast<float>(pomodoroState_.totalSec)), 0.0f, 1.0f)
                               : 0.0f;
    fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f));
    ctx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(barL, barY, barL + barW, barY + 2.0f), 1.0f, 1.0f), fxBrush_.Get());
    if (progress > 0.002f) {
        fxBrush_->SetColor(D2D1::ColorF(0.97f, 0.96f, 0.92f, 0.88f));
        ctx->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(barL, barY, barL + barW * progress, barY + 2.0f), 1.0f, 1.0f), fxBrush_.Get());
    }

    // 4. Delicate 4-session cycle dots (keep all 4 lit during Long Break!)
    const int doneDots = (pomodoroState_.phase == PomodoroPhase::LongBreak) ? 4 : (pomodoroState_.completedSessions % 4);
    for (int d = 0; d < 4; ++d) {
        const float dx = cx + (static_cast<float>(d) - 1.5f) * 16.0f;
        const float dy = barY + 22.0f;
        const bool filled = (d < doneDots) || (d == doneDots && pomodoroState_.active && pomodoroState_.phase == PomodoroPhase::Focus);
        fxBrush_->SetColor(D2D1::ColorF(0.97f, 0.96f, 0.92f, filled ? 0.85f : 0.24f));
        ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dx, dy), filled ? 3.0f : 2.2f, filled ? 3.0f : 2.2f), fxBrush_.Get());
    }

    // 5. Breathing cue (Break) or subtle daily focus stats + Discreet SMTC Now Playing track underneath
    float metaY = barY + 42.0f;
    if (breathCue) {
        const D2D1_COLOR_F acc = ComputeThemeAccentColor(0.86f);
        drawShadowedCenter(breathCue, fmtZenPhase_.Get(), D2D1::RectF(cx - 260.0f, metaY, cx + 260.0f, metaY + 22.0f), acc);
        metaY += 26.0f;
    } else if (settings_.focusTodayMinutes > 0u || settings_.focusStreakDays > 0u) {
        wchar_t statBuf[96]{};
        if (settings_.focusStreakDays > 0u) {
            swprintf_s(statBuf,
                       tr ? L"Bugün %u dk  ·  %u gün seri" : L"Today %um  ·  %ud streak",
                       settings_.focusTodayMinutes,
                       settings_.focusStreakDays);
        } else {
            swprintf_s(statBuf,
                       tr ? L"Bugün %u dk odak" : L"Today %um focused",
                       settings_.focusTodayMinutes);
        }
        drawShadowedCenter(statBuf, fmtZenMeta_.Get(), D2D1::RectF(cx - 260.0f, metaY, cx + 260.0f, metaY + 22.0f),
                           D2D1::ColorF(0.92f, 0.91f, 0.88f, 0.52f));
        metaY += 24.0f;
    }

    if (mediaFadeAlpha_ > 0.02f && mediaNowPlaying_.title[0] != L'\0') {
        wchar_t npBuf[180]{};
        if (mediaNowPlaying_.artist[0] != L'\0') {
            swprintf_s(npBuf, L"♪  %s — %s", mediaNowPlaying_.title, mediaNowPlaying_.artist);
        } else {
            swprintf_s(npBuf, L"♪  %s", mediaNowPlaying_.title);
        }
        drawShadowedCenter(npBuf, fmtZenMeta_.Get(), D2D1::RectF(cx - 320.0f, metaY, cx + 320.0f, metaY + 24.0f),
                           D2D1::ColorF(0.95f, 0.94f, 0.91f, 0.62f * mediaFadeAlpha_));
    }

    // 6. Auto-hiding Ghost Control Dock + Floating SMTC Media Controls (appears smoothly on mouse move!)
    if (zenDockAlpha_ > 0.015f) {
        ctx->SetTransform(D2D1::Matrix3x2F::Scale(uiScale, uiScale, D2D1::Point2F(cx, mon.bottom)));

        if (mediaNowPlaying_.hasSession) {
            const float mediaBarW = 138.0f;
            const float mediaBarH = 30.0f;
            const float mediaBarL = cx - 0.5f * mediaBarW;
            const float mediaBarT = mon.bottom - 114.0f;
            const D2D1_RECT_F barR = D2D1::RectF(mediaBarL, mediaBarT, mediaBarL + mediaBarW, mediaBarT + mediaBarH);
            fxBrush_->SetColor(D2D1::ColorF(0.08f, 0.085f, 0.10f, 0.74f * zenDockAlpha_));
            ctx->FillRoundedRectangle(D2D1::RoundedRect(barR, 10.0f, 10.0f), fxBrush_.Get());
            fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.12f * zenDockAlpha_));
            ctx->DrawRoundedRectangle(D2D1::RoundedRect(barR, 10.0f, 10.0f), fxBrush_.Get(), 1.0f);

            const wchar_t* mLabels[3] = {L"⏮", mediaNowPlaying_.playing ? L"⏸" : L"▶", L"⏭"};
            constexpr float mPad = 3.0f;
            constexpr float mGap = 3.0f;
            const float mBtnW = (mediaBarW - mPad * 2.0f - mGap * 2.0f) / 3.0f;
            for (int i = 0; i < 3; ++i) {
                const float x0 = mediaBarL + mPad + static_cast<float>(i) * (mBtnW + mGap);
                const D2D1_RECT_F brLocal = D2D1::RectF(x0, mediaBarT + mPad, x0 + mBtnW, mediaBarT + mediaBarH - mPad);
                const D2D1_RECT_F brHit = ComputeZenMediaButtonRect(i, screenBounds);
                const bool hov = (zenDockAlpha_ > 0.08f) &&
                                 PtInF(static_cast<float>(zenCursorX_), static_cast<float>(zenCursorY_), brHit);
                if (hov) {
                    fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f * zenDockAlpha_));
                    ctx->FillRoundedRectangle(D2D1::RoundedRect(brLocal, 7.0f, 7.0f), fxBrush_.Get());
                }
                fxBrush_->SetColor(D2D1::ColorF(0.96f, 0.96f, 0.94f, (hov ? 0.98f : 0.80f) * zenDockAlpha_));
                ctx->DrawTextW(mLabels[i], static_cast<UINT32>(std::wcslen(mLabels[i])), fmtZenDock_.Get(), brLocal, fxBrush_.Get());
            }
        }
        const float dockW = 356.0f;
        const float dockH = 40.0f;
        const float dockL = cx - 0.5f * dockW;
        const float dockT = mon.bottom - 76.0f;
        const D2D1_RECT_F dockR = D2D1::RectF(dockL, dockT, dockL + dockW, dockT + dockH);

        fxBrush_->SetColor(D2D1::ColorF(0.08f, 0.085f, 0.10f, 0.78f * zenDockAlpha_));
        ctx->FillRoundedRectangle(D2D1::RoundedRect(dockR, 12.0f, 12.0f), fxBrush_.Get());
        fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f * zenDockAlpha_));
        ctx->DrawRoundedRectangle(D2D1::RoundedRect(dockR, 12.0f, 12.0f), fxBrush_.Get(), 1.0f);

        const bool isRunning = pomodoroState_.active && !pomodoroState_.paused;
        const wchar_t* labels[4] = {
            isRunning ? Tr(tr, L"⏸ Pause", L"⏸ Duraklat") : Tr(tr, L"▶ Start", L"▶ Başlat"),
            Tr(tr, L"↺ Reset", L"↺ Sıfırla"),
            Tr(tr, L"⏭ Skip",  L"⏭ Geç"),
            Tr(tr, L"✕ Esc",   L"✕ Çık")
        };
        constexpr float pad = 4.0f;
        constexpr float gap = 4.0f;
        const float btnW = (dockW - pad * 2.0f - gap * 3.0f) / 4.0f;
        for (int i = 0; i < 4; ++i) {
            const float x0 = dockL + pad + static_cast<float>(i) * (btnW + gap);
            const D2D1_RECT_F brLocal = D2D1::RectF(x0, dockT + pad, x0 + btnW, dockT + dockH - pad);
            const D2D1_RECT_F brHit = ComputeZenDockButtonRect(i, screenBounds);
            const bool hov = (zenDockAlpha_ > 0.08f) &&
                             PtInF(static_cast<float>(zenCursorX_), static_cast<float>(zenCursorY_), brHit);
            if (hov || i == 0) {
                fxBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, (hov ? 0.16f : 0.07f) * zenDockAlpha_));
                ctx->FillRoundedRectangle(D2D1::RoundedRect(brLocal, 8.0f, 8.0f), fxBrush_.Get());
            }
            fxBrush_->SetColor(D2D1::ColorF(0.96f, 0.96f, 0.94f, (hov ? 0.98f : 0.82f) * zenDockAlpha_));
            ctx->DrawTextW(labels[i], static_cast<UINT32>(std::wcslen(labels[i])), fmtZenDock_.Get(), brLocal, fxBrush_.Get());
        }
    }
    ctx->SetTransform(D2D1::Matrix3x2F::Identity());
}

}  // namespace rime
