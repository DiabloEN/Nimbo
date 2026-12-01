#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>

#include <QBackingStore>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPainter>
#include <QScopeGuard>
#include <QSet>
#include <QWindow>
#include <QtTest>
#include <mach/mach.h>

namespace {
constexpr QRgb background = qRgb(15, 24, 50);
constexpr QRgb marker = qRgb(44, 188, 227);
constexpr QRgb frames[] = {qRgb(238, 31, 78), qRgb(37, 196, 90), qRgb(87, 112, 220)};
const QRect video(25, 30, 490, 276);
const QRect source(100, 400, 80, 80);
const QPoint scrollOffset(100, 0);
const QRect destination = source.translated(scrollOffset);

quint64 footprintMiB() {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS)
        return 0;
    return info.phys_footprint / (1024 * 1024);
}

// Model a compositor retaining an old surface across the next paint. This
// makes the test exercise the adaptive swap chain even with its window offscreen.
auto pinSurface(IOSurfaceRef surface) {
    CFRetain(surface);
    IOSurfaceIncrementUseCount(surface);
    return qScopeGuard([surface] {
        IOSurfaceDecrementUseCount(surface);
        CFRelease(surface);
    });
}

class RasterTestWindow final : public QWindow {
public:
    RasterTestWindow() : store(this) {
        setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
        resize(1150, 780);
        setPosition(-20000, -20000);
        setOpacity(0);
    }

    void paintFull() {
        store.resize(size());
        const QRect area(QPoint(), size());
        paint(area, [&](QPainter& painter) {
            painter.fillRect(area, QColor::fromRgb(background));
            painter.fillRect(source, QColor::fromRgb(marker));
        });
    }

    void paintVideo(QRgb color) {
        paint(video, [&](QPainter& painter) { painter.fillRect(video, QColor::fromRgb(color)); });
    }

    bool scrollMarker() {
        if (!store.scroll(source, scrollOffset.x(), scrollOffset.y()))
            return false;
        store.flush(destination);
        return true;
    }

    IOSurfaceRef presentedSurface() const {
        auto* view = (__bridge NSView*)reinterpret_cast<void*>(winId());
        const auto surface = (__bridge IOSurfaceRef)view.layer.contents;
        return surface && CFGetTypeID(surface) == IOSurfaceGetTypeID() ? surface : nullptr;
    }

private:
    template<class Draw>
    void paint(const QRegion& region, Draw draw) {
        store.beginPaint(region);
        QPainter painter(store.paintDevice());
        painter.setClipRegion(region);
        draw(painter);
        painter.end();
        store.endPaint();
        store.flush(region);
    }

    QBackingStore store;
};

// Read only the test window's generated pixels, directly from its CA layer.
void verifyFrame(const RasterTestWindow& window, QRgb videoColor, QRgb destinationColor) {
    const auto surface = window.presentedSurface();
    QVERIFY(surface);
    const auto scale = window.devicePixelRatio();
    QCOMPARE(IOSurfaceGetWidth(surface), size_t(qRound(window.width() * scale)));
    QCOMPARE(IOSurfaceGetHeight(surface), size_t(qRound(window.height() * scale)));
    QCOMPARE(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, nullptr), kIOReturnSuccess);
    const auto unlockSurface = qScopeGuard([surface] { IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, nullptr); });
    const auto* base = static_cast<const uchar*>(IOSurfaceGetBaseAddress(surface));
    const auto stride = IOSurfaceGetBytesPerRow(surface);
    const auto pixel = [&](QPoint point) {
        const auto* row = reinterpret_cast<const QRgb*>(base + qRound(point.y() * scale) * stride);
        return row[qRound(point.x() * scale)];
    };
    QCOMPARE(pixel(video.topLeft()), videoColor);
    QCOMPARE(pixel(video.bottomRight()), videoColor);
    QCOMPARE(pixel(source.center()), marker);
    QCOMPARE(pixel(destination.center()), destinationColor);
    QCOMPARE(pixel(QPoint(2, 2)), background);
    QCOMPARE(pixel(QPoint(window.width() - 2, window.height() - 2)), background);
}
} // namespace

class MacBackingStoreTests final : public QObject {
    Q_OBJECT

private slots:
    void preservesPresentedFrameAcrossPaintScrollResizeAndIdle() {
        QCOMPARE(QGuiApplication::platformName(), QStringLiteral("cocoa"));
        RasterTestWindow window;
        window.show();
        window.paintFull();

        QElapsedTimer clock;
        clock.start();
        qint64 maxFrameGap = 0;
        qint64 previousFrame = 0;
        for (int frame = 0; frame < 90; ++frame) {
            @autoreleasepool {
                QTest::qWait(qMax(0, (frame + 1) * 33 - int(clock.elapsed())));
                if (frame == 30 || frame == 60) {
                    window.resize(frame == 30 ? QSize(1030, 720) : QSize(1150, 780));
                    window.paintFull();
                }
                const auto color = frames[frame % 3];
                window.paintVideo(color);
                verifyFrame(window, color, background);
                if (QTest::currentTestFailed())
                    return;
                const auto now = clock.elapsed();
                maxFrameGap = qMax(maxFrameGap, now - previousFrame);
                previousFrame = now;
            }
        }
        qInfo("90 partial updates at DPR %.1f in %lld ms, max gap %lld ms, footprint %llu MiB",
              window.devicePixelRatio(), clock.elapsed(), maxFrameGap, footprintMiB());

        {
            const auto first = window.presentedSurface();
            QVERIFY(first);
            const auto pinFirst = pinSurface(first);
            window.paintVideo(frames[0]);
            const auto second = window.presentedSurface();
            QVERIFY(second && second != first);
            const auto pinSecond = pinSurface(second);
            window.paintVideo(frames[1]);
            const auto third = window.presentedSurface();
            QVERIFY(third && third != first && third != second);
        }
        const auto front = IOSurfaceGetID(window.presentedSurface());
        QTest::qWait(1850);
        verifyFrame(window, frames[1], background);
        QVERIFY(window.presentedSurface());
        QCOMPARE(IOSurfaceGetID(window.presentedSurface()), front);
        qInfo("Idle footprint %llu MiB", footprintMiB());

        QVERIFY(window.scrollMarker());
        verifyFrame(window, frames[1], marker);
        QSet<IOSurfaceID> sparseSurfaces;
        for (int frame = 0; frame < 6; ++frame) {
            @autoreleasepool {
                QTest::qWait(1000);
                const auto color = frames[frame % 3];
                window.paintVideo(color);
                verifyFrame(window, color, marker);
                if (QTest::currentTestFailed())
                    return;
                sparseSurfaces.insert(IOSurfaceGetID(window.presentedSurface()));
            }
        }
        qInfo("6 updates at 1 Hz used %lld surface IDs", sparseSurfaces.size());

        window.hide();
        QTest::qWait(1750);
        qInfo("Hidden idle footprint %llu MiB", footprintMiB());
        window.show();
        window.paintFull();
        window.paintVideo(frames[0]);
        verifyFrame(window, frames[0], background);
    }
};

QTEST_MAIN(MacBackingStoreTests)
#include "mac_backingstore_tests.moc"
