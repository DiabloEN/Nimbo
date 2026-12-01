#pragma once

#include <QDir>

#ifdef Q_OS_WIN
// Called only for the registered Windows installation.
bool repairInstalledShortcuts(const QString &exe, const QDir &programs, const QDir &desktop);

#endif
