#pragma once

#include "types.h"

#include <cstddef>
#include <cstdint>

namespace rime {

struct MoodSceneInfo {
    MoodSceneId id;
    const wchar_t* nameEn;
    const wchar_t* nameTr;
    uint32_t dotRgb;
};

// Returns metadata for each of the 6 curated full-package signature Mood Scenes.
const MoodSceneInfo& GetMoodSceneInfo(MoodSceneId id) noexcept;

// Applies a curated Mood Scene (Weather + Physics + FX + Theme + Diorama + Ambient Mix)
// while preserving system/monitor/hotkey/display-mode preferences.
void ApplyMoodScene(MoodSceneId id, AppSettings& s) noexcept;

// Returns the active MoodSceneId if current settings match one of the curated scenes, or MoodSceneId::Count.
MoodSceneId MatchActiveMoodScene(const AppSettings& s) noexcept;

// Encodes the active atmosphere + diorama + theme + ambient DSP mix into a compact,
// CRC16-verified share string prefixed with "RIME1:" (URL-safe Base64, ~46 chars).
bool EncodeSceneCode(const AppSettings& s, wchar_t* outBuf, size_t outCap) noexcept;

// Decodes a "RIME1:..." share code (ignoring leading/trailing whitespace) into `inOutSettings`,
// validating magic version and CRC16 checksum before applying and clamping all fields.
bool DecodeSceneCode(const wchar_t* codeText, AppSettings& inOutSettings) noexcept;

}  // namespace rime
