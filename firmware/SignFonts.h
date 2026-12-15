#pragma once

#include "Font.h"

namespace sign {
class DaliFace;
}

/// @brief The sign's fonts, smallest to largest: Spleen (BSD-2-Clause) 5x8,
/// 6x12, 8x16 and 16x32 from PicoLEDs/include. Built once in main() and
/// handed to the clock and meeting screens.
struct SignFonts {
    Font* small = nullptr;  ///< 5x8: caps 6 px tall.
    Font* text = nullptr;   ///< 6x12: caps 8 px tall.
    Font* large = nullptr;  ///< 8x16: caps 10 px tall.
    Font* huge = nullptr;   ///< 16x32: caps 20 px tall; 8 characters fill the sign.
    /// Melting digits (savers/DaliClock.h) for the clock: 8x16, 10 rows,
    /// and 16x32 bold, stretched to 28 rows.
    const sign::DaliFace* daliLarge = nullptr;
    const sign::DaliFace* daliHuge = nullptr;

    /// @brief The first of `first`, `second`, `third` whose rendering of
    /// `s` fits in `maxWidth` pixels (the last one if none fits).
    static Font* fit(const char* s, uint maxWidth, Font* first, Font* second,
                     Font* third = nullptr) {
        if (first->getWidth(s) <= maxWidth) return first;
        if (third == nullptr || second->getWidth(s) <= maxWidth) return second;
        return third;
    }
};
