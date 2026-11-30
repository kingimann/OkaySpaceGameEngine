// The device emulator's model (DeviceEmulatorModel.hpp). Written for this engine; see the header for the sources of the
// device numbers. No UI library here: tests/test_device_emulator.cpp checks every part.
#include "DeviceEmulatorModel.hpp"
#include "okay/Components/UIAnchor.hpp"     // UICanvas: the Screen API's state
#include "okay/Components/UISafeArea.hpp"   // UISafeInsets
#include "ProjectVersion.hpp"                // okayver::detail::NextLine / SplitKeyValue: the key=value lines of the settings file
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace okay::devemu {

namespace {

using P = Platform;
using F = Form;
using C = Cutout;
using N = Nav;

// One table row. Lengths in points (iOS) or dp (Android); see DeviceSpec.
struct Row {
    const char* id; const char* name; P platform; F form;
    int w, h; float ppi, scale, corner;
    C cutout; float cutW, cutH;
    float top, bottom, landSide, landBottom, landTop;
    bool bothSides; N nav; bool upsideDown;
};

// Rows 1..24 are the old list's order (okay_settings.txt "gamedevice2"); new devices follow. Screen pixels and pixel
// density are the makers' published figures; the insets are the platforms' published safe-area / bar sizes, rounded.
const Row kRows[] = {
    // ---- the old list, in its order ----
    {"iphone-16-pro",      "iPhone 16 Pro",            P::Ios, F::Phone,      1206, 2622, 460, 3.0f,   55, C::Island,     125, 37, 62, 34, 62, 21, 0,  true,  N::Gesture,     false},
    {"iphone-16-pro-max",  "iPhone 16 Pro Max",        P::Ios, F::Phone,      1320, 2868, 460, 3.0f,   55, C::Island,     125, 37, 62, 34, 62, 21, 0,  true,  N::Gesture,     false},
    {"iphone-15",          "iPhone 15 / 15 Pro / 16",  P::Ios, F::Phone,      1179, 2556, 460, 3.0f,   55, C::Island,     125, 37, 59, 34, 59, 21, 0,  true,  N::Gesture,     false},
    {"iphone-15-pro-max",  "iPhone 15 Pro Max",        P::Ios, F::Phone,      1290, 2796, 460, 3.0f,   55, C::Island,     125, 37, 59, 34, 59, 21, 0,  true,  N::Gesture,     false},
    {"iphone-13",          "iPhone 13 / 14",           P::Ios, F::Phone,      1170, 2532, 460, 3.0f,   47, C::Notch,      162, 33, 47, 34, 47, 21, 0,  true,  N::Gesture,     false},
    {"iphone-13-mini",     "iPhone 13 mini",           P::Ios, F::Phone,      1080, 2340, 476, 2.88f,  44, C::Notch,      162, 33, 50, 34, 50, 21, 0,  true,  N::Gesture,     false},
    {"iphone-se",          "iPhone SE",                P::Ios, F::Phone,       750, 1334, 326, 2.0f,    0, C::HomeButton,   0,  0, 20,  0,  0,  0, 0,  false, N::HomeButton,  false},
    {"pixel-8",            "Pixel 8",                  P::Android, F::Phone,  1080, 2400, 428, 2.625f, 41, C::PunchHole,   20, 20, 32, 24, 32, 24, 24, false, N::Gesture,     false},
    {"pixel-8-pro",        "Pixel 8 Pro",              P::Android, F::Phone,  1344, 2992, 489, 3.0f,   40, C::PunchHole,   20, 20, 32, 24, 32, 24, 24, false, N::Gesture,     false},
    {"galaxy-s24",         "Galaxy S24",               P::Android, F::Phone,  1080, 2340, 416, 2.8125f, 35, C::PunchHole,  18, 18, 28, 24, 28, 24, 24, false, N::Gesture,     false},
    {"galaxy-s24-ultra",   "Galaxy S24 Ultra",         P::Android, F::Phone,  1440, 3120, 505, 3.75f,  19, C::PunchHole,   16, 16, 26, 24, 26, 24, 24, false, N::Gesture,     false},
    {"galaxy-a54",         "Galaxy A54 / A-series",    P::Android, F::Phone,  1080, 2340, 403, 2.8125f, 31, C::PunchHole,  20, 20, 29, 24, 29, 24, 24, false, N::Gesture,     false},
    {"galaxy-z-flip",      "Galaxy Z Flip (open)",     P::Android, F::Foldable, 1080, 2640, 425, 2.8125f, 31, C::PunchHole, 20, 20, 31, 24, 31, 24, 24, false, N::Gesture,     false},
    {"oneplus-12",         "OnePlus 12",               P::Android, F::Phone,  1440, 3168, 510, 3.5f,   37, C::PunchHole,   18, 18, 28, 24, 28, 24, 24, false, N::Gesture,     false},
    {"xiaomi-14",          "Xiaomi 14",                P::Android, F::Phone,  1200, 2670, 460, 3.0f,   36, C::PunchHole,   18, 18, 28, 24, 28, 24, 24, false, N::Gesture,     false},
    {"android-720p",       "Small Android (720p)",     P::Android, F::Phone,   720, 1600, 270, 1.875f, 27, C::PunchHole,   20, 20, 30, 24, 30, 24, 24, false, N::Gesture,     false},
    {"android-16x9",       "Old Android (16:9)",       P::Android, F::Phone,   720, 1280, 294, 2.0f,    0, C::None,         0,  0, 24, 48,  0, 48, 24, false, N::ThreeButton, false},
    {"ipad-pro-12-9",      "iPad Pro 12.9\"",          P::Ios, F::Tablet,     2048, 2732, 264, 2.0f,   18, C::None,         0,  0, 24, 20,  0, 20, 24, false, N::Gesture,     true},
    {"ipad-pro-11",        "iPad Pro 11\"",            P::Ios, F::Tablet,     1668, 2388, 264, 2.0f,   18, C::None,         0,  0, 24, 20,  0, 20, 24, false, N::Gesture,     true},
    {"ipad-air",           "iPad Air / iPad 10",       P::Ios, F::Tablet,     1640, 2360, 264, 2.0f,   18, C::None,         0,  0, 24, 20,  0, 20, 24, false, N::Gesture,     true},
    {"ipad-mini",          "iPad mini",                P::Ios, F::Tablet,     1488, 2266, 326, 2.0f,   21, C::None,         0,  0, 24, 20,  0, 20, 24, false, N::Gesture,     true},
    {"galaxy-tab-s9",      "Galaxy Tab S9",            P::Android, F::Tablet, 1600, 2560, 274, 2.0f,   16, C::None,         0,  0, 24, 24,  0, 24, 24, false, N::Gesture,     true},
    {"pixel-fold",         "Pixel Fold (open)",        P::Android, F::Foldable, 1840, 2208, 380, 2.3f, 20, C::None,         0,  0, 24, 24,  0, 24, 24, false, N::Gesture,     true},
    {"fire-hd-10",         "Amazon Fire HD 10",        P::Android, F::Tablet, 1200, 1920, 224, 1.5f,   10, C::None,         0,  0, 24, 48,  0, 48, 24, false, N::ThreeButton, true},
    // ---- more phones ----
    {"iphone-16e",         "iPhone 16e",               P::Ios, F::Phone,      1170, 2532, 460, 3.0f,   47, C::Notch,      162, 33, 47, 34, 47, 21, 0,  true,  N::Gesture,     false},
    {"iphone-16-plus",     "iPhone 15 Plus / 16 Plus", P::Ios, F::Phone,      1290, 2796, 460, 3.0f,   55, C::Island,     125, 37, 59, 34, 59, 21, 0,  true,  N::Gesture,     false},
    {"iphone-x",           "iPhone X / XS / 11 Pro",   P::Ios, F::Phone,      1125, 2436, 458, 3.0f,   39, C::Notch,      209, 30, 44, 34, 44, 21, 0,  true,  N::Gesture,     false},
    {"iphone-11",          "iPhone 11 / XR",           P::Ios, F::Phone,       828, 1792, 326, 2.0f,   41, C::Notch,      209, 30, 48, 34, 48, 21, 0,  true,  N::Gesture,     false},
    {"iphone-8-plus",      "iPhone 8 Plus",            P::Ios, F::Phone,      1080, 1920, 401, 2.608f,  0, C::HomeButton,   0,  0, 20,  0,  0,  0, 0,  false, N::HomeButton,  false},
    {"pixel-9",            "Pixel 9",                  P::Android, F::Phone,  1080, 2424, 422, 2.625f, 41, C::PunchHole,   20, 20, 32, 24, 32, 24, 24, false, N::Gesture,     false},
    {"pixel-9-pro-xl",     "Pixel 9 Pro XL",           P::Android, F::Phone,  1344, 2992, 486, 3.0f,   40, C::PunchHole,   20, 20, 32, 24, 32, 24, 24, false, N::Gesture,     false},
    {"pixel-7a",           "Pixel 7a",                 P::Android, F::Phone,  1080, 2400, 429, 2.625f, 38, C::PunchHole,   20, 20, 32, 24, 32, 24, 24, false, N::Gesture,     false},
    {"galaxy-s24-plus",    "Galaxy S24+",              P::Android, F::Phone,  1440, 3120, 516, 3.75f,  28, C::PunchHole,   16, 16, 26, 24, 26, 24, 24, false, N::Gesture,     false},
    {"galaxy-a15",         "Galaxy A15 (drop notch)",  P::Android, F::Phone,  1080, 2340, 396, 2.8125f, 28, C::Notch,      28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"moto-g-power",       "Moto G Power",             P::Android, F::Phone,  1080, 2400, 395, 2.625f, 30, C::PunchHole,   20, 20, 32, 24, 32, 24, 24, false, N::Gesture,     false},
    {"android-budget",     "Budget Android (3 buttons)", P::Android, F::Phone,  720, 1600, 270, 1.875f, 20, C::Notch,      26, 22, 30, 48, 30, 48, 24, false, N::ThreeButton, false},
    // ---- foldables ----
    {"galaxy-z-fold-open", "Galaxy Z Fold (open)",     P::Android, F::Foldable, 1812, 2176, 374, 2.5f, 20, C::None,         0,  0, 24, 24,  0, 24, 24, false, N::Gesture,     true},
    {"galaxy-z-fold-cover", "Galaxy Z Fold (cover)",   P::Android, F::Foldable,  904, 2316, 402, 2.5f, 22, C::PunchHole,   16, 16, 30, 24, 30, 24, 24, false, N::Gesture,     false},
    {"pixel-fold-cover",   "Pixel Fold (cover)",       P::Android, F::Foldable, 1080, 2092, 408, 2.625f, 30, C::PunchHole, 18, 18, 30, 24, 30, 24, 24, false, N::Gesture,     false},
    // ---- more tablets ----
    {"ipad-pro-13",        "iPad Pro 13\" (M4)",       P::Ios, F::Tablet,     2064, 2752, 264, 2.0f,   18, C::None,         0,  0, 24, 20,  0, 20, 24, false, N::Gesture,     true},
    {"ipad-9",             "iPad (9th gen, home button)", P::Ios, F::Tablet,  1620, 2160, 264, 2.0f,    0, C::HomeButton,   0,  0, 20,  0,  0,  0, 20, false, N::HomeButton,  true},
    {"pixel-tablet",       "Pixel Tablet",             P::Android, F::Tablet, 1600, 2560, 276, 2.0f,   16, C::None,         0,  0, 24, 24,  0, 24, 24, false, N::Gesture,     true},
    {"galaxy-tab-a9-plus", "Galaxy Tab A9+",           P::Android, F::Tablet, 1200, 1920, 207, 1.5f,   12, C::None,         0,  0, 24, 48,  0, 48, 24, false, N::ThreeButton, true},
    // ---- 2026-11-30: about eight years of devices, from the iPhone 8 and Pixel 3 to the iPhone 17 and Pixel 10 (the owner's
    //      "add more phone options from the latest to oldest"). Screen pixels, density and size are the makers' published figures,
    //      typed by us (not re-checked one by one against the makers' pages); the safe-area numbers follow the platform's published
    //      bar heights per family, and what no maker publishes is marked in kInfo's estimated bits. ----
    {"iphone-17-pro-max", "iPhone 17 Pro Max", P::Ios, F::Phone, 1320, 2868, 460, 3.0f, 55, C::Island, 125, 37, 62, 34, 62, 21, 0, true, N::Gesture, false},
    {"iphone-17-pro", "iPhone 17 Pro", P::Ios, F::Phone, 1206, 2622, 460, 3.0f, 55, C::Island, 125, 37, 62, 34, 62, 21, 0, true, N::Gesture, false},
    {"iphone-air", "iPhone Air", P::Ios, F::Phone, 1260, 2736, 460, 3.0f, 55, C::Island, 125, 37, 62, 34, 62, 21, 0, true, N::Gesture, false},
    {"iphone-17", "iPhone 17", P::Ios, F::Phone, 1206, 2622, 460, 3.0f, 55, C::Island, 125, 37, 62, 34, 62, 21, 0, true, N::Gesture, false},
    {"iphone-14-pro", "iPhone 14 Pro", P::Ios, F::Phone, 1179, 2556, 460, 3.0f, 55, C::Island, 125, 37, 59, 34, 59, 21, 0, true, N::Gesture, false},
    {"iphone-14-pro-max", "iPhone 14 Pro Max", P::Ios, F::Phone, 1290, 2796, 460, 3.0f, 55, C::Island, 125, 37, 59, 34, 59, 21, 0, true, N::Gesture, false},
    {"iphone-14-plus", "iPhone 14 Plus / 13 Pro Max", P::Ios, F::Phone, 1284, 2778, 458, 3.0f, 47, C::Notch, 162, 33, 47, 34, 47, 21, 0, true, N::Gesture, false},
    {"iphone-se-3", "iPhone SE (3rd gen)", P::Ios, F::Phone, 750, 1334, 326, 2.0f, 0, C::HomeButton, 0, 0, 20, 0, 0, 0, 0, false, N::HomeButton, false},
    {"iphone-13-pro", "iPhone 13 Pro", P::Ios, F::Phone, 1170, 2532, 460, 3.0f, 47, C::Notch, 162, 33, 47, 34, 47, 21, 0, true, N::Gesture, false},
    {"iphone-12", "iPhone 12 / 12 Pro", P::Ios, F::Phone, 1170, 2532, 460, 3.0f, 47, C::Notch, 209, 30, 47, 34, 47, 21, 0, true, N::Gesture, false},
    {"iphone-12-mini", "iPhone 12 mini", P::Ios, F::Phone, 1080, 2340, 476, 2.88f, 44, C::Notch, 209, 30, 50, 34, 50, 21, 0, true, N::Gesture, false},
    {"iphone-12-pro-max", "iPhone 12 Pro Max", P::Ios, F::Phone, 1284, 2778, 458, 3.0f, 47, C::Notch, 209, 30, 47, 34, 47, 21, 0, true, N::Gesture, false},
    {"iphone-11-pro-max", "iPhone 11 Pro Max / XS Max", P::Ios, F::Phone, 1242, 2688, 458, 3.0f, 39, C::Notch, 209, 30, 44, 34, 44, 21, 0, true, N::Gesture, false},
    {"iphone-8", "iPhone 8", P::Ios, F::Phone, 750, 1334, 326, 2.0f, 0, C::HomeButton, 0, 0, 20, 0, 0, 0, 0, false, N::HomeButton, false},
    {"ipad-pro-11-m4", "iPad Pro 11\" (M4)", P::Ios, F::Tablet, 1668, 2420, 264, 2.0f, 18, C::None, 0, 0, 24, 20, 0, 20, 24, false, N::Gesture, true},
    {"ipad-air-13", "iPad Air 13\" (M2)", P::Ios, F::Tablet, 2048, 2732, 264, 2.0f, 18, C::None, 0, 0, 24, 20, 0, 20, 24, false, N::Gesture, true},
    {"ipad-mini-7", "iPad mini (A17 Pro)", P::Ios, F::Tablet, 1488, 2266, 326, 2.0f, 18, C::None, 0, 0, 24, 20, 0, 20, 24, false, N::Gesture, true},
    {"ipad-a16", "iPad (A16)", P::Ios, F::Tablet, 1640, 2360, 264, 2.0f, 18, C::None, 0, 0, 24, 20, 0, 20, 24, false, N::Gesture, true},
    {"ipad-7", "iPad (7th gen)", P::Ios, F::Tablet, 1620, 2160, 264, 2.0f, 0, C::None, 0, 0, 20, 0, 0, 0, 20, false, N::HomeButton, true},
    {"pixel-10-pro-xl", "Pixel 10 Pro XL", P::Android, F::Phone, 1344, 2992, 486, 3.0f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-10-pro", "Pixel 10 Pro", P::Android, F::Phone, 1280, 2856, 495, 2.75f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-10", "Pixel 10", P::Android, F::Phone, 1080, 2424, 422, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-9a", "Pixel 9a", P::Android, F::Phone, 1080, 2424, 422, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-9-pro", "Pixel 9 Pro", P::Android, F::Phone, 1280, 2856, 495, 2.75f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-9-pro-fold", "Pixel 9 Pro Fold (open)", P::Android, F::Foldable, 2076, 2152, 373, 2.3f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"pixel-8a", "Pixel 8a", P::Android, F::Phone, 1080, 2400, 430, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-7-pro", "Pixel 7 Pro", P::Android, F::Phone, 1440, 3120, 512, 3.5f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-7", "Pixel 7", P::Android, F::Phone, 1080, 2400, 416, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-6a", "Pixel 6a", P::Android, F::Phone, 1080, 2400, 429, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-6-pro", "Pixel 6 Pro", P::Android, F::Phone, 1440, 3120, 512, 3.5f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-6", "Pixel 6", P::Android, F::Phone, 1080, 2400, 411, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-5", "Pixel 5", P::Android, F::Phone, 1080, 2340, 432, 2.75f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-4a", "Pixel 4a", P::Android, F::Phone, 1080, 2340, 443, 2.75f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"pixel-4-xl", "Pixel 4 XL", P::Android, F::Phone, 1440, 3040, 537, 3.5f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, false},
    {"pixel-4", "Pixel 4", P::Android, F::Phone, 1080, 2280, 444, 2.75f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, false},
    {"pixel-3a", "Pixel 3a", P::Android, F::Phone, 1080, 2220, 441, 2.75f, 14, C::None, 0, 0, 24, 48, 0, 48, 24, false, N::ThreeButton, false},
    {"pixel-3-xl", "Pixel 3 XL", P::Android, F::Phone, 1440, 2960, 523, 3.5f, 24, C::Notch, 60, 26, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"pixel-3", "Pixel 3", P::Android, F::Phone, 1080, 2160, 443, 2.75f, 14, C::None, 0, 0, 24, 48, 0, 48, 24, false, N::ThreeButton, false},
    {"galaxy-s25-ultra", "Galaxy S25 Ultra", P::Android, F::Phone, 1440, 3120, 498, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s25-edge", "Galaxy S25 Edge", P::Android, F::Phone, 1440, 3120, 505, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s25-plus", "Galaxy S25+", P::Android, F::Phone, 1440, 3120, 513, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s25", "Galaxy S25", P::Android, F::Phone, 1080, 2340, 416, 2.8125f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-z-fold7", "Galaxy Z Fold7 (open)", P::Android, F::Foldable, 1968, 2184, 368, 2.5f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"galaxy-z-flip7", "Galaxy Z Flip7 (open)", P::Android, F::Foldable, 1080, 2520, 397, 2.625f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-z-fold6", "Galaxy Z Fold6 (open)", P::Android, F::Foldable, 1856, 2160, 374, 2.5f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"galaxy-z-flip6", "Galaxy Z Flip6 (open)", P::Android, F::Foldable, 1080, 2640, 426, 2.8125f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s23-ultra", "Galaxy S23 Ultra", P::Android, F::Phone, 1440, 3088, 500, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s23", "Galaxy S23", P::Android, F::Phone, 1080, 2340, 425, 2.8125f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-z-fold4", "Galaxy Z Fold4 (open)", P::Android, F::Foldable, 1812, 2176, 373, 2.5f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"galaxy-z-flip4", "Galaxy Z Flip4 (open)", P::Android, F::Foldable, 1080, 2640, 425, 2.8125f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s22-ultra", "Galaxy S22 Ultra", P::Android, F::Phone, 1440, 3088, 500, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s22", "Galaxy S22", P::Android, F::Phone, 1080, 2340, 425, 2.8125f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s21-ultra", "Galaxy S21 Ultra", P::Android, F::Phone, 1440, 3200, 515, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s21", "Galaxy S21", P::Android, F::Phone, 1080, 2400, 421, 2.625f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-z-fold3", "Galaxy Z Fold3 (open)", P::Android, F::Foldable, 1768, 2208, 374, 2.5f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"galaxy-z-flip3", "Galaxy Z Flip3 (open)", P::Android, F::Foldable, 1080, 2640, 425, 2.8125f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-note20-ultra", "Galaxy Note20 Ultra", P::Android, F::Phone, 1440, 3088, 496, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-note20", "Galaxy Note20", P::Android, F::Phone, 1080, 2400, 393, 2.625f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s20-ultra", "Galaxy S20 Ultra", P::Android, F::Phone, 1440, 3200, 511, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s20", "Galaxy S20", P::Android, F::Phone, 1440, 3200, 563, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-z-fold2", "Galaxy Z Fold2 (open)", P::Android, F::Foldable, 1768, 2208, 373, 2.5f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"galaxy-note10-plus", "Galaxy Note10+", P::Android, F::Phone, 1440, 3040, 498, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-note10", "Galaxy Note10", P::Android, F::Phone, 1080, 2280, 401, 2.625f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"galaxy-s10-plus", "Galaxy S10+", P::Android, F::Phone, 1440, 3040, 522, 3.5f, 28, C::PunchHole, 20, 20, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"galaxy-s10", "Galaxy S10", P::Android, F::Phone, 1440, 3040, 550, 3.5f, 28, C::PunchHole, 20, 20, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"galaxy-s10e", "Galaxy S10e", P::Android, F::Phone, 1080, 2280, 438, 2.625f, 28, C::PunchHole, 20, 20, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"galaxy-a56", "Galaxy A56", P::Android, F::Phone, 1080, 2340, 385, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"galaxy-a36", "Galaxy A36", P::Android, F::Phone, 1080, 2340, 387, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"galaxy-a16", "Galaxy A16", P::Android, F::Phone, 1080, 2340, 385, 2.625f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"galaxy-a55", "Galaxy A55", P::Android, F::Phone, 1080, 2340, 390, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"galaxy-a35", "Galaxy A35", P::Android, F::Phone, 1080, 2340, 390, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"galaxy-a25", "Galaxy A25", P::Android, F::Phone, 1080, 2340, 396, 2.625f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"galaxy-a53", "Galaxy A53", P::Android, F::Phone, 1080, 2400, 405, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"galaxy-a52", "Galaxy A52", P::Android, F::Phone, 1080, 2400, 405, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"galaxy-a51", "Galaxy A51", P::Android, F::Phone, 1080, 2400, 405, 2.625f, 28, C::PunchHole, 20, 20, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"galaxy-a50", "Galaxy A50", P::Android, F::Phone, 1080, 2340, 403, 2.625f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"galaxy-a10", "Galaxy A10", P::Android, F::Phone, 720, 1520, 271, 1.75f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"galaxy-tab-s10-plus", "Galaxy Tab S10+", P::Android, F::Tablet, 1752, 2800, 266, 2.0f, 16, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"galaxy-tab-s8", "Galaxy Tab S8", P::Android, F::Tablet, 1600, 2560, 274, 2.0f, 16, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"galaxy-tab-s7", "Galaxy Tab S7", P::Android, F::Tablet, 1600, 2560, 274, 2.0f, 16, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"oneplus-13", "OnePlus 13", P::Android, F::Phone, 1440, 3168, 510, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"oneplus-11", "OnePlus 11", P::Android, F::Phone, 1440, 3216, 525, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"oneplus-10-pro", "OnePlus 10 Pro", P::Android, F::Phone, 1440, 3216, 525, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"oneplus-9", "OnePlus 9", P::Android, F::Phone, 1080, 2400, 402, 2.625f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"oneplus-8", "OnePlus 8", P::Android, F::Phone, 1080, 2400, 402, 2.625f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"oneplus-7-pro", "OnePlus 7 Pro", P::Android, F::Phone, 1440, 3120, 516, 3.5f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, false},
    {"oneplus-6t", "OnePlus 6T", P::Android, F::Phone, 1080, 2340, 402, 2.625f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"oneplus-pad", "OnePlus Pad", P::Android, F::Tablet, 2000, 2800, 296, 2.0f, 16, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"xiaomi-15", "Xiaomi 15", P::Android, F::Phone, 1200, 2670, 460, 3.0f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"xiaomi-13", "Xiaomi 13", P::Android, F::Phone, 1080, 2400, 414, 2.625f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"xiaomi-12", "Xiaomi 12", P::Android, F::Phone, 1080, 2400, 419, 2.625f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"xiaomi-mi-11", "Xiaomi Mi 11", P::Android, F::Phone, 1440, 3200, 515, 3.5f, 30, C::PunchHole, 16, 16, 28, 24, 28, 24, 24, false, N::Gesture, false},
    {"xiaomi-mi-9", "Xiaomi Mi 9", P::Android, F::Phone, 1080, 2340, 403, 2.625f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"redmi-note-13", "Redmi Note 13", P::Android, F::Phone, 1080, 2400, 395, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"redmi-note-12", "Redmi Note 12", P::Android, F::Phone, 1080, 2400, 395, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"redmi-note-10", "Redmi Note 10", P::Android, F::Phone, 1080, 2400, 409, 2.625f, 28, C::PunchHole, 20, 20, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"redmi-9a", "Redmi 9A", P::Android, F::Phone, 720, 1600, 269, 1.875f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"redmi-note-8", "Redmi Note 8", P::Android, F::Phone, 1080, 2340, 409, 2.625f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"xiaomi-pad-6", "Xiaomi Pad 6", P::Android, F::Tablet, 1800, 2880, 309, 2.0f, 16, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, true},
    {"moto-edge-50-pro", "Motorola Edge 50 Pro", P::Android, F::Phone, 1220, 2712, 446, 2.75f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"moto-razr-40-ultra", "Motorola Razr 40 Ultra (open)", P::Android, F::Foldable, 1080, 2640, 413, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"moto-edge-40", "Motorola Edge 40", P::Android, F::Phone, 1080, 2400, 402, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"moto-g84", "Moto G84", P::Android, F::Phone, 1080, 2400, 402, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"moto-edge-2020", "Motorola Edge (2020)", P::Android, F::Phone, 1080, 2340, 385, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"moto-g7", "Moto G7", P::Android, F::Phone, 1080, 2270, 403, 2.625f, 24, C::Notch, 28, 24, 32, 48, 32, 48, 24, false, N::ThreeButton, false},
    {"nothing-phone-3", "Nothing Phone (3)", P::Android, F::Phone, 1260, 2800, 460, 3.0f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"nothing-phone-2a", "Nothing Phone (2a)", P::Android, F::Phone, 1080, 2412, 395, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"nothing-phone-2", "Nothing Phone (2)", P::Android, F::Phone, 1080, 2412, 394, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"nothing-phone-1", "Nothing Phone (1)", P::Android, F::Phone, 1080, 2400, 402, 2.625f, 36, C::PunchHole, 20, 20, 32, 24, 32, 24, 24, false, N::Gesture, false},
    {"xperia-1-vi", "Sony Xperia 1 VI", P::Android, F::Phone, 1080, 2340, 395, 2.625f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, false},
    {"xperia-1-v", "Sony Xperia 1 V", P::Android, F::Phone, 1644, 3840, 643, 4.0f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, false},
    {"xperia-10-v", "Sony Xperia 10 V", P::Android, F::Phone, 1080, 2520, 457, 2.75f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, false},
    {"xperia-5-ii", "Sony Xperia 5 II", P::Android, F::Phone, 1080, 2520, 449, 2.75f, 20, C::None, 0, 0, 24, 24, 0, 24, 24, false, N::Gesture, false},
    {"xperia-1", "Sony Xperia 1", P::Android, F::Phone, 1644, 3840, 643, 4.0f, 14, C::None, 0, 0, 24, 48, 0, 48, 24, false, N::ThreeButton, false},
    {"lenovo-tab-m10-plus-3", "Lenovo Tab M10 Plus (3rd gen)", P::Android, F::Tablet, 1200, 2000, 225, 1.5f, 12, C::None, 0, 0, 24, 48, 0, 48, 24, false, N::ThreeButton, true},
};
constexpr int kLegacyCount = 24;

// Memory (MB, the makers' published figures; a row standing for several models takes the smallest), the screen's top
// refresh rate, and our own rough speed class. By id, so the screen table above stays as it was.
struct PerfRow { const char* id; int ramMB; int hz; Tier tier; };
const PerfRow kPerf[] = {
    {"iphone-16-pro", 8192, 120, Tier::High},   {"iphone-16-pro-max", 8192, 120, Tier::High},
    {"iphone-15", 6144, 60, Tier::High},        {"iphone-15-pro-max", 8192, 120, Tier::High},
    {"iphone-13", 4096, 60, Tier::Mid},         {"iphone-13-mini", 4096, 60, Tier::Mid},
    {"iphone-se", 3072, 60, Tier::Mid},         {"pixel-8", 8192, 120, Tier::High},
    {"pixel-8-pro", 12288, 120, Tier::High},    {"galaxy-s24", 8192, 120, Tier::High},
    {"galaxy-s24-ultra", 12288, 120, Tier::High}, {"galaxy-a54", 6144, 120, Tier::Mid},
    {"galaxy-z-flip", 8192, 120, Tier::High},   {"oneplus-12", 12288, 120, Tier::High},
    {"xiaomi-14", 12288, 120, Tier::High},      {"android-720p", 3072, 60, Tier::Low},
    {"android-16x9", 2048, 60, Tier::Low},      {"ipad-pro-12-9", 8192, 120, Tier::High},
    {"ipad-pro-11", 8192, 120, Tier::High},     {"ipad-air", 4096, 60, Tier::Mid},
    {"ipad-mini", 4096, 60, Tier::Mid},         {"galaxy-tab-s9", 8192, 120, Tier::High},
    {"pixel-fold", 12288, 120, Tier::High},     {"fire-hd-10", 3072, 60, Tier::Low},
    {"iphone-16e", 8192, 60, Tier::High},       {"iphone-16-plus", 6144, 60, Tier::High},
    {"iphone-x", 3072, 60, Tier::Low},          {"iphone-11", 4096, 60, Tier::Mid},
    {"iphone-8-plus", 3072, 60, Tier::Low},     {"pixel-9", 12288, 120, Tier::High},
    {"pixel-9-pro-xl", 16384, 120, Tier::High}, {"pixel-7a", 8192, 90, Tier::Mid},
    {"galaxy-s24-plus", 12288, 120, Tier::High}, {"galaxy-a15", 4096, 90, Tier::Low},
    {"moto-g-power", 4096, 90, Tier::Low},      {"android-budget", 2048, 60, Tier::Low},
    {"galaxy-z-fold-open", 12288, 120, Tier::High}, {"galaxy-z-fold-cover", 12288, 120, Tier::High},
    {"pixel-fold-cover", 12288, 120, Tier::High}, {"ipad-pro-13", 8192, 120, Tier::High},
    {"ipad-9", 3072, 60, Tier::Low},            {"pixel-tablet", 8192, 60, Tier::Mid},
    {"galaxy-tab-a9-plus", 4096, 90, Tier::Low},
    {"iphone-17-pro-max", 12288, 120, Tier::High},
    {"iphone-17-pro", 12288, 120, Tier::High},
    {"iphone-air", 12288, 120, Tier::High},
    {"iphone-17", 8192, 120, Tier::High},
    {"iphone-14-pro", 6144, 120, Tier::High},
    {"iphone-14-pro-max", 6144, 120, Tier::High},
    {"iphone-14-plus", 6144, 60, Tier::High},
    {"iphone-se-3", 4096, 60, Tier::Mid},
    {"iphone-13-pro", 6144, 120, Tier::High},
    {"iphone-12", 4096, 60, Tier::Mid},
    {"iphone-12-mini", 4096, 60, Tier::Mid},
    {"iphone-12-pro-max", 6144, 60, Tier::Mid},
    {"iphone-11-pro-max", 4096, 60, Tier::Low},
    {"iphone-8", 2048, 60, Tier::Low},
    {"ipad-pro-11-m4", 8192, 120, Tier::High},
    {"ipad-air-13", 8192, 60, Tier::High},
    {"ipad-mini-7", 8192, 60, Tier::High},
    {"ipad-a16", 6144, 60, Tier::Mid},
    {"ipad-7", 3072, 60, Tier::Low},
    {"pixel-10-pro-xl", 16384, 120, Tier::High},
    {"pixel-10-pro", 16384, 120, Tier::High},
    {"pixel-10", 12288, 120, Tier::High},
    {"pixel-9a", 8192, 120, Tier::High},
    {"pixel-9-pro", 16384, 120, Tier::High},
    {"pixel-9-pro-fold", 16384, 120, Tier::High},
    {"pixel-8a", 8192, 120, Tier::High},
    {"pixel-7-pro", 12288, 120, Tier::High},
    {"pixel-7", 8192, 90, Tier::High},
    {"pixel-6a", 6144, 60, Tier::Mid},
    {"pixel-6-pro", 12288, 120, Tier::High},
    {"pixel-6", 8192, 90, Tier::High},
    {"pixel-5", 8192, 90, Tier::Mid},
    {"pixel-4a", 6144, 60, Tier::Mid},
    {"pixel-4-xl", 6144, 90, Tier::Mid},
    {"pixel-4", 6144, 90, Tier::Mid},
    {"pixel-3a", 4096, 60, Tier::Low},
    {"pixel-3-xl", 4096, 60, Tier::Low},
    {"pixel-3", 4096, 60, Tier::Low},
    {"galaxy-s25-ultra", 12288, 120, Tier::High},
    {"galaxy-s25-edge", 12288, 120, Tier::High},
    {"galaxy-s25-plus", 12288, 120, Tier::High},
    {"galaxy-s25", 12288, 120, Tier::High},
    {"galaxy-z-fold7", 12288, 120, Tier::High},
    {"galaxy-z-flip7", 12288, 120, Tier::High},
    {"galaxy-z-fold6", 12288, 120, Tier::High},
    {"galaxy-z-flip6", 12288, 120, Tier::High},
    {"galaxy-s23-ultra", 8192, 120, Tier::High},
    {"galaxy-s23", 8192, 120, Tier::High},
    {"galaxy-z-fold4", 12288, 120, Tier::High},
    {"galaxy-z-flip4", 8192, 120, Tier::High},
    {"galaxy-s22-ultra", 8192, 120, Tier::High},
    {"galaxy-s22", 8192, 120, Tier::High},
    {"galaxy-s21-ultra", 12288, 120, Tier::High},
    {"galaxy-s21", 8192, 120, Tier::High},
    {"galaxy-z-fold3", 12288, 120, Tier::High},
    {"galaxy-z-flip3", 8192, 120, Tier::Mid},
    {"galaxy-note20-ultra", 12288, 120, Tier::Mid},
    {"galaxy-note20", 8192, 60, Tier::Mid},
    {"galaxy-s20-ultra", 12288, 120, Tier::Mid},
    {"galaxy-s20", 8192, 120, Tier::Mid},
    {"galaxy-z-fold2", 12288, 120, Tier::Mid},
    {"galaxy-note10-plus", 12288, 60, Tier::Mid},
    {"galaxy-note10", 8192, 60, Tier::Mid},
    {"galaxy-s10-plus", 8192, 60, Tier::Mid},
    {"galaxy-s10", 8192, 60, Tier::Mid},
    {"galaxy-s10e", 6144, 60, Tier::Mid},
    {"galaxy-a56", 8192, 120, Tier::Mid},
    {"galaxy-a36", 6144, 120, Tier::Mid},
    {"galaxy-a16", 4096, 90, Tier::Low},
    {"galaxy-a55", 8192, 120, Tier::Mid},
    {"galaxy-a35", 6144, 120, Tier::Mid},
    {"galaxy-a25", 6144, 120, Tier::Low},
    {"galaxy-a53", 6144, 120, Tier::Mid},
    {"galaxy-a52", 6144, 90, Tier::Low},
    {"galaxy-a51", 4096, 60, Tier::Low},
    {"galaxy-a50", 4096, 60, Tier::Low},
    {"galaxy-a10", 2048, 60, Tier::Low},
    {"galaxy-tab-s10-plus", 12288, 120, Tier::High},
    {"galaxy-tab-s8", 8192, 120, Tier::High},
    {"galaxy-tab-s7", 6144, 120, Tier::Mid},
    {"oneplus-13", 12288, 120, Tier::High},
    {"oneplus-11", 8192, 120, Tier::High},
    {"oneplus-10-pro", 8192, 120, Tier::High},
    {"oneplus-9", 8192, 120, Tier::Mid},
    {"oneplus-8", 8192, 90, Tier::Mid},
    {"oneplus-7-pro", 6144, 90, Tier::Mid},
    {"oneplus-6t", 6144, 60, Tier::Low},
    {"oneplus-pad", 8192, 120, Tier::High},
    {"xiaomi-15", 12288, 120, Tier::High},
    {"xiaomi-13", 8192, 120, Tier::High},
    {"xiaomi-12", 8192, 120, Tier::High},
    {"xiaomi-mi-11", 8192, 120, Tier::Mid},
    {"xiaomi-mi-9", 6144, 60, Tier::Mid},
    {"redmi-note-13", 6144, 120, Tier::Low},
    {"redmi-note-12", 4096, 120, Tier::Low},
    {"redmi-note-10", 4096, 60, Tier::Low},
    {"redmi-9a", 2048, 60, Tier::Low},
    {"redmi-note-8", 4096, 60, Tier::Low},
    {"xiaomi-pad-6", 6144, 120, Tier::High},
    {"moto-edge-50-pro", 12288, 120, Tier::Mid},
    {"moto-razr-40-ultra", 8192, 120, Tier::High},
    {"moto-edge-40", 8192, 120, Tier::Mid},
    {"moto-g84", 12288, 120, Tier::Low},
    {"moto-edge-2020", 6144, 90, Tier::Mid},
    {"moto-g7", 4096, 60, Tier::Low},
    {"nothing-phone-3", 12288, 120, Tier::High},
    {"nothing-phone-2a", 8192, 120, Tier::Mid},
    {"nothing-phone-2", 8192, 120, Tier::High},
    {"nothing-phone-1", 8192, 120, Tier::Mid},
    {"xperia-1-vi", 12288, 120, Tier::High},
    {"xperia-1-v", 12288, 120, Tier::High},
    {"xperia-10-v", 6144, 60, Tier::Low},
    {"xperia-5-ii", 8192, 120, Tier::Mid},
    {"xperia-1", 6144, 60, Tier::Mid},
    {"lenovo-tab-m10-plus-3", 4096, 60, Tier::Low},
};

// Maker, release, screen size, the OS it shipped with, and which values are estimates (kEst... bits). By id, like kPerf.
struct InfoRow { const char* id; const char* maker; int year, month; float inches; const char* os; std::uint32_t est; };
const InfoRow kInfo[] = {
    {"iphone-16-pro", "Apple", 2024, 9, 6.3f, "iOS 18", 9},
    {"iphone-16-pro-max", "Apple", 2024, 9, 6.9f, "iOS 18", 9},
    {"iphone-15", "Apple", 2023, 9, 6.1f, "iOS 17", 9},
    {"iphone-15-pro-max", "Apple", 2023, 9, 6.7f, "iOS 17", 9},
    {"iphone-13", "Apple", 2021, 9, 6.1f, "iOS 15", 9},
    {"iphone-13-mini", "Apple", 2021, 9, 5.4f, "iOS 15", 9},
    {"iphone-se", "Apple", 2020, 4, 4.7f, "iOS 13", 9},
    {"pixel-8", "Google", 2023, 10, 6.2f, "Android 14", 7},
    {"pixel-8-pro", "Google", 2023, 10, 6.7f, "Android 14", 7},
    {"galaxy-s24", "Samsung", 2024, 1, 6.2f, "Android 14", 7},
    {"galaxy-s24-ultra", "Samsung", 2024, 1, 6.8f, "Android 14", 7},
    {"galaxy-a54", "Samsung", 2023, 3, 6.4f, "Android 13", 7},
    {"galaxy-z-flip", "Samsung", 2023, 8, 6.7f, "Android 13", 7},
    {"oneplus-12", "OnePlus", 2024, 1, 6.82f, "Android 14", 7},
    {"xiaomi-14", "Xiaomi", 2023, 10, 6.36f, "Android 14", 7},
    {"android-720p", "Generic", 2021, 1, 6.5f, "Android 11", 23},
    {"android-16x9", "Generic", 2017, 1, 5.0f, "Android 7", 23},
    {"ipad-pro-12-9", "Apple", 2018, 11, 12.9f, "iOS 12", 9},
    {"ipad-pro-11", "Apple", 2018, 11, 11.0f, "iOS 12", 9},
    {"ipad-air", "Apple", 2020, 10, 10.9f, "iPadOS 14", 9},
    {"ipad-mini", "Apple", 2021, 9, 8.3f, "iPadOS 15", 9},
    {"galaxy-tab-s9", "Samsung", 2023, 8, 11.0f, "Android 13", 7},
    {"pixel-fold", "Google", 2023, 6, 7.6f, "Android 13", 7},
    {"fire-hd-10", "Amazon", 2021, 5, 10.1f, "Fire OS 7", 7},
    {"iphone-16e", "Apple", 2025, 2, 6.1f, "iOS 18", 9},
    {"iphone-16-plus", "Apple", 2023, 9, 6.7f, "iOS 17", 9},
    {"iphone-x", "Apple", 2017, 11, 5.8f, "iOS 11", 9},
    {"iphone-11", "Apple", 2018, 10, 6.1f, "iOS 12", 9},
    {"iphone-8-plus", "Apple", 2017, 9, 5.5f, "iOS 11", 9},
    {"pixel-9", "Google", 2024, 8, 6.3f, "Android 14", 7},
    {"pixel-9-pro-xl", "Google", 2024, 8, 6.8f, "Android 14", 7},
    {"pixel-7a", "Google", 2023, 5, 6.1f, "Android 13", 7},
    {"galaxy-s24-plus", "Samsung", 2024, 1, 6.7f, "Android 14", 7},
    {"galaxy-a15", "Samsung", 2023, 12, 6.5f, "Android 14", 7},
    {"moto-g-power", "Motorola", 2023, 4, 6.5f, "Android 13", 23},
    {"android-budget", "Generic", 2020, 1, 6.5f, "Android 10", 23},
    {"galaxy-z-fold-open", "Samsung", 2023, 8, 7.6f, "Android 13", 7},
    {"galaxy-z-fold-cover", "Samsung", 2023, 8, 6.2f, "Android 13", 7},
    {"pixel-fold-cover", "Google", 2023, 6, 5.8f, "Android 13", 7},
    {"ipad-pro-13", "Apple", 2024, 5, 13.0f, "iPadOS 17", 9},
    {"ipad-9", "Apple", 2021, 9, 10.2f, "iPadOS 15", 9},
    {"pixel-tablet", "Google", 2023, 6, 10.95f, "Android 13", 7},
    {"galaxy-tab-a9-plus", "Samsung", 2023, 10, 11.0f, "Android 13", 7},
    {"iphone-17-pro-max", "Apple", 2025, 9, 6.9f, "iOS 26", 9},
    {"iphone-17-pro", "Apple", 2025, 9, 6.3f, "iOS 26", 9},
    {"iphone-air", "Apple", 2025, 9, 6.5f, "iOS 26", 11},
    {"iphone-17", "Apple", 2025, 9, 6.3f, "iOS 26", 9},
    {"iphone-14-pro", "Apple", 2022, 9, 6.1f, "iOS 16", 9},
    {"iphone-14-pro-max", "Apple", 2022, 9, 6.7f, "iOS 16", 9},
    {"iphone-14-plus", "Apple", 2022, 10, 6.7f, "iOS 16", 9},
    {"iphone-se-3", "Apple", 2022, 3, 4.7f, "iOS 15", 8},
    {"iphone-13-pro", "Apple", 2021, 9, 6.1f, "iOS 15", 9},
    {"iphone-12", "Apple", 2020, 10, 6.1f, "iOS 14", 9},
    {"iphone-12-mini", "Apple", 2020, 11, 5.4f, "iOS 14", 9},
    {"iphone-12-pro-max", "Apple", 2020, 11, 6.7f, "iOS 14", 9},
    {"iphone-11-pro-max", "Apple", 2018, 9, 6.5f, "iOS 12", 9},
    {"iphone-8", "Apple", 2017, 9, 4.7f, "iOS 11", 8},
    {"ipad-pro-11-m4", "Apple", 2024, 5, 11.1f, "iPadOS 17", 9},
    {"ipad-air-13", "Apple", 2024, 5, 13.0f, "iPadOS 17", 9},
    {"ipad-mini-7", "Apple", 2024, 10, 8.3f, "iPadOS 18", 9},
    {"ipad-a16", "Apple", 2025, 3, 11.0f, "iPadOS 18", 9},
    {"ipad-7", "Apple", 2019, 9, 10.2f, "iPadOS 13", 8},
    {"pixel-10-pro-xl", "Google", 2025, 8, 6.8f, "Android 16", 7},
    {"pixel-10-pro", "Google", 2025, 8, 6.3f, "Android 16", 7},
    {"pixel-10", "Google", 2025, 8, 6.3f, "Android 16", 7},
    {"pixel-9a", "Google", 2025, 4, 6.3f, "Android 15", 7},
    {"pixel-9-pro", "Google", 2024, 8, 6.3f, "Android 14", 7},
    {"pixel-9-pro-fold", "Google", 2024, 9, 8.0f, "Android 14", 3},
    {"pixel-8a", "Google", 2024, 5, 6.1f, "Android 14", 7},
    {"pixel-7-pro", "Google", 2022, 10, 6.7f, "Android 13", 7},
    {"pixel-7", "Google", 2022, 10, 6.3f, "Android 13", 7},
    {"pixel-6a", "Google", 2022, 7, 6.1f, "Android 12", 7},
    {"pixel-6-pro", "Google", 2021, 10, 6.7f, "Android 12", 7},
    {"pixel-6", "Google", 2021, 10, 6.4f, "Android 12", 7},
    {"pixel-5", "Google", 2020, 10, 6.0f, "Android 11", 7},
    {"pixel-4a", "Google", 2020, 8, 5.8f, "Android 10", 7},
    {"pixel-4-xl", "Google", 2019, 10, 6.3f, "Android 10", 3},
    {"pixel-4", "Google", 2019, 10, 5.7f, "Android 10", 3},
    {"pixel-3a", "Google", 2019, 5, 5.6f, "Android 9", 3},
    {"pixel-3-xl", "Google", 2018, 10, 6.3f, "Android 9", 7},
    {"pixel-3", "Google", 2018, 10, 5.5f, "Android 9", 3},
    {"galaxy-s25-ultra", "Samsung", 2025, 2, 6.9f, "Android 15", 7},
    {"galaxy-s25-edge", "Samsung", 2025, 5, 6.7f, "Android 15", 7},
    {"galaxy-s25-plus", "Samsung", 2025, 2, 6.7f, "Android 15", 7},
    {"galaxy-s25", "Samsung", 2025, 2, 6.2f, "Android 15", 7},
    {"galaxy-z-fold7", "Samsung", 2025, 7, 8.0f, "Android 16", 3},
    {"galaxy-z-flip7", "Samsung", 2025, 7, 6.9f, "Android 16", 7},
    {"galaxy-z-fold6", "Samsung", 2024, 7, 7.6f, "Android 14", 3},
    {"galaxy-z-flip6", "Samsung", 2024, 7, 6.7f, "Android 14", 7},
    {"galaxy-s23-ultra", "Samsung", 2023, 2, 6.8f, "Android 13", 7},
    {"galaxy-s23", "Samsung", 2023, 2, 6.1f, "Android 13", 7},
    {"galaxy-z-fold4", "Samsung", 2022, 8, 7.6f, "Android 12", 3},
    {"galaxy-z-flip4", "Samsung", 2022, 8, 6.7f, "Android 12", 7},
    {"galaxy-s22-ultra", "Samsung", 2022, 2, 6.8f, "Android 12", 7},
    {"galaxy-s22", "Samsung", 2022, 2, 6.1f, "Android 12", 7},
    {"galaxy-s21-ultra", "Samsung", 2021, 1, 6.8f, "Android 11", 7},
    {"galaxy-s21", "Samsung", 2021, 1, 6.2f, "Android 11", 7},
    {"galaxy-z-fold3", "Samsung", 2021, 8, 7.6f, "Android 11", 3},
    {"galaxy-z-flip3", "Samsung", 2021, 8, 6.7f, "Android 11", 7},
    {"galaxy-note20-ultra", "Samsung", 2020, 8, 6.9f, "Android 10", 7},
    {"galaxy-note20", "Samsung", 2020, 8, 6.7f, "Android 10", 7},
    {"galaxy-s20-ultra", "Samsung", 2020, 3, 6.9f, "Android 10", 7},
    {"galaxy-s20", "Samsung", 2020, 3, 6.2f, "Android 10", 7},
    {"galaxy-z-fold2", "Samsung", 2020, 9, 7.6f, "Android 10", 3},
    {"galaxy-note10-plus", "Samsung", 2019, 8, 6.8f, "Android 9", 7},
    {"galaxy-note10", "Samsung", 2019, 8, 6.3f, "Android 9", 7},
    {"galaxy-s10-plus", "Samsung", 2019, 3, 6.4f, "Android 9", 7},
    {"galaxy-s10", "Samsung", 2019, 3, 6.1f, "Android 9", 7},
    {"galaxy-s10e", "Samsung", 2019, 3, 5.8f, "Android 9", 7},
    {"galaxy-a56", "Samsung", 2025, 3, 6.7f, "Android 15", 7},
    {"galaxy-a36", "Samsung", 2025, 3, 6.7f, "Android 15", 7},
    {"galaxy-a16", "Samsung", 2024, 10, 6.7f, "Android 14", 7},
    {"galaxy-a55", "Samsung", 2024, 3, 6.6f, "Android 14", 7},
    {"galaxy-a35", "Samsung", 2024, 3, 6.6f, "Android 14", 7},
    {"galaxy-a25", "Samsung", 2023, 12, 6.5f, "Android 14", 7},
    {"galaxy-a53", "Samsung", 2022, 3, 6.5f, "Android 12", 7},
    {"galaxy-a52", "Samsung", 2021, 3, 6.5f, "Android 11", 7},
    {"galaxy-a51", "Samsung", 2019, 12, 6.5f, "Android 10", 7},
    {"galaxy-a50", "Samsung", 2019, 3, 6.4f, "Android 9", 7},
    {"galaxy-a10", "Samsung", 2019, 3, 6.2f, "Android 9", 7},
    {"galaxy-tab-s10-plus", "Samsung", 2024, 10, 12.4f, "Android 14", 3},
    {"galaxy-tab-s8", "Samsung", 2022, 2, 11.0f, "Android 12", 3},
    {"galaxy-tab-s7", "Samsung", 2020, 8, 11.0f, "Android 10", 3},
    {"oneplus-13", "OnePlus", 2025, 1, 6.82f, "Android 15", 7},
    {"oneplus-11", "OnePlus", 2023, 2, 6.7f, "Android 13", 7},
    {"oneplus-10-pro", "OnePlus", 2022, 3, 6.7f, "Android 12", 7},
    {"oneplus-9", "OnePlus", 2021, 3, 6.55f, "Android 11", 7},
    {"oneplus-8", "OnePlus", 2020, 4, 6.55f, "Android 10", 7},
    {"oneplus-7-pro", "OnePlus", 2019, 5, 6.67f, "Android 9", 3},
    {"oneplus-6t", "OnePlus", 2018, 11, 6.41f, "Android 9", 7},
    {"oneplus-pad", "OnePlus", 2023, 4, 11.61f, "Android 13", 3},
    {"xiaomi-15", "Xiaomi", 2024, 10, 6.36f, "Android 15", 7},
    {"xiaomi-13", "Xiaomi", 2022, 12, 6.36f, "Android 13", 7},
    {"xiaomi-12", "Xiaomi", 2022, 3, 6.28f, "Android 12", 7},
    {"xiaomi-mi-11", "Xiaomi", 2021, 1, 6.81f, "Android 11", 7},
    {"xiaomi-mi-9", "Xiaomi", 2019, 2, 6.39f, "Android 9", 7},
    {"redmi-note-13", "Xiaomi", 2024, 1, 6.67f, "Android 13", 7},
    {"redmi-note-12", "Xiaomi", 2023, 3, 6.67f, "Android 13", 7},
    {"redmi-note-10", "Xiaomi", 2021, 3, 6.43f, "Android 11", 7},
    {"redmi-9a", "Xiaomi", 2020, 7, 6.53f, "Android 10", 7},
    {"redmi-note-8", "Xiaomi", 2019, 8, 6.3f, "Android 9", 7},
    {"xiaomi-pad-6", "Xiaomi", 2023, 4, 11.0f, "Android 13", 3},
    {"moto-edge-50-pro", "Motorola", 2024, 4, 6.7f, "Android 14", 7},
    {"moto-razr-40-ultra", "Motorola", 2023, 6, 6.9f, "Android 13", 7},
    {"moto-edge-40", "Motorola", 2023, 5, 6.55f, "Android 13", 7},
    {"moto-g84", "Motorola", 2023, 9, 6.55f, "Android 13", 7},
    {"moto-edge-2020", "Motorola", 2020, 5, 6.7f, "Android 10", 7},
    {"moto-g7", "Motorola", 2019, 2, 6.2f, "Android 9", 7},
    {"nothing-phone-3", "Nothing", 2025, 7, 6.67f, "Android 15", 7},
    {"nothing-phone-2a", "Nothing", 2024, 3, 6.7f, "Android 14", 7},
    {"nothing-phone-2", "Nothing", 2023, 7, 6.7f, "Android 13", 7},
    {"nothing-phone-1", "Nothing", 2022, 7, 6.55f, "Android 12", 7},
    {"xperia-1-vi", "Sony", 2024, 6, 6.5f, "Android 14", 3},
    {"xperia-1-v", "Sony", 2023, 6, 6.5f, "Android 13", 3},
    {"xperia-10-v", "Sony", 2023, 6, 6.1f, "Android 13", 3},
    {"xperia-5-ii", "Sony", 2020, 10, 6.1f, "Android 10", 3},
    {"xperia-1", "Sony", 2019, 5, 6.5f, "Android 9", 3},
    {"lenovo-tab-m10-plus-3", "Lenovo", 2022, 4, 10.61f, "Android 12", 3},
};

DeviceSpec FromRow(const Row& r) {
    DeviceSpec d;
    d.id = r.id; d.name = r.name; d.platform = r.platform; d.form = r.form;
    d.width = r.w; d.height = r.h; d.ppi = r.ppi; d.scale = r.scale; d.cornerPt = r.corner;
    d.cutout = r.cutout; d.cutoutWPt = r.cutW; d.cutoutHPt = r.cutH;
    d.topPt = r.top; d.bottomPt = r.bottom; d.landSidePt = r.landSide; d.landBottomPt = r.landBottom; d.landTopPt = r.landTop;
    d.bothSides = r.bothSides; d.nav = r.nav; d.upsideDown = r.upsideDown;
    for (const PerfRow& p : kPerf)
        if (d.id == p.id) { d.ramMB = p.ramMB; d.refreshHz = p.hz; d.tier = p.tier; break; }
    for (const InfoRow& i : kInfo)
        if (d.id == i.id) { d.maker = i.maker; d.year = i.year; d.month = i.month; d.inches = i.inches; d.osAtLaunch = i.os; d.estimated = i.est; break; }
    return d;
}

float Clampf(float v, float lo, float hi) { return !(v >= lo) ? lo : (v > hi ? hi : v); }

}  // namespace

const std::vector<DeviceSpec>& Devices() {
    static const std::vector<DeviceSpec> all = [] {
        std::vector<DeviceSpec> v;
        for (const Row& r : kRows) v.push_back(FromRow(r));
        return v;
    }();
    return all;
}

std::string EstimatedText(std::uint32_t bits) {
    static const char* kNames[] = {"corner", "insets", "cut-out", "memory", "release date"};
    std::string out;
    for (int i = 0; i < 5; ++i) if (bits & (1u << i)) { if (!out.empty()) out += ", "; out += kNames[i]; }
    return out;
}

std::vector<const DeviceSpec*> PickerOrder(const std::string& search) {
    static const char* kMakers[] = {"Apple", "Google", "Samsung", "OnePlus", "Xiaomi", "Motorola", "Nothing", "Sony"};
    auto rank = [](const std::string& m) {
        for (int i = 0; i < 8; ++i) if (m == kMakers[i]) return i;
        return m == "Generic" ? 100 : 50;
    };
    auto lower = [](std::string t) { for (char& c : t) c = (char)std::tolower((unsigned char)c); return t; };
    std::vector<std::string> words;
    {
        std::istringstream in(lower(search));
        std::string w;
        while (in >> w) words.push_back(w);
    }
    std::vector<const DeviceSpec*> out;
    for (const DeviceSpec& d : Devices()) {
        const std::string hay = lower(d.name + " " + d.maker + " " + d.id + " " + std::to_string(d.year));
        bool keep = true;
        for (const std::string& w : words) if (hay.find(w) == std::string::npos) { keep = false; break; }
        if (keep) out.push_back(&d);
    }
    std::stable_sort(out.begin(), out.end(), [&](const DeviceSpec* a, const DeviceSpec* b) {
        const int ra = rank(a->maker), rb = rank(b->maker);
        if (ra != rb) return ra < rb;
        if (ra == 50 && a->maker != b->maker) return a->maker < b->maker;
        const int da = a->year * 12 + a->month, db = b->year * 12 + b->month;
        if (da != db) return da > db;
        return a->name < b->name;
    });
    return out;
}

const DeviceSpec* FindDevice(const std::string& id, const DeviceSpec* custom) {
    if (id.empty()) return nullptr;
    if (id == "custom") return custom;
    for (const DeviceSpec& d : Devices()) if (d.id == id) return &d;
    return nullptr;
}
const DeviceSpec* FindDevice(const std::string& id, const Settings& s) {
    if (id.empty()) return nullptr;
    if (id == "custom") return &s.custom;
    for (const DeviceSpec& d : s.moreCustom) if (d.id == id) return &d;
    return FindDevice(id, nullptr);
}
std::string CustomDeviceId(int n) { return n <= 0 ? std::string("custom") : "custom" + std::to_string(n + 1); }

std::string LegacyDeviceId(int index) {
    if (index < 1 || index > kLegacyCount) return {};
    return kRows[index - 1].id;
}
int LegacyDeviceIndex(const std::string& id) {
    for (int i = 0; i < kLegacyCount; ++i) if (id == kRows[i].id) return i + 1;
    return 0;
}
std::string LegacyShortListId(int value) {
    static const int kOld[] = {0, 3, 4, 5, 7, 8, 10, 16, 20, 21, 22};   // the short list's entries in the old list
    if (value < 0 || value >= (int)(sizeof(kOld) / sizeof(kOld[0]))) return {};
    return LegacyDeviceId(kOld[value]);
}

DeviceSpec DefaultCustomDevice() {
    DeviceSpec d = FromRow(kRows[7]);   // a Pixel-8-shaped phone
    d.id = "custom"; d.name = "Custom device";
    return d;
}
void ClampCustomDevice(DeviceSpec& d) {
    bool okId = d.id == "custom";
    for (int n = 1; n < kMaxCustomDevices && !okId; ++n) okId = d.id == CustomDeviceId(n);
    if (!okId) d.id = "custom";
    d.ramMB = std::clamp(d.ramMB, 256, 65536);
    d.refreshHz = std::clamp(d.refreshHz, 24, 240);
    if ((int)d.tier > 2) d.tier = Tier::Mid;
    if (d.name.empty()) d.name = "Custom device";
    d.width = std::clamp(d.width, 64, 8192);
    d.height = std::clamp(d.height, 64, 8192);
    d.ppi = Clampf(d.ppi, 50.0f, 1000.0f);
    d.scale = Clampf(d.scale, 0.5f, 5.0f);
    const float shortPt = (float)std::min(d.width, d.height) / d.scale, longPt = (float)std::max(d.width, d.height) / d.scale;
    d.cornerPt = Clampf(d.cornerPt, 0.0f, shortPt * 0.2f);
    d.cutoutWPt = Clampf(d.cutoutWPt, 0.0f, shortPt * 0.6f);
    d.cutoutHPt = Clampf(d.cutoutHPt, 0.0f, longPt * 0.1f);
    const float halfShort = shortPt * 0.5f - 1.0f, halfLong = longPt * 0.5f - 1.0f;
    d.topPt = Clampf(d.topPt, 0.0f, halfLong * 0.5f);
    d.bottomPt = Clampf(d.bottomPt, 0.0f, halfLong * 0.5f);
    d.landSidePt = Clampf(d.landSidePt, 0.0f, halfLong * 0.5f);
    d.landBottomPt = Clampf(d.landBottomPt, 0.0f, halfShort * 0.5f);
    d.landTopPt = Clampf(d.landTopPt, 0.0f, halfShort * 0.5f);
    if (d.cutout != Cutout::None && d.cutout != Cutout::HomeButton) d.cutoutHPt = std::min(d.cutoutHPt, d.topPt);
}

const char* PlatformName(Platform p) { return p == Platform::Ios ? "iOS" : "Android"; }
const char* FormName(Form f) { return f == Form::Tablet ? "Tablet" : f == Form::Foldable ? "Foldable" : "Phone"; }
const char* CutoutName(Cutout c) {
    switch (c) {
        case Cutout::Notch: return "Notch";
        case Cutout::Island: return "Pill (island)";
        case Cutout::PunchHole: return "Punch hole";
        case Cutout::HomeButton: return "Home button";
        default: return "None";
    }
}
const char* OrientationName(Orientation o) {
    switch (o) {
        case Orientation::LandscapeLeft: return "Landscape left";
        case Orientation::PortraitUpsideDown: return "Portrait upside down";
        case Orientation::LandscapeRight: return "Landscape right";
        default: return "Portrait";
    }
}
int OrientationDegrees(Orientation o) { return (int)o * 90; }
Orientation TurnLeft(Orientation o) { return (Orientation)(((int)o + 1) % 4); }
Orientation TurnRight(Orientation o) { return (Orientation)(((int)o + 3) % 4); }

void ScreenPixels(const DeviceSpec& d, Orientation o, int& w, int& h) {
    w = IsLandscape(o) ? d.height : d.width;
    h = IsLandscape(o) ? d.width : d.height;
}

float StatusBarPx(const DeviceSpec& d, Orientation o) {
    return (IsLandscape(o) ? d.landTopPt : d.topPt) * d.scale;
}
float HomeBarPx(const DeviceSpec& d, Orientation o) {
    return (IsLandscape(o) ? d.landBottomPt : d.bottomPt) * d.scale;
}
float CornerPx(const DeviceSpec& d) { return d.cornerPt * d.scale; }

Insets SafeInsetsPx(const DeviceSpec& d, Orientation o) {
    // The camera is fixed to the device and turns with it; the status bar stays at the top of the screen and the home
    // indicator / navigation bar at its bottom, whichever way the device is turned.
    const float s = d.scale;
    Insets r;
    switch (o) {
        case Orientation::Portrait:
            r.top = d.topPt * s; r.bottom = d.bottomPt * s;
            break;
        case Orientation::PortraitUpsideDown:
            r.top = d.topPt * s;   // the status bar (the camera is now at the bottom)
            r.bottom = std::max(d.bottomPt, d.cutout == Cutout::HomeButton || d.cutout == Cutout::None ? 0.0f : d.topPt) * s;
            break;
        case Orientation::LandscapeLeft:
        case Orientation::LandscapeRight: {
            r.top = d.landTopPt * s; r.bottom = d.landBottomPt * s;
            const float side = d.landSidePt * s;
            if (d.bothSides) { r.left = r.right = side; }
            else if (o == Orientation::LandscapeLeft) r.left = side;   // the top edge (the camera) is on the left
            else r.right = side;
        } break;
    }
    return r;
}

CutoutShape CutoutPx(const DeviceSpec& d, Orientation o) {
    CutoutShape c;
    c.kind = d.cutout;
    if (d.cutout == Cutout::None || d.cutout == Cutout::HomeButton) return c;
    int w = 0, h = 0;
    ScreenPixels(d, o, w, h);
    const float s = d.scale;
    float along = d.cutoutWPt * s, across = d.cutoutHPt * s, off = 0.0f;   // along the edge, into the screen, gap from the edge
    switch (d.cutout) {
        case Cutout::Island: off = 11.0f * s; c.radius = across * 0.5f; break;
        case Cutout::PunchHole: off = std::max(0.0f, d.topPt * s * 0.5f - across * 0.5f); c.radius = across * 0.5f; break;
        default: c.radius = across * 0.45f; break;   // a notch hangs from the edge
    }
    // In portrait the camera is centred on the top edge: x from the middle, y from the top.
    Box b;
    switch (o) {
        case Orientation::Portrait:           b = Box{(w - along) * 0.5f, off, along, across}; break;
        case Orientation::PortraitUpsideDown: b = Box{(w - along) * 0.5f, h - off - across, along, across}; break;
        case Orientation::LandscapeLeft:      b = Box{off, (h - along) * 0.5f, across, along}; break;
        case Orientation::LandscapeRight:     b = Box{w - off - across, (h - along) * 0.5f, across, along}; break;
    }
    c.box = b;
    return c;
}

float PhysicalZoomPercent(float devicePpi, float monitorPpi) {
    if (!(devicePpi > 0.0f) || !(monitorPpi > 0.0f)) return 100.0f;
    return Clampf(100.0f * monitorPpi / devicePpi, 5.0f, 800.0f);
}
float MonitorPpiFromLength(float pixels, float millimetres) {
    if (!(pixels > 0.0f) || !(millimetres > 0.0f)) return 0.0f;
    return pixels / (millimetres / 25.4f);
}

float FrameRoom(Box view) { return std::min(view.w, view.h) * 0.06f + 10.0f; }

Placement PlaceScreen(Box view, int screenW, int screenH, Zoom zoom, float percent, float framebufferScale, Pt pan, float frameRoom) {
    Placement p;
    if (screenW <= 0 || screenH <= 0) { p.screen = view; return p; }
    const float fb = framebufferScale > 0.25f ? framebufferScale : 1.0f;
    float scale = 1.0f;
    if (zoom == Zoom::Fit) {
        const float aw = std::max(40.0f, view.w - 2.0f * frameRoom), ah = std::max(40.0f, view.h - 2.0f * frameRoom);
        scale = std::min(aw / (float)screenW, ah / (float)screenH);
    } else {
        scale = 1.0f / fb;   // one device pixel per display pixel
        if (zoom == Zoom::Percent) scale *= Clampf(percent, 5.0f, 800.0f) / 100.0f;
    }
    const float sw = (float)screenW * scale, sh = (float)screenH * scale;
    float x = view.x + (view.w - sw) * 0.5f, y = view.y + (view.h - sh) * 0.5f;
    if (zoom != Zoom::Fit) {   // a screen larger than the view moves with the pan, never past its own edges
        if (sw > view.w) x = Clampf(x + pan.x, view.Right() - sw, view.x);
        if (sh > view.h) y = Clampf(y + pan.y, view.Bottom() - sh, view.y);
    }
    p.screen = Box{x, y, sw, sh};
    p.scale = scale;
    return p;
}

Pt ViewToGame(const Placement& p, Pt v) { return Pt{v.x - p.screen.x, v.y - p.screen.y}; }
Pt GameToView(const Placement& p, Pt g) { return Pt{g.x + p.screen.x, g.y + p.screen.y}; }
Pt ViewToDevice(const Placement& p, Pt v) {
    const float s = p.scale > 1e-6f ? p.scale : 1.0f;
    return Pt{(v.x - p.screen.x) / s, (v.y - p.screen.y) / s};
}
Pt DeviceToView(const Placement& p, Pt d) { return Pt{p.screen.x + d.x * p.scale, p.screen.y + d.y * p.scale}; }
float GameDpi(const DeviceSpec& d, const Placement& p) { return d.ppi * p.scale; }

void RenderSize(int screenW, int screenH, const Placement& p, float framebufferScale, bool deviceResolution, int cap, int& w, int& h) {
    if (!deviceResolution || screenW <= 0 || screenH <= 0) {
        const float fb = framebufferScale > 0.25f ? framebufferScale : 1.0f;
        w = std::max(1, (int)std::lround(p.screen.w * fb));
        h = std::max(1, (int)std::lround(p.screen.h * fb));
        return;
    }
    const int c = cap > 0 ? cap : 4096;
    const float k = std::min(1.0f, std::min((float)c / (float)screenW, (float)c / (float)screenH));
    w = std::max(1, (int)std::lround(screenW * k));
    h = std::max(1, (int)std::lround(screenH * k));
}

ScreenReport MakeScreenReport(const DeviceSpec& d, Orientation o, const Placement& p, float keyboardGamePx, bool darkTheme) {
    ScreenReport r;
    r.width = p.screen.w; r.height = p.screen.h;
    r.dpi = GameDpi(d, p);
    r.orientation = (int)o;
    r.darkTheme = darkTheme;
    int w = 0, h = 0;
    ScreenPixels(d, o, w, h);
    const Insets s = SafeInsetsPx(d, o);
    r.safe.left = s.left / (float)w; r.safe.right = s.right / (float)w;
    r.safe.top = s.top / (float)h;
    r.keyboardHeight = std::max(0.0f, keyboardGamePx);
    const float kbFrac = r.height > 0.0f ? r.keyboardHeight / r.height : 0.0f;
    r.safe.bottom = std::max(s.bottom / (float)h, kbFrac);
    return r;
}

void ApplyScreenReport(const ScreenReport& r) {
    if (r.width > 0.0f && r.height > 0.0f) UICanvas::Set(r.width, r.height);
    UICanvas::Dpi() = r.dpi > 0.0f ? r.dpi : 96.0f;
    UICanvas::Orientation() = r.orientation;
    UICanvas::DarkTheme() = r.darkTheme;
    UICanvas::KeyboardHeight() = r.keyboardHeight;
    UISafeInsetFractions& f = UISafeInsets();
    f.left = r.safe.left; f.top = r.safe.top; f.right = r.safe.right; f.bottom = r.safe.bottom;
}
void ResetScreenReport() {
    UICanvas::Dpi() = 96.0f;
    UICanvas::Orientation() = -1;
    UICanvas::DarkTheme() = false;
    UICanvas::KeyboardHeight() = 0.0f;
    UISafeInsets() = UISafeInsetFractions{};
}

// ---- touch ----
namespace {
Pt ClampTo(Pt p, Box b) {
    return Pt{Clampf(p.x, b.x, b.x + std::max(0.0f, b.w - 0.001f)), Clampf(p.y, b.y, b.y + std::max(0.0f, b.h - 0.001f))};
}
}  // namespace

void TouchEmulator::Update(const PointerFrame& in, Box screen, Box exclude, std::vector<TouchEvent>& out) {
    const Pt centre{screen.x + screen.w * 0.5f, screen.y + screen.h * 0.5f};
    if (!m_down) {
        if (!in.down || !screen.Contains(in.pos) || exclude.Contains(in.pos)) return;
        // (A press that began elsewhere and is dragged onto the screen does not count: m_down stays false until a press
        // starts on it. The host only passes `down` for presses that started on the Game view.)
        m_down = true;
        m_id0 = m_next++;
        m_p0 = in.pos;
        out.push_back({m_id0, 0, m_p0});
        if (in.twoFinger) {
            m_two = true;
            m_id1 = m_next++;
            m_p1 = ClampTo(Mirror(m_p0, centre), screen);
            m_panOffset = Pt{m_p1.x - m_p0.x, m_p1.y - m_p0.y};
            out.push_back({m_id1, 0, m_p1});
        }
        return;
    }
    if (!in.down) {   // lifted
        out.push_back({m_id0, 2, m_p0});
        if (m_two) out.push_back({m_id1, 2, m_p1});
        m_down = m_two = false;
        return;
    }
    const Pt p0 = ClampTo(in.pos, screen);
    if (p0.x != m_p0.x || p0.y != m_p0.y) { m_p0 = p0; out.push_back({m_id0, 1, m_p0}); }
    if (in.twoFinger && !m_two) {   // the modifier pressed mid-drag: put the second finger down
        m_two = true;
        m_id1 = m_next++;
        m_p1 = ClampTo(Mirror(m_p0, centre), screen);
        m_panOffset = Pt{m_p1.x - m_p0.x, m_p1.y - m_p0.y};
        out.push_back({m_id1, 0, m_p1});
        return;
    }
    if (!in.twoFinger && m_two) {   // the modifier let go: lift the second finger
        out.push_back({m_id1, 2, m_p1});
        m_two = false;
        return;
    }
    if (m_two) {
        Pt p1;
        if (in.pan) p1 = ClampTo(Pt{m_p0.x + m_panOffset.x, m_p0.y + m_panOffset.y}, screen);
        else {
            p1 = ClampTo(Mirror(m_p0, centre), screen);
            m_panOffset = Pt{p1.x - m_p0.x, p1.y - m_p0.y};   // a pan that starts now keeps this gap
        }
        if (p1.x != m_p1.x || p1.y != m_p1.y) { m_p1 = p1; out.push_back({m_id1, 1, m_p1}); }
    }
}

void TouchEmulator::Release(std::vector<TouchEvent>& out) {
    if (!m_down) return;
    out.push_back({m_id0, 2, m_p0});
    if (m_two) out.push_back({m_id1, 2, m_p1});
    m_down = m_two = false;
}

// ---- keyboard ----
float KeyboardHeight(float w, float h, bool tablet, float bottomInset) {
    const bool land = w > h;
    float keys = tablet ? h * (land ? 0.38f : 0.28f) : (land ? h * 0.50f : std::min(h * 0.36f, w * 0.82f));
    return keys + std::max(0.0f, bottomInset);
}

KeyboardLayout LayoutKeyboard(float w, float h, bool tablet, float bottomInset, bool shift, bool symbols) {
    KeyboardLayout k;
    const float total = KeyboardHeight(w, h, tablet, bottomInset);
    k.area = Box{0.0f, h - total, w, total};
    const float keysH = total - std::max(0.0f, bottomInset);
    const float rowH = keysH / 4.0f, gap = std::max(2.0f, std::min(w, h) * 0.012f);
    const float unit = w / 10.0f;   // the top row's ten keys set the width of a key
    auto cap = [&](float x, int row, float wUnits, KeyKind kind, char ch, std::string label) {
        KeyCap c;
        c.box = Box{x + gap * 0.5f, k.area.y + row * rowH + gap * 0.5f, wUnits * unit - gap, rowH - gap};
        c.kind = kind; c.ch = ch; c.label = std::move(label);
        k.keys.push_back(std::move(c));
    };
    auto letters = [&](const char* s, int row, float x0) {
        for (int i = 0; s[i]; ++i) {
            char c = s[i];
            if (shift && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            cap(x0 + i * unit, row, 1.0f, KeyKind::Char, c, std::string(1, c));
        }
    };
    if (!symbols) {
        letters("qwertyuiop", 0, 0.0f);
        letters("asdfghjkl", 1, unit * 0.5f);
        cap(0.0f, 2, 1.5f, KeyKind::Shift, 0, "shift");
        letters("zxcvbnm", 2, unit * 1.5f);
        cap(unit * 8.5f, 2, 1.5f, KeyKind::Backspace, 0, "del");
    } else {
        letters("1234567890", 0, 0.0f);
        letters("-/:;()$&@", 1, unit * 0.5f);
        cap(0.0f, 2, 1.5f, KeyKind::Shift, 0, "shift");
        letters(".,?!'\"#", 2, unit * 1.5f);
        cap(unit * 8.5f, 2, 1.5f, KeyKind::Backspace, 0, "del");
    }
    cap(0.0f, 3, 1.5f, KeyKind::Symbols, 0, symbols ? "ABC" : "123");
    cap(unit * 1.5f, 3, 1.0f, KeyKind::Hide, 0, "hide");
    cap(unit * 2.5f, 3, 5.0f, KeyKind::Space, ' ', "space");
    cap(unit * 7.5f, 3, 2.5f, KeyKind::Enter, '\n', "return");
    return k;
}

const KeyCap* KeyAt(const KeyboardLayout& k, Pt p) {
    for (const KeyCap& c : k.keys) if (c.box.Contains(p)) return &c;
    return nullptr;
}

// ---- motion sensor ----
Vec3f TiltToGravity(float pitchDeg, float rollDeg) {
    const float p = pitchDeg * 3.14159265358979f / 180.0f, r = rollDeg * 3.14159265358979f / 180.0f;
    return Vec3f{std::sin(r) * std::cos(p), -std::cos(r) * std::cos(p), -std::sin(p)};
}

Orientation OrientationForGravity(Vec3f g, Orientation current, bool allowUpsideDown) {
    const float ax = std::fabs(g.x), ay = std::fabs(g.y);
    // Held clearly upright on one edge: that edge's component is most of gravity and well ahead of the other.
    if (std::max(ax, ay) < 0.6f || std::fabs(ax - ay) < 0.3f) return current;
    if (ax > ay) return g.x > 0 ? Orientation::LandscapeRight : Orientation::LandscapeLeft;
    if (g.y < 0) return Orientation::Portrait;
    return allowUpsideDown ? Orientation::PortraitUpsideDown : current;
}

// ---- rotate animation ----
void RotateAnimation::Start(Orientation from, Orientation to, double now, double seconds) {
    int d = (OrientationDegrees(to) - OrientationDegrees(from)) % 360;   // counter-clockwise turn of the device
    if (d > 180) d -= 360;
    if (d < -180) d += 360;
    if (d == 180) d = -180;   // half a turn: either way round, one fixed choice
    m_delta = (float)d;
    m_t0 = now; m_len = seconds > 0.0 ? seconds : 0.35;
    m_running = d != 0;
}
float RotateAnimation::Angle(double now) const {
    if (!m_running) return 0.0f;
    const double t = (now - m_t0) / m_len;
    if (t >= 1.0) return 0.0f;
    const double u = t <= 0.0 ? 0.0 : t;
    const double e = 1.0 - (1.0 - u) * (1.0 - u) * (1.0 - u);   // ease out (cubic)
    return (float)(-(double)m_delta * (1.0 - e));
}

// ---- conditions ----
NetValues NetworkValues(Network n) {
    NetValues v;
    switch (n) {
        case Network::Slow3G: v = NetValues{true, 300.0f, 120.0f, 0.03f, 50.0f}; break;    // a weak mobile signal
        case Network::Lte: v = NetValues{true, 35.0f, 10.0f, 0.002f, 1500.0f}; break;
        case Network::Wifi: v = NetValues{true, 6.0f, 3.0f, 0.0f, 6000.0f}; break;
        case Network::Offline: v = NetValues{true, 0.0f, 0.0f, 1.0f, 0.0f}; break;
        default: break;
    }
    return v;
}
const char* NetworkName(Network n) {
    switch (n) {
        case Network::Slow3G: return "Slow 3G";
        case Network::Offline: return "Offline";
        case Network::Lte: return "LTE";
        case Network::Wifi: return "WiFi";
        default: return "Online (no change)";
    }
}
const char* NetworkReachability(Network n) {
    return n == Network::Offline ? "none" : (n == Network::Slow3G || n == Network::Lte) ? "cellular" : "wifi";
}
double TransferSeconds(Network n, double bytes) {
    if (n == Network::Online) return 0.0;
    if (n == Network::Offline) return -1.0;
    const NetValues v = NetworkValues(n);
    const double b = bytes > 0.0 ? bytes : 0.0;
    return 2.0 * (double)v.latencyMs / 1000.0 + (v.bandwidthKBps > 0.0f ? b / ((double)v.bandwidthKBps * 1024.0) : 0.0);
}
int EffectiveFpsCap(int editorCap, int deviceCap, bool playing, bool emulating) {
    if (!playing || !emulating || deviceCap <= 0) return editorCap;
    return editorCap > 0 ? std::min(editorCap, deviceCap) : deviceCap;
}

// ---- several devices ----
std::vector<Box> SplitView(Box view, int n, float gap) {
    n = std::clamp(n, 1, 4);
    std::vector<Box> out;
    if (n == 4 && view.h > view.w) {   // 2 x 2
        const float cw = (view.w - gap) * 0.5f, ch = (view.h - gap) * 0.5f;
        for (int i = 0; i < 4; ++i) out.push_back(Box{view.x + (i % 2) * (cw + gap), view.y + (i / 2) * (ch + gap), cw, ch});
        return out;
    }
    const float cw = (view.w - gap * (n - 1)) / (float)n;
    for (int i = 0; i < n; ++i) out.push_back(Box{view.x + i * (cw + gap), view.y, cw, view.h});
    return out;
}

// ---- screenshots ----
std::string ScreenshotName(const std::string& device, Orientation o, int y, int mo, int d, int h, int mi, int s) {
    std::string n;
    bool gap = false;
    for (char c : device) {
        if (std::isalnum((unsigned char)c)) { if (gap && !n.empty()) n += '_'; n += c; gap = false; }
        else gap = true;
    }
    if (n.empty()) n = "device";
    char tail[64];
    std::snprintf(tail, sizeof tail, "_%s_%04d%02d%02d_%02d%02d%02d.png", IsLandscape(o) ? "landscape" : "portrait", y, mo, d, h, mi, s);
    return n + tail;
}

std::vector<std::uint8_t> CropRgba(const std::vector<std::uint8_t>& src, int sw, int sh, int x, int y, int w, int h, int& outW, int& outH) {
    const int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(sw, x + w), y1 = std::min(sh, y + h);
    outW = outH = 0;
    if (x1 <= x0 || y1 <= y0 || src.size() < (std::size_t)sw * (std::size_t)sh * 4u) return {};
    outW = x1 - x0; outH = y1 - y0;
    std::vector<std::uint8_t> out((std::size_t)outW * (std::size_t)outH * 4u);
    for (int r = 0; r < outH; ++r)
        std::copy_n(src.begin() + ((std::size_t)(y0 + r) * (std::size_t)sw + (std::size_t)x0) * 4u, (std::size_t)outW * 4u,
                    out.begin() + (std::size_t)r * (std::size_t)outW * 4u);
    return out;
}

std::string StatusClock(int hour, int minute, Platform p) {
    char b[16];
    hour = ((hour % 24) + 24) % 24; minute = ((minute % 60) + 60) % 60;
    if (p == Platform::Ios) { const int h12 = hour % 12 == 0 ? 12 : hour % 12; std::snprintf(b, sizeof b, "%d:%02d", h12, minute); }
    else std::snprintf(b, sizeof b, "%02d:%02d", hour, minute);
    return b;
}

// ---- settings ----
namespace {
bool ReadFloat(const std::string& v, float& out) {
    const char* p = v.c_str();
    char* e = nullptr;
    const float x = std::strtof(p, &e);
    if (e == p || !std::isfinite(x)) return false;
    out = x;
    return true;
}
bool ReadInt(const std::string& v, int& out) {
    const char* p = v.c_str();
    char* e = nullptr;
    const long x = std::strtol(p, &e, 10);
    if (e == p) return false;
    out = (int)std::clamp(x, -1000000L, 1000000L);
    return true;
}
std::string Num(float v) { char b[32]; std::snprintf(b, sizeof b, "%g", v); return b; }

void WriteCustom(std::ostringstream& o, const std::string& pre, const DeviceSpec& c) {
    o << pre << "name=" << c.name << "\n";
    o << pre << "platform=" << (int)c.platform << "\n";
    o << pre << "form=" << (int)c.form << "\n";
    o << pre << "width=" << c.width << "\n";
    o << pre << "height=" << c.height << "\n";
    o << pre << "ppi=" << Num(c.ppi) << "\n";
    o << pre << "scale=" << Num(c.scale) << "\n";
    o << pre << "corner=" << Num(c.cornerPt) << "\n";
    o << pre << "cutout=" << (int)c.cutout << "\n";
    o << pre << "cutout_w=" << Num(c.cutoutWPt) << "\n";
    o << pre << "cutout_h=" << Num(c.cutoutHPt) << "\n";
    o << pre << "top=" << Num(c.topPt) << "\n";
    o << pre << "bottom=" << Num(c.bottomPt) << "\n";
    o << pre << "land_side=" << Num(c.landSidePt) << "\n";
    o << pre << "land_bottom=" << Num(c.landBottomPt) << "\n";
    o << pre << "land_top=" << Num(c.landTopPt) << "\n";
    o << pre << "both_sides=" << (c.bothSides ? 1 : 0) << "\n";
    o << pre << "nav=" << (int)c.nav << "\n";
    o << pre << "upside_down=" << (c.upsideDown ? 1 : 0) << "\n";
    o << pre << "ram_mb=" << c.ramMB << "\n";
    o << pre << "refresh_hz=" << c.refreshHz << "\n";
    o << pre << "tier=" << (int)c.tier << "\n";
}

// One custom-device key (without its "custom_" / "customN_" prefix). False when it is not one.
bool ParseCustom(DeviceSpec& c, const std::string& k, const std::string& v, bool hasI, int i, bool hasF, float f) {
    if (k == "name") c.name = v;
    else if (k == "platform") { if (hasI && (i == 0 || i == 1)) c.platform = (Platform)i; }
    else if (k == "form") { if (hasI && i >= 0 && i < 3) c.form = (Form)i; }
    else if (k == "width") { if (hasI) c.width = i; }
    else if (k == "height") { if (hasI) c.height = i; }
    else if (k == "ppi") { if (hasF) c.ppi = f; }
    else if (k == "scale") { if (hasF) c.scale = f; }
    else if (k == "corner") { if (hasF) c.cornerPt = f; }
    else if (k == "cutout") { if (hasI && i >= 0 && i < 5) c.cutout = (Cutout)i; }
    else if (k == "cutout_w") { if (hasF) c.cutoutWPt = f; }
    else if (k == "cutout_h") { if (hasF) c.cutoutHPt = f; }
    else if (k == "top") { if (hasF) c.topPt = f; }
    else if (k == "bottom") { if (hasF) c.bottomPt = f; }
    else if (k == "land_side") { if (hasF) c.landSidePt = f; }
    else if (k == "land_bottom") { if (hasF) c.landBottomPt = f; }
    else if (k == "land_top") { if (hasF) c.landTopPt = f; }
    else if (k == "both_sides") { if (hasI) c.bothSides = i != 0; }
    else if (k == "nav") { if (hasI && i >= 0 && i < 3) c.nav = (Nav)i; }
    else if (k == "upside_down") { if (hasI) c.upsideDown = i != 0; }
    else if (k == "ram_mb") { if (hasI) c.ramMB = i; }
    else if (k == "refresh_hz") { if (hasI) c.refreshHz = i; }
    else if (k == "tier") { if (hasI && i >= 0 && i < 3) c.tier = (Tier)i; }
    else return false;
    return true;
}
}  // namespace

std::string WriteSettings(const Settings& s) {
    std::ostringstream o;
    o << "device=" << s.device << "\n";
    o << "orientation=" << (int)s.orientation << "\n";
    o << "rotation_lock=" << (s.rotationLock ? 1 : 0) << "\n";
    o << "zoom=" << (int)s.zoom << "\n";
    o << "zoom_percent=" << Num(s.zoomPercent) << "\n";
    o << "safe_area=" << (s.safeArea ? 1 : 0) << "\n";
    o << "status_bar=" << (s.statusBar ? 1 : 0) << "\n";
    o << "touch_input=" << (s.touchInput ? 1 : 0) << "\n";
    o << "touch_points=" << (s.touchPoints ? 1 : 0) << "\n";
    o << "keyboard=" << (s.keyboard ? 1 : 0) << "\n";
    o << "dark_theme=" << (s.darkTheme ? 1 : 0) << "\n";
    o << "device_resolution=" << (s.deviceResolution ? 1 : 0) << "\n";
    o << "fps_cap=" << s.fpsCap << "\n";
    o << "network=" << (int)s.network << "\n";
    o << "tilt_pitch=" << Num(s.tiltPitch) << "\n";
    o << "tilt_roll=" << Num(s.tiltRoll) << "\n";
    o << "battery=" << s.battery << "\n";
    o << "extra=";
    for (std::size_t i = 0; i < s.extra.size(); ++i) o << (i ? "," : "") << s.extra[i];
    o << "\n";
    o << "charging=" << (s.charging ? 1 : 0) << "\n";
    o << "location_on=" << (s.locationOn ? 1 : 0) << "\n";
    { char b[64]; std::snprintf(b, sizeof b, "%.6f", s.latitude); o << "latitude=" << b << "\n";
      std::snprintf(b, sizeof b, "%.6f", s.longitude); o << "longitude=" << b << "\n"; }
    o << "language=" << s.language << "\n";
    o << "match_refresh=" << (s.matchRefresh ? 1 : 0) << "\n";
    o << "throttle=" << (s.throttle ? 1 : 0) << "\n";
    o << "finger_is_mouse=" << (s.fingerIsMouse ? 1 : 0) << "\n";
    o << "monitor_ppi=" << Num(s.monitorPpi) << "\n";
    o << "side_panel=" << (s.sidePanel ? 1 : 0) << "\n";
    WriteCustom(o, "custom_", s.custom);
    for (const DeviceSpec& c : s.moreCustom) WriteCustom(o, c.id + "_", c);
    return o.str();
}

void ParseSettings(const std::string& text, Settings& s) {
    DeviceSpec& c = s.custom;
    std::string k, v;
    for (std::size_t pos = 0, n = 0; pos < text.size(); ++n) {   // key=value lines (okayver's shared line splitter)
        const okayver::detail::LineSpan span = okayver::detail::NextLine(text, pos);
        pos = span.next;
        if (!okayver::detail::SplitKeyValue(text, span, n == 0, &k, &v)) continue;
        int i = 0; float f = 0.0f;
        const bool hasI = ReadInt(v, i), hasF = ReadFloat(v, f);
        auto flag = [&](bool& b) { if (hasI) b = i != 0; };
        if (k == "device") s.device = v;
        else if (k == "orientation") { if (hasI && i >= 0 && i < 4) s.orientation = (Orientation)i; }
        else if (k == "rotation_lock") flag(s.rotationLock);
        else if (k == "zoom") { if (hasI && i >= 0 && i < 4) s.zoom = (Zoom)i; }
        else if (k == "zoom_percent") { if (hasF) s.zoomPercent = Clampf(f, 5.0f, 800.0f); }
        else if (k == "safe_area") flag(s.safeArea);
        else if (k == "status_bar") flag(s.statusBar);
        else if (k == "touch_input") flag(s.touchInput);
        else if (k == "touch_points") flag(s.touchPoints);
        else if (k == "keyboard") flag(s.keyboard);
        else if (k == "dark_theme") flag(s.darkTheme);
        else if (k == "device_resolution") flag(s.deviceResolution);
        else if (k == "fps_cap") { if (hasI) s.fpsCap = std::clamp(i, 0, 240); }
        else if (k == "network") { if (hasI && i >= 0 && i < kNetworkCount) s.network = (Network)i; }
        else if (k == "tilt_pitch") { if (hasF) s.tiltPitch = Clampf(f, -90.0f, 90.0f); }
        else if (k == "tilt_roll") { if (hasF) s.tiltRoll = Clampf(f, -180.0f, 180.0f); }
        else if (k == "battery") { if (hasI) s.battery = std::clamp(i, 0, 100); }
        else if (k == "extra") {
            s.extra.clear();
            std::string part;
            std::istringstream ps(v);
            while (std::getline(ps, part, ',') && (int)s.extra.size() < kMaxExtraDevices) if (!part.empty()) s.extra.push_back(part);
        }
        else if (k == "charging") flag(s.charging);
        else if (k == "location_on") flag(s.locationOn);
        else if (k == "latitude") { const double d = std::strtod(v.c_str(), nullptr); if (hasF && ValidLocation(d, 0.0)) s.latitude = d; }
        else if (k == "longitude") { const double d = std::strtod(v.c_str(), nullptr); if (hasF && ValidLocation(0.0, d)) s.longitude = d; }
        else if (k == "language") s.language = v.size() <= 16 ? v : std::string();
        else if (k == "match_refresh") flag(s.matchRefresh);
        else if (k == "throttle") flag(s.throttle);
        else if (k == "finger_is_mouse") flag(s.fingerIsMouse);
        else if (k == "monitor_ppi") { if (hasF) s.monitorPpi = f <= 0.0f ? 0.0f : Clampf(f, 40.0f, 1000.0f); }
        else if (k == "side_panel") flag(s.sidePanel);
        else if (k.compare(0, 7, "custom_") == 0) ParseCustom(c, k.substr(7), v, hasI, i, hasF, f);
        else if (k.compare(0, 6, "custom") == 0 && k.size() > 8 && std::isdigit((unsigned char)k[6])) {   // customN_key
            const std::size_t us = k.find('_');
            if (us == std::string::npos) continue;
            const std::string id = k.substr(0, us);
            int n = 0;
            for (int j = 1; j < kMaxCustomDevices; ++j) if (id == CustomDeviceId(j)) n = j;
            if (n == 0) continue;
            DeviceSpec* d = nullptr;
            for (DeviceSpec& x : s.moreCustom) if (x.id == id) d = &x;
            if (!d) { s.moreCustom.push_back(DefaultCustomDevice()); d = &s.moreCustom.back(); d->id = id; d->name = "Custom device " + std::to_string(n + 1); }
            ParseCustom(*d, k.substr(us + 1), v, hasI, i, hasF, f);
        }
    }
    for (DeviceSpec& d : s.moreCustom) ClampCustomDevice(d);
    ClampCustomDevice(c);
}

bool ApplyLegacySetting(Settings& s, const std::string& key, int value) {
    if (key == "gamedevice") { s.device = LegacyShortListId(value); return true; }
    if (key == "gamedevice2") { s.device = LegacyDeviceId(value); return true; }
    if (key == "gamedeviceland") { s.orientation = value != 0 ? Orientation::LandscapeLeft : Orientation::Portrait; return true; }
    if (key == "gamesafearea") { s.safeArea = value != 0; return true; }
    return false;
}

// ---- performance profile ----
const char* TierName(Tier t) { return t == Tier::High ? "High-end" : t == Tier::Low ? "Low-end" : "Mid-range"; }
float ThrottleFactor(Tier t) { return t == Tier::High ? 1.0f : t == Tier::Low ? 2.5f : 1.6f; }
double ThrottleSleepSeconds(double workSeconds, float factor, double maxSleep) {
    if (!(workSeconds > 0.0) || !(factor > 1.0f)) return 0.0;
    const double s = workSeconds * ((double)factor - 1.0);
    return s < maxSleep ? s : (maxSleep > 0.0 ? maxSleep : 0.0);
}
int DeviceFpsCap(const DeviceSpec& d, int userCap, bool matchRefresh) {
    if (userCap > 0) return userCap;
    return matchRefresh ? std::max(1, d.refreshHz) : 0;
}
int MemoryBudgetMB(const DeviceSpec& d) { return std::max(128, d.ramMB / 2); }

// ---- sensors ----
const char* TiltPresetName(TiltPreset p) {
    switch (p) {
        case TiltPreset::FlatFaceUp: return "Flat on a table";
        case TiltPreset::LandscapeLeft: return "Landscape left";
        case TiltPreset::LandscapeRight: return "Landscape right";
        case TiltPreset::UpsideDown: return "Upside down";
        case TiltPreset::FaceDown: return "Face down";
        default: return "Upright (portrait)";
    }
}
void TiltPresetAngles(TiltPreset p, float& pitch, float& roll) {
    pitch = 0.0f; roll = 0.0f;
    switch (p) {
        case TiltPreset::FlatFaceUp: pitch = 90.0f; break;
        case TiltPreset::LandscapeLeft: roll = -90.0f; break;    // its right side up: the top edge points left
        case TiltPreset::LandscapeRight: roll = 90.0f; break;
        case TiltPreset::UpsideDown: roll = 180.0f; break;
        case TiltPreset::FaceDown: pitch = -90.0f; break;
        default: break;
    }
}
void MotionSim::Shake(double now, double seconds) { m_shake0 = now; m_shakeLen = seconds > 0.0 ? seconds : 0.8; }
MotionFrame MotionSim::Update(double now, float pitchDeg, float rollDeg) {
    MotionFrame f;
    f.accel = TiltToGravity(pitchDeg, rollDeg);
    const float kRad = 3.14159265358979f / 180.0f;
    if (m_last >= 0.0 && now > m_last) {
        const float dt = (float)(now - m_last);
        float dr = rollDeg - m_roll;
        while (dr > 180.0f) dr -= 360.0f;
        while (dr < -180.0f) dr += 360.0f;
        f.gyro.x = (pitchDeg - m_pitch) * kRad / dt;   // tipping back turns about the screen's x axis
        f.gyro.z = -dr * kRad / dt;                     // rolling right side down turns clockwise seen from the front
    }
    m_last = now; m_pitch = pitchDeg; m_roll = rollDeg;
    if (Shaking(now)) {
        const double t = now - m_shake0;
        const float fade = 1.0f - (float)(t / m_shakeLen);
        const float w = (float)std::sin(t * 2.0 * 3.14159265358979 * 8.0);
        f.accel.x += 2.0f * fade * w;
        f.gyro.z += 3.0f * fade * (float)std::cos(t * 2.0 * 3.14159265358979 * 8.0);
        f.shaking = true;
    }
    return f;
}

// ---- location ----
const std::vector<LocationPreset>& LocationPresets() {
    static const std::vector<LocationPreset> k = {
        {"London", 51.5074, -0.1278},      {"New York", 40.7128, -74.0060}, {"San Francisco", 37.7749, -122.4194},
        {"Tokyo", 35.6762, 139.6503},      {"Sydney", -33.8688, 151.2093},  {"Paris", 48.8566, 2.3522},
        {"Sao Paulo", -23.5505, -46.6333}, {"Cape Town", -33.9249, 18.4241}, {"Mumbai", 19.0760, 72.8777},
    };
    return k;
}
bool ValidLocation(double lat, double lon) {
    return std::isfinite(lat) && std::isfinite(lon) && lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

// ---- the app's life ----
const char* AppStateName(AppState s) {
    switch (s) {
        case AppState::Background: return "In the background (Home)";
        case AppState::Locked: return "Screen locked";
        case AppState::InCall: return "Incoming call";
        default: return "Running";
    }
}
void Lifecycle::Go(AppState to, std::vector<AppEvent>& out) {
    if (to == m_state) return;
    const bool wasRunning = m_state == AppState::Running;
    m_state = to;
    if (wasRunning) {
        AppEvent e; e.kind = AppEvent::Kind::Pause;
        e.detail = to == AppState::Locked ? "locked" : to == AppState::InCall ? "call" : "background";
        out.push_back(e);
    } else if (to == AppState::Running) {
        AppEvent e; e.kind = AppEvent::Kind::Resume;
        out.push_back(e);
    }
}
void Lifecycle::Home(std::vector<AppEvent>& out) {
    out.push_back(AppEvent{AppEvent::Kind::Button, "home"});
    Go(m_state == AppState::Running ? AppState::Background : AppState::Running, out);
}
void Lifecycle::Lock(std::vector<AppEvent>& out) {
    out.push_back(AppEvent{AppEvent::Kind::Button, "lock"});
    if (m_state == AppState::Locked) { Go(m_beforeLock, out); return; }
    m_beforeLock = m_state == AppState::InCall ? AppState::Running : m_state;
    Go(AppState::Locked, out);
}
void Lifecycle::IncomingCall(std::vector<AppEvent>& out) { Go(AppState::InCall, out); }
void Lifecycle::EndCall(std::vector<AppEvent>& out) { if (m_state == AppState::InCall) Go(AppState::Running, out); }
void Lifecycle::LowMemory(std::vector<AppEvent>& out) { out.push_back(AppEvent{AppEvent::Kind::LowMemory, ""}); }
void Lifecycle::SetVolumeLevel(int v) { m_volume = std::clamp(v, 0, kVolumeSteps); }
void Lifecycle::Volume(int direction, std::vector<AppEvent>& out) {
    SetVolumeLevel(m_volume + (direction > 0 ? 1 : direction < 0 ? -1 : 0));
    out.push_back(AppEvent{AppEvent::Kind::Button, direction >= 0 ? "volume_up" : "volume_down"});
}

// ---- screen recording ----
namespace {
void Put32(std::FILE* f, std::uint32_t v) {
    const unsigned char b[4] = {(unsigned char)(v & 255), (unsigned char)((v >> 8) & 255), (unsigned char)((v >> 16) & 255), (unsigned char)(v >> 24)};
    std::fwrite(b, 1, 4, f);
}
void Put16(std::FILE* f, std::uint16_t v) { const unsigned char b[2] = {(unsigned char)(v & 255), (unsigned char)(v >> 8)}; std::fwrite(b, 1, 2, f); }
void PutTag(std::FILE* f, const char* t) { std::fwrite(t, 1, 4, f); }
std::uint32_t RowBytes(int w) { return ((std::uint32_t)w * 3u + 3u) & ~3u; }
// File offsets of the fields Close fills in (the layout written by Open is fixed).
constexpr long kRiffSize = 4, kTotalFrames = 48, kStreamLength = 140;
}  // namespace

AviWriter::~AviWriter() { Close(); }

bool AviWriter::Open(const std::string& path, int width, int height, int fps) {
    Close();
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return false;
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    m_file = f; m_w = width; m_h = height; m_fps = std::clamp(fps, 1, 240);
    m_offsets.clear();
    const std::uint32_t frameBytes = RowBytes(width) * (std::uint32_t)height;
    PutTag(f, "RIFF"); Put32(f, 0); PutTag(f, "AVI ");
    PutTag(f, "LIST"); Put32(f, 4 + 8 + 56 + 8 + 4 + 8 + 56 + 8 + 40); PutTag(f, "hdrl");
    PutTag(f, "avih"); Put32(f, 56);
    Put32(f, (std::uint32_t)(1000000 / m_fps));   // microseconds a frame
    Put32(f, frameBytes * (std::uint32_t)m_fps);  // max bytes a second
    Put32(f, 0);                                  // padding granularity
    Put32(f, 0x10);                               // flags: has an index
    Put32(f, 0);                                  // total frames (offset 48, filled by Close)
    Put32(f, 0);                                  // initial frames
    Put32(f, 1);                                  // streams
    Put32(f, frameBytes);                         // suggested buffer size
    Put32(f, (std::uint32_t)width); Put32(f, (std::uint32_t)height);
    Put32(f, 0); Put32(f, 0); Put32(f, 0); Put32(f, 0);
    PutTag(f, "LIST"); Put32(f, 4 + 8 + 56 + 8 + 40); PutTag(f, "strl");
    PutTag(f, "strh"); Put32(f, 56);
    PutTag(f, "vids"); PutTag(f, "DIB ");
    Put32(f, 0); Put16(f, 0); Put16(f, 0); Put32(f, 0);
    Put32(f, 1); Put32(f, (std::uint32_t)m_fps);  // scale, rate: fps frames a second
    Put32(f, 0);                                  // start
    Put32(f, 0);                                  // length in frames (offset 140, filled by Close)
    Put32(f, frameBytes); Put32(f, 0xFFFFFFFFu); Put32(f, 0);
    Put16(f, 0); Put16(f, 0); Put16(f, (std::uint16_t)width); Put16(f, (std::uint16_t)height);
    PutTag(f, "strf"); Put32(f, 40);              // BITMAPINFOHEADER
    Put32(f, 40); Put32(f, (std::uint32_t)width); Put32(f, (std::uint32_t)height);
    Put16(f, 1); Put16(f, 24); Put32(f, 0); Put32(f, frameBytes);
    Put32(f, 2835); Put32(f, 2835); Put32(f, 0); Put32(f, 0);
    PutTag(f, "LIST");
    m_moviStart = std::ftell(f);
    Put32(f, 0); PutTag(f, "movi");
    return !std::ferror(f);
}

bool AviWriter::AddFrame(const std::uint8_t* rgba) {
    std::FILE* f = (std::FILE*)m_file;
    if (!f || !rgba) return false;
    const std::uint32_t rb = RowBytes(m_w);
    std::vector<std::uint8_t> row(rb, 0);
    m_offsets.push_back((std::uint32_t)(std::ftell(f) - (m_moviStart + 4)));
    PutTag(f, "00db"); Put32(f, rb * (std::uint32_t)m_h);
    for (int y = m_h - 1; y >= 0; --y) {   // bottom row first, blue-green-red
        const std::uint8_t* src = rgba + (std::size_t)y * (std::size_t)m_w * 4u;
        for (int x = 0; x < m_w; ++x) { row[x * 3] = src[x * 4 + 2]; row[x * 3 + 1] = src[x * 4 + 1]; row[x * 3 + 2] = src[x * 4]; }
        std::fwrite(row.data(), 1, rb, f);
    }
    return !std::ferror(f);
}

bool AviWriter::Close() {
    std::FILE* f = (std::FILE*)m_file;
    if (!f) return false;
    const long moviEnd = std::ftell(f);
    const std::uint32_t frameBytes = RowBytes(m_w) * (std::uint32_t)m_h;
    PutTag(f, "idx1"); Put32(f, (std::uint32_t)m_offsets.size() * 16u);
    for (std::uint32_t off : m_offsets) { PutTag(f, "00db"); Put32(f, 0x10); Put32(f, off); Put32(f, frameBytes); }
    const long end = std::ftell(f);
    std::fseek(f, kRiffSize, SEEK_SET); Put32(f, (std::uint32_t)(end - 8));
    std::fseek(f, kTotalFrames, SEEK_SET); Put32(f, (std::uint32_t)m_offsets.size());
    std::fseek(f, kStreamLength, SEEK_SET); Put32(f, (std::uint32_t)m_offsets.size());
    std::fseek(f, m_moviStart, SEEK_SET); Put32(f, (std::uint32_t)(moviEnd - m_moviStart - 4));
    const bool ok = !std::ferror(f);
    std::fclose(f);
    m_file = nullptr;
    return ok;
}

void RecordSize(int w, int h, int maxLong, int& outW, int& outH) {
    outW = outH = 0;
    if (w <= 0 || h <= 0) return;
    const int lim = maxLong > 16 ? maxLong : 16;
    const float k = std::min(1.0f, (float)lim / (float)std::max(w, h));
    outW = std::max(2, ((int)std::lround(w * k)) & ~1);
    outH = std::max(2, ((int)std::lround(h * k)) & ~1);
}
std::vector<std::uint8_t> ResizeRgbaNearest(const std::vector<std::uint8_t>& src, int sw, int sh, int dw, int dh) {
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || src.size() < (std::size_t)sw * (std::size_t)sh * 4u) return {};
    std::vector<std::uint8_t> out((std::size_t)dw * (std::size_t)dh * 4u);
    for (int y = 0; y < dh; ++y) {
        const int sy = std::min(sh - 1, (int)(((long long)y * sh + sh / 2) / dh));
        for (int x = 0; x < dw; ++x) {
            const int sx = std::min(sw - 1, (int)(((long long)x * sw + sw / 2) / dw));
            std::copy_n(src.begin() + ((std::size_t)sy * (std::size_t)sw + (std::size_t)sx) * 4u, 4, out.begin() + ((std::size_t)y * (std::size_t)dw + (std::size_t)x) * 4u);
        }
    }
    return out;
}
std::string RecordingName(const std::string& device, int y, int mo, int d, int h, int mi, int s) {
    std::string n = ScreenshotName(device, Orientation::Portrait, y, mo, d, h, mi, s);
    const std::size_t at = n.find("_portrait_");
    if (at != std::string::npos) n.erase(at, 9);
    if (n.size() > 4) n.replace(n.size() - 4, 4, ".avi");
    return n;
}

// ---- the shared Mobile layer --------------------------------------------------------------------------------------------------
bool RotateAllowed(const DeviceSpec& d, Orientation o, std::uint32_t allowedMask) {
    if (o == Orientation::PortraitUpsideDown && !d.upsideDown) return false;
    return (allowedMask & okay::mobile::OrientationBit(ToMobile(o))) != 0;
}

std::vector<okay::platform::EventType> PlatformEventsFor(const AppEvent& e) {
    using ET = okay::platform::EventType;
    switch (e.kind) {
        case AppEvent::Kind::Pause: return {ET::AppWillSuspend, ET::AppSuspended};
        case AppEvent::Kind::Resume: return {ET::AppWillResume, ET::AppResumed};
        case AppEvent::Kind::LowMemory: return {ET::AppLowMemory};
        default: return {};
    }
}

void FillHardware(const DeviceSpec& d, okay::hw::Snapshot& s) {
    namespace hw = okay::hw;
    s.device = hw::DeviceInfo{};
    s.device.form = d.form == Form::Tablet ? hw::FormFactor::Tablet : hw::FormFactor::Phone;
    s.device.manufacturer = d.platform == Platform::Ios ? "Apple" : "";
    s.device.model = d.name;
    s.device.screenW = d.width; s.device.screenH = d.height; s.device.screenDpi = d.ppi;
    s.device.notch = d.cutout == Cutout::Notch || d.cutout == Cutout::Island || d.cutout == Cutout::PunchHole;
    s.device.gpuClass = d.tier == Tier::High ? hw::GpuClass::High : d.tier == Tier::Mid ? hw::GpuClass::Mid : hw::GpuClass::Low;
    s.cpu.logicalThreads = d.tier == Tier::Low ? 4 : 8;
    s.cpu.physicalCores = s.cpu.logicalThreads;
    s.memory.totalBytes = (std::uint64_t)std::max(0, d.ramMB) * 1024ull * 1024ull;
    s.memory.availableBytes = s.memory.totalBytes / 2;
    s.os.family = d.platform == Platform::Ios ? "iOS" : "Android";
    s.renderer = hw::RendererInfo{};   // a phone's GPU renderer, not the editor's
}

std::string GameDisplayName(const std::string& buildName, const std::string& projectDir) {
    if (!buildName.empty() && buildName != "MyGame") return buildName;
    std::string d = projectDir;
    while (!d.empty() && (d.back() == '/' || d.back() == '\\')) d.pop_back();
    const std::size_t cut = d.find_last_of("/\\");
    return cut == std::string::npos ? d : d.substr(cut + 1);
}

PermissionPrompt MakePermissionPrompt(Platform p, okay::mobile::Permission perm, const std::string& gameName, const std::string& usage) {
    using P = okay::mobile::Permission;
    const std::string game = gameName.empty() ? std::string("the game") : gameName;
    PermissionPrompt out;
    if (p == Platform::Ios) {
        const char* what = "";
        switch (perm) {
            case P::Camera: what = "access the camera"; break;
            case P::Microphone: what = "access the microphone"; break;
            case P::Location: what = "use your location"; break;
            case P::Notifications: what = "send you notifications"; break;
            case P::Photos: what = "access your photos"; break;
            case P::Motion: what = "access your motion and fitness activity"; break;
            case P::Bluetooth: what = "use Bluetooth"; break;
            default: what = "do this"; break;
        }
        out.title = "\"" + game + "\" would like to " + what;
        out.body = usage.empty() ? std::string("(The project has no usage text for this permission: iOS would end the app here.)") : usage;
        out.allow = perm == P::Location ? "Allow While Using App" : "Allow";
        out.deny = "Don't Allow";
    } else {
        const char* what = "";
        switch (perm) {
            case P::Camera: what = "take pictures and record video"; break;
            case P::Microphone: what = "record audio"; break;
            case P::Location: what = "access this device's location"; break;
            case P::Notifications: what = "send you notifications"; break;
            case P::Photos: what = "access photos and videos on this device"; break;
            case P::Motion: what = "access your physical activity"; break;
            case P::Bluetooth: what = "find, connect to and see the position of nearby devices"; break;
            default: what = "do this"; break;
        }
        out.title = "Allow " + game + " to " + what + "?";
        out.body.clear();
        out.allow = (perm == P::Location || perm == P::Camera || perm == P::Microphone) ? "While using the app" : "Allow";
        out.deny = "Don't allow";
    }
    return out;
}

float VibrationShake(double start, double seconds, float strength, double now) {
    if (!(seconds > 0.0) || now < start || now >= start + seconds) return 0.0f;
    const double t = now - start;
    const double fade = 1.0 - t / seconds;
    const float s = std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 1.0f;
    return (float)(4.0 * s * fade * std::sin(t * 2.0 * 3.14159265358979 * 30.0));
}

const char* ThermalLabel(okay::hw::ThermalState t) { return okay::hw::ThermalStateName(t); }

} // namespace okay::devemu
