#pragma once

#include <CoreGraphics/CoreGraphics.h>
#include <QImage>
#include <QSize>
#include <algorithm>
#include <cmath>

namespace MacCaptureImage {

inline QSize thumbnailSize(double width, double height, QSize requestedPixels) {
    if (requestedPixels.isEmpty() || !std::isfinite(width) || !std::isfinite(height)
        || width <= 0 || height <= 0) return {};
    const QSize limit = requestedPixels.boundedTo(QSize(640, 360));
    const double scale = std::min({1.0, limit.width() / width, limit.height() / height});
    return QSize(std::clamp(qRound(width * scale), 1, limit.width()),
                 std::clamp(qRound(height * scale), 1, limit.height()));
}

inline QImage copy(CGImageRef source, QSize requestedPixels) {
    if (!source) return {};
    const QSize size = thumbnailSize(CGImageGetWidth(source), CGImageGetHeight(source), requestedPixels);
    if (size.isEmpty()) return {};
    QImage result(size, QImage::Format_RGBA8888_Premultiplied);
    if (result.isNull()) return {};
    result.fill(Qt::transparent);
    CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (!colors) return {};
    CGContextRef context = CGBitmapContextCreate(result.bits(), size.width(), size.height(), 8,
        result.bytesPerLine(), colors, CGBitmapInfo(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(colors);
    if (!context) return {};
    CGContextSetBlendMode(context, kCGBlendModeCopy);
    CGContextDrawImage(context, CGRectMake(0, 0, size.width(), size.height()), source);
    CGContextRelease(context);
    return result;
}

} // namespace MacCaptureImage
