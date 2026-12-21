#pragma once
#include <QCapturableWindow>
#include <QString>
#include <optional>
#include <functional>
#include <memory>

class QWidget;
class WindowShareSource;
struct ShareSource {
    enum class Kind { Monitor, Window } kind;
    QString screen;
    QCapturableWindow window;
    std::shared_ptr<const WindowShareSource> identity;
};
std::optional<ShareSource> chooseShareSource(QWidget* parent);
struct MusicApplication {quint32 pid=0;QString executable;};
void chooseMusicApplication(QWidget* parent,const MusicApplication& current,std::function<bool(MusicApplication)> apply);
