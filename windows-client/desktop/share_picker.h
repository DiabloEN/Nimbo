#pragma once
#include <QCapturableWindow>
#include <QString>
#include <optional>

class QWidget;
struct ShareSource {
    QString screen;
    QCapturableWindow window;
};
std::optional<ShareSource> chooseShareSource(QWidget* parent);

#ifdef Q_OS_MACOS
#include <functional>
#include "mac_capture.h"
// Native operations are injectable so the production picker can be checked
// with synthetic sources without capturing a user’s desktop.
struct MacSharePickerActions {
    std::function<QList<MacWindowSource>()> windows=macCaptureWindows;
    std::function<uint32_t(QScreen*)> display=macDisplayForScreen;
    std::function<void(quintptr,uint32_t,QSize,QObject*,std::function<void(QImage)>)> thumbnail=macCaptureThumbnailAsync;
    std::function<void(QObject*)> cancel=macCancelCaptureThumbnails;
};
std::optional<ShareSource> chooseMacShareSource(QWidget* parent,const MacSharePickerActions& actions);
// Dependency injection lets permission-denied/restart states be tested without
// changing TCC or prompting for real screen permission.
struct MacScreenPermissionActions {
    std::function<bool()> allowed;
    std::function<bool()> request;
    std::function<bool()> openSettings;
    std::function<bool()> restart;
};
bool ensureMacScreenCaptureAccess(QWidget* parent,const MacScreenPermissionActions& actions);
#endif
