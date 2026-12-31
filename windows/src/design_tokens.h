// Exact 1:1 port of Sources/Search/Design.swift (Palette, Greys, Metrics, Spaces, Motion)
// with WCAG 2.1 AA contrast compliance (>= 4.5:1 on Light & Dark) and calm monochrome aesthetics.
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace search_ui {

// Metrics from Design.swift & Side.swift
inline constexpr float kSideWidthDefault = 232.0f;
inline constexpr float kSideWidthMin = 120.0f; // matches Design.swift narrow icon-strip mode
inline constexpr float kSideWidthMax = 420.0f;
inline constexpr float kStripHeight = 44.0f; // sidebar header zone (compacted from 52)
inline constexpr float kTopStripHeight = 40.0f; // tabs-across-top strip: page starts higher (was 52)
inline constexpr float kCompactStripHeight = 36.0f;
inline constexpr float kTopTabHeight = 28.0f;
inline constexpr float kCardGap = 8.0f;
inline constexpr float kCardRadius = 10.0f;
inline constexpr float kSidePadding = 10.0f;
inline constexpr float kRowHeight = 28.0f;
inline constexpr float kRowHeightRoomy = 36.0f;
inline constexpr float kRowGap = 2.0f;
inline constexpr float kRowRadius = 6.0f;
inline constexpr float kGroupHeaderHeight = 24.0f;
inline constexpr float kDoorSize = 26.0f;
inline constexpr float kMarkSize = 16.0f;
inline constexpr float kPinSquare = 34.0f;
inline constexpr float kPinSquareRoomy = 44.0f;
inline constexpr float kPinGap = 4.0f;
inline constexpr float kPinRadius = 9.0f;
inline constexpr float kTitleFontSize = 12.5f;
inline constexpr float kSmallFontSize = 11.0f;
inline constexpr float kMicroFontSize = 10.0f;
inline constexpr float kFootHeight = 38.0f;
inline constexpr float kFindBarHeight = 36.0f;
inline constexpr float kSplitDivider = 6.0f;
inline constexpr float kLoadBarHeight = 2.0f;
inline constexpr float kCaptionButtonWidth = 46.0f;  // standard Windows caption button width
inline constexpr float kCaptionStripHeight = 32.0f;  // frameless caption button row height
inline constexpr float kCaptionReserveWidth = 138.0f; // 3 * kCaptionButtonWidth (min/max/close)

// Motion timing constants (interruptible ease-out, zero bounce, zero idle timers).
namespace motion {
inline constexpr float kHoverMs = 100.0f;       // 80–120 ms hover fade
inline constexpr float kMicroMs = 140.0f;       // 100–180 ms micro-interactions
inline constexpr float kTabSlideMs = 160.0f;    // active tab pill slide
inline constexpr float kPanelMs = 180.0f;       // 150–220 ms sidebar fold / find / toast / overlays
inline constexpr float kPressScale = 0.97f;     // matches Design.swift Motion.give
inline constexpr float kTooltipDelayMs = 450.0f;
inline constexpr float kProgressTauSec = 0.22f;

// Convert duration (ms) to exponential decay time constant (s) reaching ~95% at duration.
inline float expAlpha(float dtSec, float durationMs) noexcept {
    if (durationMs <= 0.0f || dtSec <= 0.0f) return 1.0f;
    float tauSec = (durationMs * 0.001f) / 3.0f;
    return 1.0f - std::exp(-dtSec / tauSec);
}

inline float easeOutCubic(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

// Smooth exponential approach; snaps to target within eps so animations settle cleanly.
inline bool approach(float& value, float target, float dtSec, float durationMs,
                     bool instant = false, float eps = 0.002f) noexcept {
    if (instant || std::fabs(target - value) <= eps) {
        bool changed = (value != target);
        value = target;
        (void)changed;
        return false;
    }
    value += (target - value) * expAlpha(dtSec, durationMs);
    if (std::fabs(target - value) <= eps) {
        value = target;
        return false;
    }
    return true;
}
} // namespace motion

struct RGBA {
    float r, g, b, a;
    D2D1_COLOR_F d2d(float alphaScale = 1.0f) const noexcept {
        return D2D1::ColorF(r, g, b, a * alphaScale);
    }
    COLORREF rgb() const noexcept {
        auto byte = [](float v) { return (BYTE)std::clamp((int)std::lround(v * 255.0f), 0, 255); };
        return RGB(byte(r), byte(g), byte(b));
    }
};

inline constexpr RGBA grey(float v, float a = 1.0f) noexcept { return {v, v, v, a}; }
inline constexpr RGBA rgba(float r, float g, float b, float a = 1.0f) noexcept { return {r, g, b, a}; }

inline constexpr RGBA blend(RGBA base, RGBA over) noexcept {
    float inv = 1.0f - over.a;
    return {
        base.r * inv + over.r * over.a,
        base.g * inv + over.g * over.a,
        base.b * inv + over.b * over.a,
        1.0f
    };
}

// WCAG 2.1 contrast helpers (useful in tests & runtime contrast checks).
inline float linearChannel(float c) noexcept {
    c = std::clamp(c, 0.0f, 1.0f);
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

inline float relativeLuminance(RGBA c) noexcept {
    return 0.2126f * linearChannel(c.r) + 0.7152f * linearChannel(c.g) + 0.0722f * linearChannel(c.b);
}

inline float contrastRatio(RGBA a, RGBA b) noexcept {
    float la = relativeLuminance(a);
    float lb = relativeLuminance(b);
    float hi = (std::max)(la, lb);
    float lo = (std::min)(la, lb);
    return (hi + 0.05f) / (lo + 0.05f);
}

// Spaces.colours from Sources/Search/Spaces.swift (also reused for Tab Groups & Profiles).
inline constexpr RGBA kSpaceColours[6] = {
    {0.42f, 0.44f, 0.49f, 1.0f}, // 0 neutral slate
    {0.23f, 0.48f, 0.92f, 1.0f}, // 1 blue
    {0.16f, 0.60f, 0.40f, 1.0f}, // 2 green
    {0.88f, 0.50f, 0.12f, 1.0f}, // 3 orange
    {0.84f, 0.27f, 0.34f, 1.0f}, // 4 red
    {0.56f, 0.34f, 0.86f, 1.0f}, // 5 violet
};

struct Theme {
    bool dark = false;
    bool highContrast = false;
    // Palette.NS pairs
    RGBA ground;
    RGBA ink;
    RGBA muted;
    RGBA faint;
    RGBA hairline;
    RGBA wash;
    RGBA hover;
    RGBA press;
    RGBA frame;
    RGBA safe;
    RGBA unsafe;
    // Greys.frame (composited overlays on frame/chrome)
    RGBA tile;
    RGBA pinLive;
    RGBA markFill;
    RGBA fieldBg;
    RGBA fieldBorder;
    RGBA focusRing;
    RGBA privateTint;
    RGBA danger;
    // Opaque GDI equivalents for native EDIT child
    COLORREF editBg = 0;
    COLORREF editInk = 0;
    COLORREF frameRgb = 0;
    COLORREF groundRgb = 0;
};

inline Theme makeTheme(bool dark, bool highContrast = false, int spaceColor = 0) {
    Theme t{};
    t.dark = dark;
    t.highContrast = highContrast;
    if (highContrast) {
        auto sys = [](int idx) -> RGBA {
            COLORREF c = GetSysColor(idx);
            return {GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, 1.0f};
        };
        t.ground = sys(COLOR_WINDOW);
        t.frame = sys(COLOR_WINDOW);
        t.ink = sys(COLOR_WINDOWTEXT);
        t.muted = sys(COLOR_WINDOWTEXT);
        t.faint = sys(COLOR_GRAYTEXT);
        t.hairline = sys(COLOR_WINDOWTEXT);
        t.wash = sys(COLOR_HIGHLIGHT);
        t.hover = sys(COLOR_BTNFACE);
        t.press = sys(COLOR_HIGHLIGHT);
        t.tile = sys(COLOR_BTNFACE);
        t.pinLive = sys(COLOR_HIGHLIGHT);
        t.markFill = sys(COLOR_BTNFACE);
        t.fieldBg = sys(COLOR_WINDOW);
        t.fieldBorder = sys(COLOR_WINDOWTEXT);
        t.focusRing = sys(COLOR_HIGHLIGHT);
        t.safe = sys(COLOR_WINDOWTEXT);
        t.unsafe = sys(COLOR_WINDOWTEXT);
        t.privateTint = sys(COLOR_HIGHLIGHT);
        t.danger = sys(COLOR_WINDOWTEXT);
    } else if (dark) {
        t.ground = grey(0.11f);
        t.ink = grey(0.93f);
        t.muted = grey(0.62f);      // ~6.36:1 on ground, ~6.94:1 on frame
        t.faint = grey(0.38f);
        t.hairline = rgba(1.0f, 1.0f, 1.0f, 0.10f);
        t.frame = grey(0.075f);
        if (spaceColor > 0 && spaceColor < 6) {
            RGBA c = kSpaceColours[spaceColor];
            c.a = 0.11f;
            t.frame = blend(t.frame, c);
        }
        t.wash = rgba(1.0f, 1.0f, 1.0f, 0.092f);
        t.hover = rgba(1.0f, 1.0f, 1.0f, 0.062f);
        t.press = rgba(1.0f, 1.0f, 1.0f, 0.135f);
        t.tile = rgba(1.0f, 1.0f, 1.0f, 0.045f);
        t.pinLive = rgba(1.0f, 1.0f, 1.0f, 0.13f);
        t.markFill = rgba(1.0f, 1.0f, 1.0f, 0.078f);
        t.fieldBg = rgba(1.0f, 1.0f, 1.0f, 0.055f);
        t.fieldBorder = rgba(1.0f, 1.0f, 1.0f, 0.10f);
        t.focusRing = rgba(1.0f, 1.0f, 1.0f, 0.62f); // >= 6:1 keyboard focus outline
        t.safe = rgba(0.31f, 0.87f, 0.52f, 1.0f);
        t.unsafe = rgba(0.98f, 0.75f, 0.18f, 1.0f);
        t.privateTint = rgba(0.73f, 0.56f, 0.96f, 1.0f);
        t.danger = rgba(0.96f, 0.42f, 0.45f, 1.0f);
    } else {
        // Light theme raised slightly for WCAG 2.1 AA (>= 4.5:1 on frame AND tinted space frames)
        t.ground = grey(1.0f);
        t.ink = grey(0.09f);
        t.muted = grey(0.40f);      // ~5.33:1 on #f4f4f4 frame, ~5.74:1 on #fff ground, >= 4.8:1 tinted
        t.faint = grey(0.62f);
        t.hairline = rgba(0.0f, 0.0f, 0.0f, 0.095f);
        t.frame = grey(0.955f);
        if (spaceColor > 0 && spaceColor < 6) {
            RGBA c = kSpaceColours[spaceColor];
            c.a = 0.065f;
            t.frame = blend(t.frame, c);
        }
        t.wash = rgba(0.0f, 0.0f, 0.0f, 0.068f);
        t.hover = rgba(0.0f, 0.0f, 0.0f, 0.044f);
        t.press = rgba(0.0f, 0.0f, 0.0f, 0.105f);
        t.tile = rgba(0.0f, 0.0f, 0.0f, 0.033f);
        t.pinLive = rgba(0.0f, 0.0f, 0.0f, 0.105f);
        t.markFill = rgba(0.0f, 0.0f, 0.0f, 0.062f);
        t.fieldBg = rgba(0.0f, 0.0f, 0.0f, 0.038f);
        t.fieldBorder = rgba(0.0f, 0.0f, 0.0f, 0.095f);
        t.focusRing = rgba(0.0f, 0.0f, 0.0f, 0.60f); // >= 5.3:1 keyboard focus outline
        t.safe = rgba(0.07f, 0.45f, 0.21f, 1.0f);    // ~5.42:1 on frame
        t.unsafe = rgba(0.64f, 0.28f, 0.02f, 1.0f);  // ~5.52:1 on frame
        t.privateTint = rgba(0.42f, 0.20f, 0.72f, 1.0f); // ~6.87:1 on frame
        t.danger = rgba(0.76f, 0.15f, 0.19f, 1.0f);  // ~5.29:1 on frame
    }
    t.frameRgb = t.frame.rgb();
    t.groundRgb = t.ground.rgb();
    t.editBg = blend(t.frame, t.fieldBg).rgb();
    t.editInk = t.ink.rgb();
    return t;
}

inline std::wstring toCssHex(RGBA c) {
    auto byte = [](float v) { return std::clamp((int)std::lround(v * 255.0f), 0, 255); };
    wchar_t buf[16]{};
    wsprintfW(buf, L"#%02x%02x%02x", byte(c.r), byte(c.g), byte(c.b));
    return buf;
}

// Compatibility struct for older callers
struct Palette { COLORREF ground, ink, muted, faint, hairline, frame, wash, hover, field, markFill; };
inline Palette colors(bool dark) {
    auto t = makeTheme(dark);
    return {t.groundRgb, t.ink.rgb(), t.muted.rgb(), t.faint.rgb(),
            blend(t.frame, t.hairline).rgb(), t.frameRgb,
            blend(t.frame, t.wash).rgb(), blend(t.frame, t.hover).rgb(),
            t.editBg, blend(t.frame, t.markFill).rgb()};
}

} // namespace search_ui
