#pragma once
#include <QImage>
#include <QList>
#include <QSize>
#include <QString>
#include <cstdint>
#include <functional>
class QObject;
class QScreen;

struct MacWindowSource {
    quintptr id;
    QString title;
    QString program;
    uint32_t ownerPid = 0;
};

uint32_t macWindowProcess(quintptr window);
QString macWindowProgram(quintptr window);
QList<MacWindowSource> macCaptureWindows();
uint32_t macDisplayForScreen(QScreen* screen);
bool macScreenCaptureAllowed();
bool macRequestScreenCapture();
bool macOpenScreenCaptureSettings();

// Main-thread API. Exactly one of window/displayId identifies the source.
void macCaptureThumbnailAsync(quintptr window, uint32_t displayId, QSize pixels,
                              QObject* context, std::function<void(QImage)> callback);
void macCancelCaptureThumbnails(QObject* context);
