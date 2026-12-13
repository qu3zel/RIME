#pragma once

#include "types.h"

namespace rime {

// Returns true when Turkish UI strings should be rendered (respects explicit override or Windows OS language).
inline bool IsTurkishUi(UiLanguage lang) noexcept {
    if (lang == UiLanguage::Turkish) {
        return true;
    }
    if (lang == UiLanguage::English) {
        return false;
    }
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_TURKISH;
}

// Zero-allocation bilingual text selector (compile-time literal lookup, zero heap overhead).
inline const wchar_t* Tr(bool tr, const wchar_t* en, const wchar_t* trText) noexcept {
    return tr ? trText : en;
}

}  // namespace rime
