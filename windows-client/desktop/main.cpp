#include "window.h"
#include "version.h"
#include "installed_shortcuts.h"
#include "profile.h"
#ifdef Q_OS_MACOS
#include "screen_capture_probe.h"
#include "mac_relaunch.h"
#endif
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QJsonDocument>
#include <QFontDatabase>
#include <QStandardPaths>
#include <QSaveFile>
#include <QSettings>

static bool finishInstalledUpdate() {
#ifdef Q_OS_WIN
    const QDir directory(QCoreApplication::applicationDirPath());
    QFile replacement(directory.filePath("uninstall-update.bin"));
    QSettings registration("HKEY_CURRENT_USER\\Software\\Nimbo\\DesktopPreview", QSettings::NativeFormat);
    const QString installed = registration.value("InstallDir").toString();
    if (installed.isEmpty() || QDir(QDir::fromNativeSeparators(installed)) != directory) return false;
    const bool linksReady = repairInstalledShortcuts(QCoreApplication::applicationFilePath(),
        QDir(QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation)),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)));
    if (!replacement.exists()) return false;
    QSaveFile uninstaller(directory.filePath("Uninstall.exe"));
    if (!replacement.open(QIODevice::ReadOnly) || !uninstaller.open(QIODevice::WriteOnly)) return false;
    const auto bytes = replacement.readAll();
    if (bytes.size() != replacement.size() || !bytes.startsWith("MZ") ||
        uninstaller.write(bytes) != bytes.size() || !uninstaller.commit()) return false;
    QSettings listing("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\NimboDesktopPreview", QSettings::NativeFormat);
    listing.setValue("DisplayName", "Nimbo");
    listing.setValue("DisplayVersion", QCoreApplication::applicationVersion());
    listing.setValue("DisplayIcon",directory.filePath("assets/nimbo.ico"));
    listing.setValue("UninstallString","\""+directory.filePath("Uninstall.exe")+"\"");
    if (!linksReady) qWarning("Nimbo could not repair all installed shortcuts");
    replacement.close();
    replacement.remove();
    return true;
#else
    return false; // macOS launches the app bundle directly; no Windows installer state.
#endif
}

int main(int argc, char** argv) {
    QApplication app(argc,argv);
    app.setOrganizationName("Nimbo"); app.setApplicationName("Nimbo Desktop"); app.setApplicationVersion(NIMBO_DESKTOP_VERSION);
    app.setApplicationDisplayName("Nimbo");
    const bool installedUpdate=finishInstalledUpdate();
    QApplication::setStyle("Fusion");
    QCommandLineParser parser;parser.addHelpOption();parser.addVersionOption();
    parser.addOption({"data-dir","Profile storage directory","directory"});
    parser.addOption({"screenshot","Save the initial window for visual acceptance","file"});
    parser.addOption({"synthetic-media","Use generated audio and video for local media verification"});
#ifdef Q_OS_MACOS
    parser.addOption({"verify-relaunch","Verify isolated delayed bundle relaunch"});
    parser.addOption({"verify-relaunch-result","Finish isolated delayed bundle relaunch verification"});
    parser.addOption({"verify-screen-picker","Verify granted screen picker and real capture without saving pixels"});
    parser.addOption({"verify-local-storage","Verify synthetic profile persistence in the signed app"});
#endif
    parser.process(app);
#ifdef Q_OS_MACOS
    if(parser.isSet("verify-relaunch") || parser.isSet("verify-relaunch-result")){
        const auto directory=parser.value("data-dir");
        if(directory.isEmpty() || !QDir().mkpath(directory))return 2;
        const bool resumed=parser.isSet("verify-relaunch-result");
        const auto path=QDir(directory).filePath(resumed?"relaunch-after.json":"relaunch-before.json");
        QSaveFile report(path);
        const auto bytes=QJsonDocument(QJsonObject{{"pid",QCoreApplication::applicationPid()},
            {"resumed",resumed},{"isolated",true}}).toJson();
        if(!report.open(QIODevice::WriteOnly) || report.write(bytes)!=bytes.size() || !report.commit())return 2;
        if(resumed)return 0;
        QWidget parent;parent.setWindowTitle("Nimbo relaunch verification");parent.resize(400,200);parent.show();
        QTimer::singleShot(100,&parent,[&]{
            if(!MacRelaunch::schedule(&parent,{"--verify-relaunch-result","--data-dir",directory}))app.exit(1);
        });
        return app.exec();
    }
    if(parser.isSet("verify-screen-picker"))return verifyScreenPicker(parser.value("data-dir"));
    if(parser.isSet("verify-local-storage")){
        // Explicit QA isolation: never read or write the user's real profile/key.
        if(!parser.isSet("synthetic-media") || parser.value("data-dir").isEmpty() ||
           !qEnvironmentVariableIsSet("NIMBO_QA_KEYCHAIN"))return 2;
        const QDir folder(parser.value("data-dir"));
        if(!QDir().mkpath(folder.absolutePath()))return 2;
        const QByteArray plain("Nimbo synthetic local profile persistence v1");
        QFile previous(folder.filePath("storage-check.encrypted"));
        bool resumed=previous.exists();
        try{
            if(resumed && (!previous.open(QIODevice::ReadOnly) || DesktopProfile::unprotect(previous.readAll())!=plain))return 1;
            const auto sealed=DesktopProfile::protect(plain);
            if(DesktopProfile::unprotect(sealed)!=plain)return 1;
            QSaveFile file(previous.fileName());
            if(!file.open(QIODevice::WriteOnly) || file.write(sealed)!=sealed.size() || !file.commit())return 1;
            QSaveFile report(folder.filePath("storage-check.json"));
            const auto result=QJsonDocument(QJsonObject{{"passed",true},{"resumed",resumed},{"synthetic",true}}).toJson();
            if(!report.open(QIODevice::WriteOnly) || report.write(result)!=result.size() || !report.commit())return 1;
        }catch(const std::exception&){qWarning("Synthetic local profile verification failed");return 1;}
        return 0;
    }
#endif
    const auto updateView=qgetenv("NIMBO_UPDATE_VIEW");
    qunsetenv("NIMBO_UPDATE_VIEW");
    DesktopWindow window(parser.value("data-dir").isEmpty()?QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation):parser.value("data-dir"),parser.isSet("synthetic-media"),
                         QJsonDocument::fromJson(updateView).object(),updateView.isEmpty() && installedUpdate && parser.isSet("data-dir"));
    if(parser.isSet("screenshot"))window.setAttribute(Qt::WA_DontShowOnScreen);
#ifdef Q_OS_MACOS
    window.startMemoryDiagnostics();
#endif
    window.show();
    if(parser.isSet("screenshot"))QTimer::singleShot(150,&window,[&]{app.exit(window.grab().save(parser.value("screenshot"))?0:1);});
    return app.exec();
}
