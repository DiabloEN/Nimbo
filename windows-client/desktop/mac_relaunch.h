#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>
#include <QWidget>

namespace MacRelaunch {
inline QStringList persistentArguments(){
    const auto current=QCoreApplication::arguments();QStringList result;
    for(int i=1;i<current.size();++i){
        if(current[i]=="--data-dir" && i+1<current.size()){result<<current[i]<<current[++i];}
        else if(current[i].startsWith("--data-dir="))result<<current[i];
        else if(current[i]=="--synthetic-media")result<<current[i];
    }
    return result;
}
inline bool schedule(QWidget* window,const QStringList& arguments=persistentArguments()){
    const auto bundle=QDir(QCoreApplication::applicationDirPath()+"/../..").absolutePath();
    if(!window || !bundle.endsWith(".app") || !QFileInfo::exists(bundle+"/Contents/Info.plist"))return false;
    if(window->property("nimboRelaunchPending").toBool())return false;
    // Fixed shell code, all variable values passed as positional argv. Never
    // interpolate a profile path or executable path into shell source. Wait for
    // normal closeEvent/leaveCall and process destruction before LaunchServices.
    const QString script=QStringLiteral(
        "old_pid=$1; bundle=$2; shift 2; tries=0; "
        "while /bin/kill -0 \"$old_pid\" 2>/dev/null; do "
        "tries=$((tries+1)); [ \"$tries\" -lt 300 ] || exit 1; /bin/sleep 0.1; done; "
        "exec /usr/bin/open -n \"$bundle\" --args \"$@\"");
    QProcess launcher;launcher.setProgram("/bin/sh");
    launcher.setArguments(QStringList{"-c",script,"nimbo-relaunch",QString::number(QCoreApplication::applicationPid()),bundle}+arguments);
    launcher.setStandardOutputFile(QProcess::nullDevice());launcher.setStandardErrorFile(QProcess::nullDevice());
    if(!launcher.startDetached())return false;
    window->setProperty("nimboRelaunchPending",true);
    QTimer::singleShot(0,window,[window]{window->close();});
    return true;
}
}
