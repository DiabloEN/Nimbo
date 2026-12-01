#pragma once
#include <QRect>
#include <QtGui/qwindowdefs.h>
class QWidget;
namespace MacUi {
struct Foreground { WId window=0, game=0; };
Foreground foreground();
QRect windowBounds(WId window);
void configureOverlay(QWidget* widget, WId above=0);
void styleCaption(QWidget* widget);
bool animationsEnabled();
}
