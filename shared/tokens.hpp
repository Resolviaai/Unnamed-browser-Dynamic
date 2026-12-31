#pragma once

// Platform-independent UI layout metrics and motion constants shared between
// Windows (Direct2D / DirectWrite) and Linux (GTK4 CSS / layout).
// Pure C++20 — zero Win32, Direct2D, GTK, or WebKit includes.
namespace dynamic_browser::tokens {

inline constexpr float kSideWidthDefault = 232.0f;
inline constexpr float kSideWidthMin = 120.0f;
inline constexpr float kSideWidthMax = 420.0f;
inline constexpr float kStripHeight = 44.0f;
inline constexpr float kTopStripHeight = 40.0f;
inline constexpr float kCaptionButtonWidth = 46.0f;
inline constexpr float kCaptionStripHeight = 32.0f;
inline constexpr float kCaptionReserveWidth = 3.0f * kCaptionButtonWidth;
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

namespace motion {
inline constexpr float kHoverMs = 100.0f;
inline constexpr float kMicroMs = 140.0f;
inline constexpr float kTabSlideMs = 160.0f;
inline constexpr float kPanelMs = 180.0f;
inline constexpr float kPressScale = 0.97f;
inline constexpr float kTooltipDelayMs = 450.0f;
} // namespace motion

} // namespace dynamic_browser::tokens
