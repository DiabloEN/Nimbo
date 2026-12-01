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
