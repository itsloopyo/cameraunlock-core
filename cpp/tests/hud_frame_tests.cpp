// Tests for cameraunlock/rendering/hud_frame.h.
//
// The main check runs the whole chain a crosshair mover runs: a clean aim and a
// head pose through aim_ndc_projection.h at the drawn tangents for the screen,
// NdcToHud into the HUD's units, then back to back-buffer pixels through a
// reference of each scale mode written here apart from the header. The pixel it
// lands on must be the one a plain pinhole projection of the aim point gives.
// The tolerance is a millionth of a pixel, far under the half pixel the task
// allows, so a half-pixel slip in the edge convention fails too. Two mappings
// that assume a 16:9 screen, the way backends were fitted, are run through the
// same check and must fail it on 32:9.

#include <cameraunlock/rendering/aim_ndc_projection.h>
#include <cameraunlock/rendering/hud_frame.h>

#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace rd = cameraunlock::rendering;
using cameraunlock::unreal::FVector;

int g_checks = 0;
int g_failures = 0;

void Check(bool cond, const std::string& name) {
    ++g_checks;
    if (cond) {
        std::cout << "  [PASS] " << name << "\n";
    } else {
        std::cout << "  [FAIL] " << name << "\n";
        ++g_failures;
    }
}

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;
constexpr double kTolerancePx = 1e-6;

double Dot(const FVector& a, const FVector& b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }

FVector Rotate(const FVector& v, const FVector& axis, double degrees) {
    const double c = std::cos(degrees * kDeg), s = std::sin(degrees * kDeg);
    const FVector cross{axis.Y * v.Z - axis.Z * v.Y, axis.Z * v.X - axis.X * v.Z, axis.X * v.Y - axis.Y * v.X};
    const double d = Dot(axis, v) * (1 - c);
    return {v.X * c + cross.X * s + axis.X * d, v.Y * c + cross.Y * s + axis.Y * d, v.Z * c + cross.Z * s + axis.Z * d};
}

struct Pose {
    const char* name;
    double yaw, pitch, roll, lean;
};

// Yaw about world up, then pitch about the turned right, then roll about the
// result's forward. The basis only has to be orthonormal: both the projection
// under test and the pinhole read it through dot products.
rd::ViewBasis Turned(const Pose& pose) {
    rd::ViewBasis b{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const auto turn = [&b](const FVector& axis, double degrees) {
        b = {Rotate(b.forward, axis, degrees), Rotate(b.right, axis, degrees), Rotate(b.up, axis, degrees)};
    };
    turn({0, 0, 1}, pose.yaw);
    turn(b.right, pose.pitch);
    turn(b.forward, pose.roll);
    return b;
}

const std::vector<Pose> kPoses = {
    {"centred", 0, 0, 0, 0},
    {"yaw +25", 25, 0, 0, 0},
    {"yaw -25", -25, 0, 0, 0},
    {"pitch +10", 0, 10, 0, 0},
    {"pitch -10", 0, -10, 0, 0},
    {"roll 5", 0, 0, 5, 0},
    {"yaw +25 pitch +10 roll 5", 25, 10, 5, 0},
    {"yaw -25 pitch -10 roll 5", -25, -10, 5, 0},
    {"lean 10 cm", 0, 0, 0, 0.1},
    {"yaw +25 lean 10 cm", 25, 0, 0, 0.1},
    {"yaw -25 pitch +10 lean 10 cm", -25, 10, 0, 0.1},
    {"yaw +25 pitch -10 roll 5 lean 10 cm", 25, -10, 5, 0.1},
};

// The clean eye is at the origin looking down +X; the shot lands 2 m ahead.
// The drawn eye is leaned along world right.
const FVector kAimPoint{2, 0, 0};

struct Shape {
    const char* name;
    rd::DrawnPicture drawn;
};

std::vector<Shape> Shapes() {
    return {
        {"1920x1080", rd::FullPicture(1920, 1080)},
        {"2560x1080", rd::FullPicture(2560, 1080)},
        {"3440x1440", rd::FullPicture(3440, 1440)},
        {"5120x1440", rd::FullPicture(5120, 1440)},
        {"5120x1440 with a 16:9 picture between bars", rd::CentredPicture(5120, 1440, 16.0 / 9.0)},
        {"1920x1200", rd::FullPicture(1920, 1200)},
        {"1280x1024", rd::FullPicture(1280, 1024)},
        {"1920x1200 with a 16:9 picture between bars", rd::CentredPicture(1920, 1200, 16.0 / 9.0)},
    };
}

struct Fov {
    const char* name;
    double tanX, tanY;
};

// Hor+ holds the vertical FOV (60 degrees) and widens the horizontal with the
// picture; the other holds the horizontal FOV at 90 degrees.
std::vector<Fov> Fovs(const rd::DrawnPicture& drawn) {
    const double aspect = drawn.picture.width / drawn.picture.height;
    const double tanY = std::tan(30 * kDeg);
    return {{"Hor+", tanY * aspect, tanY}, {"fixed horizontal FOV", 1.0, 1.0 / aspect}};
}

struct Hud {
    const char* name;
    rd::HudSpace space;
};

std::vector<Hud> Huds(rd::HudScaleMode mode) {
    return {{"1920x1080 top-left", {1920, 1080, 0, 0, false, mode, 16.0 / 9.0}},
            {"1024x768 top-left", {1024, 768, 0, 0, false, mode, 4.0 / 3.0}},
            {"1920x1080 centred, y up", {1920, 1080, -960, 540, true, mode, 16.0 / 9.0}},
            {"1920x1080 from x 100, bottom-left y up, 21:9 safe area", {1920, 1080, 100, 1080, true, mode, 21.0 / 9.0}}};
}

const std::vector<std::pair<rd::HudScaleMode, const char*>> kModes = {
    {rd::HudScaleMode::Stretch, "Stretch"},   {rd::HudScaleMode::FitHeight, "FitHeight"},
    {rd::HudScaleMode::FitWidth, "FitWidth"}, {rd::HudScaleMode::ShowAll, "ShowAll"},
    {rd::HudScaleMode::NoBorder, "NoBorder"}, {rd::HudScaleMode::SafeArea, "SafeArea"},
};

// Each scale mode's placement written out on its own terms, by comparing aspect
// ratios rather than taking min and max of the two scales as the header does.
rd::PixelPoint ReferenceHudToPixel(const rd::HudPoint& p, double bbW, double bbH, const rd::HudSpace& hud) {
    const double screenAspect = bbW / bbH, hudAspect = hud.width / hud.height;
    double w = bbW, h = bbH;
    switch (hud.mode) {
        case rd::HudScaleMode::Stretch:
            break;
        case rd::HudScaleMode::FitHeight:
            w = bbH * hudAspect;
            break;
        case rd::HudScaleMode::FitWidth:
            h = bbW / hudAspect;
            break;
        case rd::HudScaleMode::ShowAll:
            if (screenAspect > hudAspect) w = bbH * hudAspect;
            else h = bbW / hudAspect;
            break;
        case rd::HudScaleMode::NoBorder:
            if (screenAspect > hudAspect) h = bbW / hudAspect;
            else w = bbH * hudAspect;
            break;
        case rd::HudScaleMode::SafeArea:
            if (screenAspect > hud.safeAspect) w = bbH * hud.safeAspect;
            else h = bbW / hud.safeAspect;
            break;
    }
    const double left = (bbW - w) / 2, top = (bbH - h) / 2;
    const double u = (p.x - hud.topLeftX) / hud.width;
    const double bottomY = hud.yUp ? hud.topLeftY - hud.height : hud.topLeftY + hud.height;
    const double v = (p.y - hud.topLeftY) / (bottomY - hud.topLeftY);
    return {left + u * w, top + v * h};
}

// The pinhole: the aim point in the drawn eye's axes, divided by depth and
// scaled by the focal length in pixels from the picture's centre.
rd::PixelPoint Pinhole(const Pose& pose, const rd::DrawnPicture& drawn, const Fov& fov) {
    const rd::ViewBasis b = Turned(pose);
    const FVector offset{kAimPoint.X, kAimPoint.Y - pose.lean, kAimPoint.Z};
    const double depth = Dot(offset, b.forward);
    const double fx = drawn.picture.width / 2 / fov.tanX, fy = drawn.picture.height / 2 / fov.tanY;
    const double cx = drawn.picture.x + drawn.picture.width / 2, cy = drawn.picture.y + drawn.picture.height / 2;
    return {cx + fx * Dot(offset, b.right) / depth, cy - fy * Dot(offset, b.up) / depth};
}

double Distance(const rd::PixelPoint& a, const rd::PixelPoint& b) { return std::hypot(a.x - b.x, a.y - b.y); }

using Mapping = rd::HudPoint (*)(const rd::NdcPoint&, const rd::DrawnPicture&, const rd::HudSpace&);

// The largest miss, in pixels, of `map` over every pose. NaN when the aim does
// not project or a miss is not a number.
double WorstMiss(Mapping map, const rd::DrawnPicture& drawn, const Fov& fov, const rd::HudSpace& hud) {
    double worst = 0;
    for (const Pose& pose : kPoses) {
        const auto ndc = rd::ProjectPointToNdc(kAimPoint, {0, pose.lean, 0}, Turned(pose), fov.tanX, fov.tanY, {});
        if (!ndc) return std::nan("");
        const rd::HudPoint h = map(*ndc, drawn, hud);
        const double miss =
            Distance(ReferenceHudToPixel(h, drawn.backBufferWidth, drawn.backBufferHeight, hud), Pinhole(pose, drawn, fov));
        if (std::isnan(miss)) return miss;
        if (miss > worst) worst = miss;
    }
    return worst;
}

void TestCrosshairLandsOnTheShot() {
    std::cout << "The aim, through NdcToHud and each scale mode, lands on the pinhole pixel:\n";
    for (const Shape& shape : Shapes()) {
        for (const Fov& fov : Fovs(shape.drawn)) {
            for (const auto& [mode, modeName] : kModes) {
                for (const Hud& hud : Huds(mode)) {
                    const double miss = WorstMiss(&rd::NdcToHud, shape.drawn, fov, hud.space);
                    Check(miss <= kTolerancePx, std::string(shape.name) + ", " + fov.name + ", " + modeName + ", HUD " + hud.name +
                                                    ": worst miss " + std::to_string(miss) + " px");
                }
            }
        }
    }
}

// A 16:9 stage: NDC spread across the HUD's 16:9 design rectangle as if the
// picture were that rectangle, whatever the screen.
rd::HudPoint SixteenByNineStage(const rd::NdcPoint& ndc, const rd::DrawnPicture&, const rd::HudSpace& hud) {
    return {hud.topLeftX + (ndc.x + 1) / 2 * hud.width, hud.topLeftY + (1 - ndc.y) / 2 * hud.height};
}

// The whole canvas: NDC spread over the back buffer as if the picture filled
// it, which is wrong once the picture sits between bars.
rd::HudPoint WholeCanvas(const rd::NdcPoint& ndc, const rd::DrawnPicture& drawn, const rd::HudSpace& hud) {
    return rd::BackBufferToHud({(ndc.x + 1) / 2 * drawn.backBufferWidth, (1 - ndc.y) / 2 * drawn.backBufferHeight},
                               drawn.backBufferWidth, drawn.backBufferHeight, hud);
}

void TestSixteenByNineAssumptionsAreCaught() {
    std::cout << "Mappings fitted at 16:9 pass at 16:9 and fail the same check on 32:9:\n";
    const rd::DrawnPicture sixteen = rd::FullPicture(1920, 1080);
    const rd::DrawnPicture wide = rd::FullPicture(5120, 1440);
    const rd::DrawnPicture barred = rd::CentredPicture(5120, 1440, 16.0 / 9.0);
    const rd::HudSpace fitHeight{1920, 1080, 0, 0, false, rd::HudScaleMode::FitHeight, 0};
    const rd::HudSpace stretch{1920, 1080, 0, 0, false, rd::HudScaleMode::Stretch, 0};

    for (const Fov& fov : Fovs(sixteen)) {
        Check(WorstMiss(&SixteenByNineStage, sixteen, fov, fitHeight) <= kTolerancePx,
              std::string("a 16:9 stage is right on 1920x1080, ") + fov.name);
        Check(WorstMiss(&WholeCanvas, sixteen, fov, stretch) <= kTolerancePx,
              std::string("the whole canvas is right on 1920x1080, ") + fov.name);
    }
    for (const Fov& fov : Fovs(wide)) {
        const double miss = WorstMiss(&SixteenByNineStage, wide, fov, fitHeight);
        Check(miss > 50, std::string("a 16:9 stage misses on 5120x1440, ") + fov.name + ": " + std::to_string(miss) + " px");
    }
    for (const Fov& fov : Fovs(barred)) {
        const double miss = WorstMiss(&WholeCanvas, barred, fov, stretch);
        Check(miss > 50, std::string("the whole canvas misses a 16:9 picture between bars on 5120x1440, ") + fov.name + ": " +
                             std::to_string(miss) + " px");
    }
}

bool Near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) <= eps; }

void TestInverseRoundTrips() {
    std::cout << "HudToNdc undoes NdcToHud, BackBufferToHud undoes HudToBackBuffer, and NDC points land where the picture says:\n";
    const std::vector<rd::NdcPoint> points = {{0, 0}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}, {0.37, -0.81}, {-1.6, 0.4}, {2.5, -3}};
    for (const Shape& shape : Shapes()) {
        const rd::DrawnPicture& d = shape.drawn;
        for (const auto& [mode, modeName] : kModes) {
            for (const Hud& hud : Huds(mode)) {
                bool ndcRound = true, hudRound = true, lands = true;
                for (const rd::NdcPoint& p : points) {
                    const rd::NdcPoint back = rd::HudToNdc(rd::NdcToHud(p, d, hud.space), d, hud.space);
                    ndcRound = ndcRound && Near(back.x, p.x) && Near(back.y, p.y);

                    const rd::HudPoint h{hud.space.topLeftX + p.x * 300, hud.space.topLeftY + p.y * 200};
                    const rd::HudPoint again = rd::BackBufferToHud(
                        rd::HudToBackBuffer(h, d.backBufferWidth, d.backBufferHeight, hud.space), d.backBufferWidth,
                        d.backBufferHeight, hud.space);
                    hudRound = hudRound && Near(again.x, h.x, 1e-7) && Near(again.y, h.y, 1e-7);

                    const rd::PixelPoint expected{d.picture.x + (p.x + 1) / 2 * d.picture.width,
                                                  d.picture.y + (1 - p.y) / 2 * d.picture.height};
                    const rd::PixelPoint landed =
                        ReferenceHudToPixel(rd::NdcToHud(p, d, hud.space), d.backBufferWidth, d.backBufferHeight, hud.space);
                    lands = lands && Distance(landed, expected) <= kTolerancePx;
                }
                const std::string where = std::string(shape.name) + ", " + modeName + ", HUD " + hud.name;
                Check(ndcRound, "NDC round trip, " + where);
                Check(hudRound, "HUD round trip, " + where);
                Check(lands, "corners and far points land, " + where);
            }
        }
    }
}

void TestPlacements() {
    std::cout << "Placements:\n";
    const rd::DrawnPicture barred = rd::CentredPicture(5120, 1440, 16.0 / 9.0);
    Check(Near(barred.picture.x, 1280) && Near(barred.picture.y, 0) && Near(barred.picture.width, 2560) &&
              Near(barred.picture.height, 1440),
          "a 16:9 picture on 5120x1440 is 2560x1440 at x 1280");
    const rd::DrawnPicture letterboxed = rd::CentredPicture(1920, 1200, 16.0 / 9.0);
    Check(Near(letterboxed.picture.x, 0) && Near(letterboxed.picture.y, 60) && Near(letterboxed.picture.height, 1080),
          "a 16:9 picture on 1920x1200 is letterboxed 60 px top and bottom");

    const rd::PixelPoint centre = rd::NdcToBackBuffer({0, 0}, barred);
    Check(Near(centre.x, 2560) && Near(centre.y, 720), "NDC 0, 0 is the picture's centre");
    const rd::PixelPoint topLeft = rd::NdcToBackBuffer({-1, 1}, barred);
    Check(Near(topLeft.x, 1280) && Near(topLeft.y, 0), "NDC -1, 1 is the picture's top-left corner");

    const rd::HudSpace fitHeight{1920, 1080, 0, 0, false, rd::HudScaleMode::FitHeight, 0};
    const rd::HudPoint left = rd::BackBufferToHud({0, 720}, 5120, 1440, fitHeight);
    Check(Near(left.x, -960) && Near(left.y, 540), "FitHeight on 5120x1440 puts the screen's left edge at HUD x -960");
    const rd::HudSpace noBorder{1920, 1080, 0, 0, false, rd::HudScaleMode::NoBorder, 0};
    const rd::HudPoint top = rd::BackBufferToHud({2560, 0}, 5120, 1440, noBorder);
    Check(Near(top.x, 960) && Near(top.y, 270), "NoBorder on 5120x1440 crops the HUD to y 270..810");
    const rd::HudSpace centred{1920, 1080, -960, 540, true, rd::HudScaleMode::FitHeight, 0};
    const rd::HudPoint middle = rd::BackBufferToHud({2560, 720}, 5120, 1440, centred);
    const rd::HudPoint high = rd::BackBufferToHud({2560, 0}, 5120, 1440, centred);
    Check(Near(middle.x, 0) && Near(middle.y, 0) && Near(high.y, 540), "a centred y-up HUD has 0, 0 at the centre and +540 at the top");
    const rd::HudSpace bottomLeft{1920, 1080, 0, 1080, true, rd::HudScaleMode::Stretch, 0};
    const rd::HudPoint corner = rd::BackBufferToHud({0, 1080}, 1920, 1080, bottomLeft);
    const rd::HudPoint opposite = rd::BackBufferToHud({1920, 0}, 1920, 1080, bottomLeft);
    Check(Near(corner.x, 0) && Near(corner.y, 0) && Near(opposite.x, 1920) && Near(opposite.y, 1080),
          "a bottom-left y-up HUD has 0, 0 at the bottom-left corner and 1920, 1080 at the top-right");
    const rd::HudSpace offset{800, 600, 50, 20, false, rd::HudScaleMode::ShowAll, 0};
    const rd::HudPoint a = rd::BackBufferToHud({240, 0}, 1920, 1080, offset);
    const rd::HudPoint b = rd::BackBufferToHud({1680, 1080}, 1920, 1080, offset);
    Check(Near(a.x, 50) && Near(a.y, 20) && Near(b.x, 850) && Near(b.y, 620),
          "ShowAll of 800x600 from 50, 20 on 1920x1080 is 1440x1080 at x 240");
    const rd::HudSpace safe{1920, 1080, 0, 0, false, rd::HudScaleMode::SafeArea, 4.0 / 3.0};
    const rd::PixelRect box = rd::HudRectInBackBuffer(5120, 1440, safe);
    Check(Near(box.x, 1600) && Near(box.y, 0) && Near(box.width, 1920) && Near(box.height, 1440),
          "a 4:3 safe area on 5120x1440 is 1920x1440 at x 1600, whatever the HUD's own aspect");
}

template <typename F>
void ExpectThrowNaming(F f, const std::string& field, const std::string& name) {
    try {
        f();
        Check(false, name + " (nothing thrown)");
    } catch (const std::invalid_argument& e) {
        Check(std::string(e.what()).find(field) != std::string::npos, name + ": " + e.what());
    } catch (const std::exception& e) {
        Check(false, name + " (threw something other than invalid_argument: " + e.what() + ")");
    }
}

void TestBadSizesThrow() {
    std::cout << "Bad sizes throw and name the field:\n";
    const rd::DrawnPicture full = rd::FullPicture(1920, 1080);
    const rd::HudSpace hud{1920, 1080, 0, 0, false, rd::HudScaleMode::Stretch, 0};

    rd::DrawnPicture noWidth = full;
    noWidth.backBufferWidth = 0;
    ExpectThrowNaming([&] { rd::NdcToHud({0, 0}, noWidth, hud); }, "DrawnPicture.backBufferWidth", "a back buffer 0 wide");
    rd::DrawnPicture negativeHeight = full;
    negativeHeight.backBufferHeight = -1080;
    ExpectThrowNaming([&] { rd::NdcToBackBuffer({0, 0}, negativeHeight); }, "DrawnPicture.backBufferHeight",
                      "a back buffer -1080 high");
    rd::DrawnPicture flatPicture = full;
    flatPicture.picture.height = 0;
    ExpectThrowNaming([&] { rd::HudToNdc({0, 0}, flatPicture, hud); }, "DrawnPicture.picture.height", "a picture 0 high");
    rd::DrawnPicture nanPicture = full;
    nanPicture.picture.width = std::nan("");
    ExpectThrowNaming([&] { rd::BackBufferToNdc({0, 0}, nanPicture); }, "DrawnPicture.picture.width", "a picture NaN wide");

    rd::HudSpace noHudWidth = hud;
    noHudWidth.width = 0;
    ExpectThrowNaming([&] { rd::NdcToHud({0, 0}, full, noHudWidth); }, "HudSpace.width", "a HUD 0 wide");
    rd::HudSpace negativeHudHeight = hud;
    negativeHudHeight.height = -1;
    ExpectThrowNaming([&] { rd::HudToBackBuffer({0, 0}, 1920, 1080, negativeHudHeight); }, "HudSpace.height", "a HUD -1 high");
    rd::HudSpace noSafeAspect = hud;
    noSafeAspect.mode = rd::HudScaleMode::SafeArea;
    ExpectThrowNaming([&] { rd::HudRectInBackBuffer(1920, 1080, noSafeAspect); }, "HudSpace.safeAspect",
                      "a safe area with no aspect");
    rd::HudSpace badMode = hud;
    badMode.mode = static_cast<rd::HudScaleMode>(17);
    ExpectThrowNaming([&] { rd::NdcToHud({0, 0}, full, badMode); }, "HudSpace.mode", "a scale mode outside the enum");
    ExpectThrowNaming([&] { rd::CentredPicture(5120, 1440, 0); }, "aspect", "a centred picture with aspect 0");
    ExpectThrowNaming([&] { rd::BackBufferToHud({0, 0}, 1920, 0, hud); }, "backBufferHeight", "BackBufferToHud on a back buffer 0 high");
}

}  // namespace

int RunHudFrameTests() {
    std::cout << "\n=== HUD Frame Tests ===\n";
    g_checks = 0;
    g_failures = 0;
    TestCrosshairLandsOnTheShot();
    TestSixteenByNineAssumptionsAreCaught();
    TestInverseRoundTrips();
    TestPlacements();
    TestBadSizesThrow();
    std::cout << "HUD frame: " << g_checks << " checks, " << g_failures << " failed\n";
    return g_failures;
}
