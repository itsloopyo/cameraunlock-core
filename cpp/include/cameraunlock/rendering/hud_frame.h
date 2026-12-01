#pragma once

#include <cmath>
#include <stdexcept>
#include <string>

#include "cameraunlock/rendering/aim_ndc_projection.h"

namespace cameraunlock::rendering {

// From a point in the drawn picture to a HUD's own units, for any screen shape.
//
// The aim projections give NDC across the drawn picture. A game's crosshair
// lives in its HUD's units, and between the two sit two facts a backend must
// not guess: where the 3D picture sits in the back buffer (the whole of it, or
// a narrower picture between bars), and how the HUD's design rectangle is
// scaled onto the back buffer. Each fact is stated here, so nothing is fitted
// at 16:9 and then wrong on a 32:9 screen.
//
// Back-buffer pixels run x right and y down from the top-left corner, and are
// measured to pixel edges: the back buffer spans 0..width, not the centres
// 0.5..width-0.5. NDC is aim_ndc_projection.h's: x right, y up, -1..1 across
// the drawn picture. Nothing is clamped; a point off the screen maps to where
// it would be.

struct PixelPoint {
    double x = 0, y = 0;
};

struct PixelRect {
    double x = 0, y = 0, width = 0, height = 0;
};

// The back buffer, and the rectangle of it the 3D picture is drawn into.
struct DrawnPicture {
    double backBufferWidth = 0, backBufferHeight = 0;
    PixelRect picture;
};

// The 3D picture fills the back buffer.
inline DrawnPicture FullPicture(double backBufferWidth, double backBufferHeight) {
    return {backBufferWidth, backBufferHeight, {0, 0, backBufferWidth, backBufferHeight}};
}

// How the HUD's design rectangle is placed on the back buffer. Every mode
// centres it; a HUD aligned to a corner or edge is not described here.
enum class HudScaleMode {
    // x and y scaled apart so the design rectangle covers the back buffer
    // exactly (Flash and Scaleform exactFit).
    Stretch,
    // One scale, back buffer height / design height, centred. On a screen wider
    // than the design, the HUD's units go on past its left and right edges
    // (Unity's CanvasScaler with match 1 for an element anchored at the centre).
    FitHeight,
    // One scale, back buffer width / design width, centred (Unity's
    // CanvasScaler with match 0, its default).
    FitWidth,
    // One scale, the smaller of the two, centred, so the whole design shows
    // with bars on one axis (Flash and Scaleform showAll).
    ShowAll,
    // One scale, the larger of the two, centred, so the design covers the back
    // buffer and is cropped on one axis (Flash and Scaleform noBorder).
    NoBorder,
    // A box of HudSpace::safeAspect, as large as fits and centred in the back
    // buffer, with the design rectangle stretched to fill it.
    SafeArea,
};

// A HUD's coordinate space. The design rectangle is `width` x `height` HUD
// units, and (topLeftX, topLeftY) are the HUD coordinates of its top-left
// corner, not where HUD 0, 0 is. With yUp, HUD y grows upwards, so the bottom
// edge is at topLeftY - height. A canvas measured from its centre with y up is
// width 1920, height 1080, top-left (-960, 540), yUp; one measured from its
// bottom-left corner with y up is top-left (0, 1080), yUp.
struct HudSpace {
    double width = 0, height = 0;
    double topLeftX = 0, topLeftY = 0;
    bool yUp = false;
    HudScaleMode mode = HudScaleMode::Stretch;
    // Width / height of the box, read only in SafeArea.
    double safeAspect = 0;
};

// HUD units, in the HudSpace's own axes.
struct HudPoint {
    double x = 0, y = 0;
};

namespace detail::hud {

inline void RequirePositive(double value, const char* field) {
    if (!(value > 0) || !std::isfinite(value)) {
        throw std::invalid_argument(std::string(field) + " must be positive and finite, got " + std::to_string(value));
    }
}

inline void RequireFinite(double value, const char* field) {
    if (!std::isfinite(value)) throw std::invalid_argument(std::string(field) + " must be finite, got " + std::to_string(value));
}

inline void ValidateBackBuffer(double width, double height) {
    RequirePositive(width, "backBufferWidth");
    RequirePositive(height, "backBufferHeight");
}

inline void ValidateDrawn(const DrawnPicture& drawn) {
    RequirePositive(drawn.backBufferWidth, "DrawnPicture.backBufferWidth");
    RequirePositive(drawn.backBufferHeight, "DrawnPicture.backBufferHeight");
    RequireFinite(drawn.picture.x, "DrawnPicture.picture.x");
    RequireFinite(drawn.picture.y, "DrawnPicture.picture.y");
    RequirePositive(drawn.picture.width, "DrawnPicture.picture.width");
    RequirePositive(drawn.picture.height, "DrawnPicture.picture.height");
}

inline void ValidateHud(const HudSpace& hud) {
    RequirePositive(hud.width, "HudSpace.width");
    RequirePositive(hud.height, "HudSpace.height");
    RequireFinite(hud.topLeftX, "HudSpace.topLeftX");
    RequireFinite(hud.topLeftY, "HudSpace.topLeftY");
    const int mode = static_cast<int>(hud.mode);
    if (mode < static_cast<int>(HudScaleMode::Stretch) || mode > static_cast<int>(HudScaleMode::SafeArea)) {
        throw std::invalid_argument("HudSpace.mode is not a HudScaleMode, got " + std::to_string(mode));
    }
    if (hud.mode == HudScaleMode::SafeArea) RequirePositive(hud.safeAspect, "HudSpace.safeAspect");
}

inline PixelRect CentredBox(double outerWidth, double outerHeight, double width, double height) {
    return {(outerWidth - width) * 0.5, (outerHeight - height) * 0.5, width, height};
}

inline PixelRect FittedBox(double outerWidth, double outerHeight, double aspect) {
    const double width = std::fmin(outerWidth, outerHeight * aspect);
    return CentredBox(outerWidth, outerHeight, width, width / aspect);
}

}  // namespace detail::hud

// The 3D picture is held to `aspect` (width / height), as large as fits and
// centred: bars at the sides on a wider back buffer, above and below on a
// taller one.
inline DrawnPicture CentredPicture(double backBufferWidth, double backBufferHeight, double aspect) {
    detail::hud::ValidateBackBuffer(backBufferWidth, backBufferHeight);
    detail::hud::RequirePositive(aspect, "aspect");
    return {backBufferWidth, backBufferHeight, detail::hud::FittedBox(backBufferWidth, backBufferHeight, aspect)};
}

// Where the HUD's design rectangle lands in back-buffer pixels. A HUD point maps
// to the back buffer linearly through this rectangle.
inline PixelRect HudRectInBackBuffer(double backBufferWidth, double backBufferHeight, const HudSpace& hud) {
    detail::hud::ValidateBackBuffer(backBufferWidth, backBufferHeight);
    detail::hud::ValidateHud(hud);
    const double scaleX = backBufferWidth / hud.width, scaleY = backBufferHeight / hud.height;
    double scale = 0;
    switch (hud.mode) {
        case HudScaleMode::Stretch:
            return {0, 0, backBufferWidth, backBufferHeight};
        case HudScaleMode::SafeArea:
            return detail::hud::FittedBox(backBufferWidth, backBufferHeight, hud.safeAspect);
        case HudScaleMode::FitHeight:
            scale = scaleY;
            break;
        case HudScaleMode::FitWidth:
            scale = scaleX;
            break;
        case HudScaleMode::ShowAll:
            scale = std::fmin(scaleX, scaleY);
            break;
        case HudScaleMode::NoBorder:
            scale = std::fmax(scaleX, scaleY);
            break;
    }
    return detail::hud::CentredBox(backBufferWidth, backBufferHeight, hud.width * scale, hud.height * scale);
}

inline PixelPoint NdcToBackBuffer(const NdcPoint& ndc, const DrawnPicture& drawn) {
    detail::hud::ValidateDrawn(drawn);
    const PixelRect& p = drawn.picture;
    return {p.x + (ndc.x + 1) * 0.5 * p.width, p.y + (1 - ndc.y) * 0.5 * p.height};
}

inline NdcPoint BackBufferToNdc(const PixelPoint& pixel, const DrawnPicture& drawn) {
    detail::hud::ValidateDrawn(drawn);
    const PixelRect& p = drawn.picture;
    return {(pixel.x - p.x) / p.width * 2 - 1, 1 - (pixel.y - p.y) / p.height * 2};
}

inline PixelPoint HudToBackBuffer(const HudPoint& point, double backBufferWidth, double backBufferHeight, const HudSpace& hud) {
    const PixelRect r = HudRectInBackBuffer(backBufferWidth, backBufferHeight, hud);
    const double down = hud.yUp ? hud.topLeftY - point.y : point.y - hud.topLeftY;
    return {r.x + (point.x - hud.topLeftX) / hud.width * r.width, r.y + down / hud.height * r.height};
}

inline HudPoint BackBufferToHud(const PixelPoint& pixel, double backBufferWidth, double backBufferHeight, const HudSpace& hud) {
    const PixelRect r = HudRectInBackBuffer(backBufferWidth, backBufferHeight, hud);
    const double down = (pixel.y - r.y) / r.height * hud.height;
    return {hud.topLeftX + (pixel.x - r.x) / r.width * hud.width, hud.yUp ? hud.topLeftY - down : hud.topLeftY + down};
}

// A point in the drawn picture, in the HUD's units: where to put a crosshair.
inline HudPoint NdcToHud(const NdcPoint& ndc, const DrawnPicture& drawn, const HudSpace& hud) {
    return BackBufferToHud(NdcToBackBuffer(ndc, drawn), drawn.backBufferWidth, drawn.backBufferHeight, hud);
}

// The inverse: where a HUD point, such as the crosshair's resting place, lies in
// the drawn picture.
inline NdcPoint HudToNdc(const HudPoint& point, const DrawnPicture& drawn, const HudSpace& hud) {
    return BackBufferToNdc(HudToBackBuffer(point, drawn.backBufferWidth, drawn.backBufferHeight, hud), drawn);
}

}  // namespace cameraunlock::rendering
