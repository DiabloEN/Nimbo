#include "../src/mac_share_sources.h"

#include <iostream>
#include <limits>

int main() {
    using namespace MacShareSources;
    int failures = 0;
    int checks = 0;
    auto expect = [&](bool actual, bool expected, const char* name) {
        ++checks;
        if (actual != expected) {
            std::cerr << "FAIL: " << name << '\n';
            ++failures;
        }
    };
    const WindowFacts normal{42, 100, 0, 800, 600, ActivationPolicy::Regular,
                             "com.example.editor", "Document", true};
    const auto accepted = [](const WindowFacts& window) { return isApplicationWindow(window, 99); };
    expect(accepted(normal), true, "ordinary application");
    auto sample = normal;
    sample.title = {};
    expect(accepted(sample), true, "untitled window");
    sample.onScreen = false;
    expect(accepted(sample), true, "untitled window in another Space");
    sample.activationPolicy = ActivationPolicy::Accessory;
    expect(accepted(sample), true, "accessory app with a normal window");
    sample.activationPolicy = ActivationPolicy::Unknown;
    sample.bundleId = {};
    expect(accepted(sample), true, "missing optional app metadata");
    sample.width = 32;
    sample.height = 24;
    expect(accepted(sample), true, "small real window");
    sample = normal;
    sample.bundleId = "com.apple.TextEdit";
    expect(accepted(sample), true, "ordinary Apple app");
    for (const auto title : {"WiFi", "AudioVideoModule", "Item-0"}) {
        sample.title = title;
        expect(accepted(sample), true, "system-like title on a real document");
    }
    for (const auto id : {"com.apple.controlcenter", "com.apple.systemuiserver",
                          "com.apple.notificationcenterui", "com.apple.dock",
                          "com.apple.WindowManager"}) {
        sample = normal;
        sample.bundleId = id;
        expect(accepted(sample), false, "system UI agent even with normal window layer");
    }
    for (const int layer : {std::numeric_limits<int>::min(), -1, 3, 25, 1000}) {
        sample = normal;
        sample.layer = layer;
        expect(accepted(sample), false, "desktop, floating panel, menu or overlay");
    }
    sample = normal;
    sample.activationPolicy = ActivationPolicy::Prohibited;
    expect(accepted(sample), false, "prohibited background owner");
    sample = normal;
    sample.ownerPid = 99;
    expect(accepted(sample), false, "own picker/application");
    sample.ownerPid = 0;
    expect(accepted(sample), false, "invalid owner");
    sample = normal;
    sample.windowId = 0;
    expect(accepted(sample), false, "invalid window ID");
    for (const double dimension : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                                    std::numeric_limits<double>::quiet_NaN()}) {
        sample = normal;
        sample.width = dimension;
        expect(accepted(sample), false, "invalid width");
        sample = normal;
        sample.height = dimension;
        expect(accepted(sample), false, "invalid height");
    }
    const DisplayRect left{-1920, 0, 1920, 1080};
    const DisplayRect main{0, 0, 1440, 900};
    // Display names are intentionally absent: identical marketing names do not
    // identify a display. Matching requires the entire normalized rectangle.
    std::vector<DisplayFacts> displays{{11, left}, {22, main}};
    expect(uniqueDisplayId(left, displays) == 11, true, "negative-origin monitor");
    expect(uniqueDisplayId(main, displays) == 22, true, "main monitor");
    expect(uniqueDisplayId({0, 0, 2880, 1800}, displays) == 0, true,
           "same origin but different pixel/logical size must not match");
    expect(uniqueDisplayId({0, 0, 1440, 901}, displays) == 0, true, "full bounds required");
    expect(uniqueDisplayId({0, 0, 0, 0}, displays) == 0, true, "invalid query");
    displays.push_back({33, main});
    expect(uniqueDisplayId(main, displays) == 0, true, "ambiguous mirrored displays");
    displays.pop_back();
    displays.push_back({22, main});
    expect(uniqueDisplayId(main, displays) == 22, true, "duplicate record with same identity");
    displays = {{0, main}};
    expect(uniqueDisplayId(main, displays) == 0, true, "invalid native identity");
    expect(uniqueDisplayId(main, {}) == 0, true, "disconnected display");
    std::cout << checks - failures << '/' << checks << " source-policy checks passed\n";
    return failures ? 1 : 0;
}
