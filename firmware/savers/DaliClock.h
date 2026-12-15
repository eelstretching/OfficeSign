#pragma once
//
// A Dali clock: digits that melt into the next one instead of flipping, after
// Steve Capps' original and Jamie Zawinski's xdaliclock. Each digit is kept
// as a few horizontal runs of pixels per row; during a change every run's
// ends slide from where they sit in the old digit to where they sit in the
// new one. Integer maths only, a few hundred runs a frame.
//
// The digits come from a fixed-width BDF font (Spleen, BSD-2-Clause), so any
// size works. DaliFace holds one font's digits and colon as runs, DaliText
// draws a string of them that morphs when it changes, and DaliClock is the
// full-sign HH:MM:SS screensaver.

#include <stdint.h>

#include "Animation.h"
#include "font_common.h"

namespace sign {

/// @brief The digits 0-9 and ':' of a BDF font as runs of lit pixels per row.
class DaliFace {
   public:
    static constexpr int kMaxRuns = 4;
    static constexpr int kGlyphs = 11;  // '0'-'9', then ':'.

    /// @param inkRows How many rows tall to make the digits: 0 keeps the
    /// font's own height; more stretches them (by repeating rows).
    /// @param bold Thickens every stroke by a pixel.
    explicit DaliFace(const bdf_font_t& font, int inkRows = 0, bool bold = false);
    ~DaliFace();
    DaliFace(const DaliFace&) = delete;
    DaliFace& operator=(const DaliFace&) = delete;

    struct Row {
        int8_t n;                 // Runs in this row, 0 to kMaxRuns.
        int8_t x0[kMaxRuns];      // First lit column of each run.
        int8_t x1[kMaxRuns];      // One past the last.
    };

    int advance() const { return adv; }  ///< Pixels from one character to the next.
    int height() const { return h; }     ///< Rows of ink, top of the digits to their foot.
    /// @brief Row r (0 = top) of glyph g, or an empty row if g < 0.
    const Row& row(int g, int r) const;
    /// @brief '0'-'9' -> 0-9, ':' -> 10, anything else -> -1 (drawn blank).
    static int glyphOf(char c);

   private:
    int adv = 0;
    int h = 0;
    Row* table = nullptr;
};

/// @brief A line of DaliFace characters that melts into its new text when
/// show() is given a different string.
class DaliText {
   public:
    static constexpr int kMaxChars = 12;

    /// @brief Sets the text to show; starts a melt if it changed.
    void show(const char* text, uint64_t nowUs);
    /// @brief Draws it with the foot of the digits on row `bottom` (y = 0 is
    /// the bottom of the sign).
    void draw(Canvas* canvas, const DaliFace& face, int x, int bottom, const RGB& color,
              uint64_t nowUs) const;
    /// @brief How long a melt takes.
    void setMeltUs(uint32_t us) { meltUs = us; }

   private:
    char from[kMaxChars + 1] = {};
    char to[kMaxChars + 1] = {};
    uint64_t startUs = 0;
    uint32_t meltUs = 600000;
    bool started = false;
};

/// @brief Screensaver: the time as HH:MM:SS across the whole sign, melting
/// every second, in a colour that drifts slowly round the wheel.
class DaliClock : public Animation {
   public:
    DaliClock(Canvas* canvas, const DaliFace* face);

    int getFPS() override { return 0; }  // Goes by the clock.
    void init() override;
    bool step() override;

   private:
    const DaliFace* face;
    DaliText text;
    uint64_t nowUs = 0;
};

/// @brief Formats the sign's local time as "HH:MM:SS" (buf >= 9 bytes).
void daliTimeString(char* buf, int len);

}  // namespace sign
