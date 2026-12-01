#pragma once
#include <QImage>
#include <QRect>
#include <QString>
#include <cstdint>
#include <functional>
class QObject;

uint32_t macWindowProcess(quintptr window);
QString macWindowProgram(quintptr window);
bool macScreenCaptureAllowed();
bool macRequestScreenCapture();
bool macOpenScreenCaptureSettings();

void macCaptureThumbnailAsync(quintptr window, const QRect& monitor, QObject* context, std::function<void(QImage)> callback);
