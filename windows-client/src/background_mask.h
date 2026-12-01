#pragma once
#include <QImage>
#include <algorithm>
#include <cmath>

namespace BackgroundFilter {
// Operates at inference resolution, never retains full camera frames. Static
// edges average out inference noise; changed image regions follow the new mask
// immediately so a moving head does not leave a foreground trail.
class TemporalMask final {
public:
    QImage apply(const QImage& confidence, const QImage& frame) {
        if (confidence.isNull() || frame.isNull()) {
            previousMask_ = {}; previousFrame_ = {}; return {};
        }
        auto current = frame.size() == confidence.size() ? frame :
            frame.scaled(confidence.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        current = current.convertToFormat(QImage::Format_RGBA8888);
        auto stable = confidence.convertToFormat(QImage::Format_Grayscale8);
        if (previousMask_.size() == stable.size()) {
            QImage difference(stable.size(), QImage::Format_Grayscale8);
            for (int y = 0; y < stable.height(); ++y) {
                const auto* now = current.constScanLine(y);
                const auto* before = previousFrame_.constScanLine(y);
                auto* delta = difference.scanLine(y);
                for (int x = 0; x < stable.width(); ++x) {
                    int change = 0;
                    for (int c = 0; c < 3; ++c)
                        change = std::max(change, std::abs(int(now[x*4+c])-before[x*4+c]));
                    delta[x] = uchar(change);
                }
            }
            for (int y = 0; y < stable.height(); ++y) {
                auto* out = stable.scanLine(y);
                const auto* history = previousMask_.constScanLine(y);
                for (int x = 0; x < stable.width(); ++x) {
                    // Expand motion by one inference pixel to include antialiased
                    // boundaries beside the actual changed pixels.
                    int change = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        const auto* row = difference.constScanLine(std::clamp(y+dy, 0, stable.height()-1));
                        for (int dx = -1; dx <= 1; ++dx)
                            change = std::max(change, int(row[std::clamp(x+dx, 0, stable.width()-1)]));
                    }
                    const float motion = std::clamp((change-8)/24.f, 0.f, 1.f);
                    const float weight = .2f + .8f*motion;
                    out[x] = uchar(std::lround(history[x] + weight*(int(out[x])-history[x])));
                }
            }
        }
        previousMask_ = stable;
        previousFrame_ = current;
        return stable;
    }
    qsizetype retainedBytes() const { return previousMask_.sizeInBytes() + previousFrame_.sizeInBytes(); }
private:
    QImage previousMask_, previousFrame_;
};
}
