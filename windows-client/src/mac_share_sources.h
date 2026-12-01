#pragma once

#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace MacShareSources {

enum class ActivationPolicy { Unknown, Regular, Accessory, Prohibited };

struct WindowFacts {
    std::uint32_t windowId = 0;
    std::int64_t ownerPid = 0;
    int layer = 0;
    double width = 0;
    double height = 0;
    ActivationPolicy activationPolicy = ActivationPolicy::Unknown;
    std::string_view bundleId;
    // These are intentionally not exclusion criteria. An untitled window or
    // a window in another Space can still be a valid user-selected source.
    std::string_view title;
    bool onScreen = false;
};

inline bool isSystemSurfaceOwner(std::string_view bundleId) {
    // Exact identities only: do not reject all Apple apps or localized titles
    // such as "WiFi", which could also be legitimate document/window names.
    return bundleId == "com.apple.controlcenter"
        || bundleId == "com.apple.systemuiserver"
        || bundleId == "com.apple.notificationcenterui"
        || bundleId == "com.apple.dock"
        || bundleId == "com.apple.WindowManager";
}

inline bool isApplicationWindow(const WindowFacts& window, std::int64_t ownPid) {
    // Accessory applications may have real user windows. Missing application
    // metadata is not proof of a system surface, so Unknown is also retained.
    // Layer zero selects normal windows, excluding menus, desktop and floating
    // utility/overlay surfaces. No arbitrary minimum size hides small windows.
    return window.windowId != 0 && window.ownerPid > 0 && window.ownerPid != ownPid
        && window.layer == 0
        && std::isfinite(window.width) && std::isfinite(window.height)
        && window.width > 0 && window.height > 0
        && window.activationPolicy != ActivationPolicy::Prohibited
        && !isSystemSurfaceOwner(window.bundleId);
}

struct DisplayRect {
    // Logical desktop coordinates after the native adapter's normalization.
    std::int64_t x = 0, y = 0, width = 0, height = 0;
};

struct DisplayFacts {
    std::uint32_t displayId = 0;
    DisplayRect geometry;
};

inline std::uint32_t uniqueDisplayId(const DisplayRect& screen,
                                     const std::vector<DisplayFacts>& displays) {
    if (screen.width <= 0 || screen.height <= 0) return 0;
    std::uint32_t result = 0;
    for (const auto& display : displays) {
        const auto& bounds = display.geometry;
        if (!display.displayId || bounds.x != screen.x || bounds.y != screen.y
            || bounds.width != screen.width || bounds.height != screen.height) continue;
        // Mirrored/ambiguous matches must not silently capture the first screen.
        if (result && result != display.displayId) return 0;
        result = display.displayId;
    }
    return result;
}

} // namespace MacShareSources
