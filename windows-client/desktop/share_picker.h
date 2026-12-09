#pragma once
#include <QCapturableWindow>
#include <QString>
#include <optional>
#include <functional>

class QWidget;
struct ShareSource {
    QString screen;
    QCapturableWindow window;
};
std::optional<ShareSource> chooseShareSource(QWidget* parent);
struct MusicApplication {quint32 pid=0;QString executable;};
void chooseMusicApplication(QWidget* parent,const MusicApplication& current,std::function<bool(MusicApplication)> apply);
