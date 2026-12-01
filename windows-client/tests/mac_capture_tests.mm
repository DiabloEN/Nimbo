#include "mac_capture_image.h"
#include "mac_thumbnail_queue.h"

#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>

#define REQUIRE(expression) do { \
    if (!(expression)) { \
        std::cerr << "Check failed at line " << __LINE__ << " " << #expression << '\n'; \
        std::exit(EXIT_FAILURE); \
    } \
} while (false)

namespace {
void checkImageConversion() {
    // Two distinct rows, premultiplied RGBA and eight bytes of padding per row.
    const std::array<unsigned char, 40> pixels{
        255,0,0,255, 128,0,0,128, 0,0,0,0,        77,77,77,77, 78,78,78,78,
        0,0,255,255, 0,255,0,255, 255,255,0,255, 79,79,79,79, 80,80,80,80
    };
    CGDataProviderRef provider = CGDataProviderCreateWithData(nullptr, pixels.data(), pixels.size(), nullptr);
    REQUIRE(provider);
    CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    REQUIRE(colors);
    CGImageRef source = CGImageCreate(3, 2, 8, 32, 20, colors,
        CGBitmapInfo(kCGImageAlphaPremultipliedLast) | kCGBitmapByteOrder32Big,
        provider, nullptr, false, kCGRenderingIntentDefault);
    REQUIRE(source);
    const QImage image = MacCaptureImage::copy(source, QSize(640, 360));
    REQUIRE(image.size() == QSize(3, 2));
    REQUIRE(image.format() == QImage::Format_RGBA8888_Premultiplied);
    REQUIRE(image.pixelColor(0, 0) == QColor(255, 0, 0));
    REQUIRE(image.pixelColor(1, 0) == QColor(255, 0, 0, 128));
    REQUIRE(image.constScanLine(0)[4] == 128);
    REQUIRE(image.pixelColor(2, 0) == QColor(0, 0, 0, 0));
    REQUIRE(image.pixelColor(0, 1) == QColor(0, 0, 255));
    REQUIRE(image.pixelColor(1, 1) == QColor(0, 255, 0));
    REQUIRE(image.pixelColor(2, 1) == QColor(255, 255, 0));
    REQUIRE(MacCaptureImage::copy(source, QSize(2, 1)).size() == QSize(2, 1));
    REQUIRE(MacCaptureImage::copy(nullptr, QSize(640, 360)).isNull());
    REQUIRE(MacCaptureImage::thumbnailSize(2300, 1560, QSize(1280, 720)) == QSize(531, 360));
    REQUIRE(MacCaptureImage::thumbnailSize(10000, 1, QSize(640, 360)) == QSize(640, 1));
    REQUIRE(MacCaptureImage::thumbnailSize(2300, 1560, QSize()).isEmpty());
    CGImageRelease(source);
    CGColorSpaceRelease(colors);
    CGDataProviderRelease(provider);
}

void checkQueue() {
    std::vector<quintptr> started;
    std::vector<quintptr> delivered;
    std::array<MacThumbnailQueue::Completion, 8> captureDone;
    auto queue = std::make_unique<MacThumbnailQueue>([&](auto source, auto completion) {
        started.push_back(source.window);
        captureDone.at(source.window) = std::move(completion);
    });
    auto first = std::make_unique<QObject>();
    auto waiting = std::make_unique<QObject>();
    QObject reused, visible;
    auto submit = [&](quintptr id, QObject* context) {
        queue->submit({id, 0, QSize(100, 50)}, context, [&, id](QImage) { delivered.push_back(id); });
    };
    submit(1, first.get());
    submit(2, &reused);
    submit(3, waiting.get());
    submit(4, &reused);
    submit(5, &visible);
    REQUIRE((started == std::vector<quintptr>{1, 2}));

    // Destroy the context of an active request and an enqueued request.
    // Cancel a live context, then submit a fresh request with the same context.
    first.reset();
    waiting.reset();
    queue->cancel(&reused);
    submit(6, &reused);
    REQUIRE((started == std::vector<quintptr>{1, 2}));
    captureDone[2]({});
    REQUIRE((started == std::vector<quintptr>{1, 2, 5}));
    captureDone[2]({});
    REQUIRE((started == std::vector<quintptr>{1, 2, 5}));
    captureDone[1]({});
    REQUIRE((started == std::vector<quintptr>{1, 2, 5, 6}));
    REQUIRE(delivered.empty());
    captureDone[5]({});
    captureDone[6]({});
    REQUIRE((delivered == std::vector<quintptr>{5, 6}));

    submit(7, &visible);
    queue.reset();
    captureDone[7]({});
    REQUIRE((delivered == std::vector<quintptr>{5, 6}));
}
} // namespace

int main() {
    checkImageConversion();
    checkQueue();
    std::cout << "macOS thumbnail RGBA, alpha, row stride, orientation, dimensions and queue lifetime passed\n";
}
