#pragma once
#include "mac_capture.h"
#include "share_picker.h"
#include <QtWidgets>
#include <QScreenCapture>
#include <QMediaCaptureSession>
#include <QVideoSink>
#include <QVideoFrame>
#include <QWindowCapture>

// Explicit QA entry point; no DesktopWindow/profile/server is constructed.
// Real pixels remain only in capture buffers and are never saved in the report.
inline int verifyScreenPicker(const QString& directory){
    if(directory.isEmpty() || !QDir().mkpath(directory))return 2;
    QJsonObject report{{"permissionGranted",macScreenCaptureAllowed()},{"frames",0},{"errorCode",0},
                       {"pickerShown",false},{"selectionConfirmed",false},{"captureStopped",true}};
    auto finish=[&](int result){
        report["passed"]=result==0;
        QSaveFile file(QDir(directory).filePath("screen-picker-check.json"));
        const auto bytes=QJsonDocument(report).toJson();
        if(!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit())return 2;
        return result;
    };
    if(!macScreenCaptureAllowed()){report["status"]="permission-required-or-restart-needed";return finish(3);}
    report["monitorSources"]=QGuiApplication::screens().size();
    report["windowSources"]=macCaptureWindows().size();
    QWidget parent;parent.resize(760,560);parent.setWindowTitle("Nimbo screen capture verification");parent.show();
    QTimer select;select.setInterval(50);
    QObject::connect(&select,&QTimer::timeout,&parent,[&]{
        auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if(!dialog || dialog->objectName()!="sharePicker")return;
        report["pickerShown"]=true;
        auto sources=dialog->findChildren<QPushButton*>("source");
        auto* confirm=dialog->findChild<QPushButton*>("confirm");
        if(sources.isEmpty() || !confirm){dialog->reject();select.stop();return;}
        auto* preview=sources.front()->findChild<QLabel*>("sourcePreview");
        if(!preview || (!preview->property("thumbnailReady").toBool() && !preview->property("thumbnailFailed").toBool()))return;
        report["thumbnailReady"]=preview->property("thumbnailReady").toBool();
        const auto size=preview->property("thumbnailPixels").toSize();
        report["thumbnailWidth"]=size.width();report["thumbnailHeight"]=size.height();
        sources.front()->click();
        if(confirm->isEnabled()){report["selectionConfirmed"]=true;confirm->click();}
        select.stop();
    });select.start();
    QTimer deadline;deadline.setSingleShot(true);deadline.setInterval(15000);
    QObject::connect(&deadline,&QTimer::timeout,&parent,[]{if(auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()))dialog->reject();});
    deadline.start();const auto source=chooseShareSource(&parent);select.stop();deadline.stop();
    if(!source || source->screen.isEmpty()){report["status"]="selection-failed";return finish(1);}
    QScreen* selected=nullptr;
    for(auto* screen:QGuiApplication::screens())if(screen->name()==source->screen)selected=screen;
    if(!selected){report["status"]="source-disappeared";return finish(1);}
    int frames=0,error=0;
    {
        QScreenCapture capture;QMediaCaptureSession session;QVideoSink sink;QEventLoop loop;
        session.setScreenCapture(&capture);session.setVideoSink(&sink);capture.setScreen(selected);
        QObject::connect(&sink,&QVideoSink::videoFrameChanged,&loop,[&](const QVideoFrame& frame){if(frame.isValid() && ++frames>=3)loop.quit();});
        QObject::connect(&capture,&QScreenCapture::errorOccurred,&loop,[&](QScreenCapture::Error code,const QString&){error=int(code);loop.quit();});
        QTimer limit;limit.setSingleShot(true);QObject::connect(&limit,&QTimer::timeout,&loop,&QEventLoop::quit);
        limit.start(8000);capture.start();if(!error)loop.exec();capture.stop();
        session.setScreenCapture(nullptr);session.setVideoSink(nullptr);sink.setVideoFrame({});
        report["captureStopped"]=!capture.isActive();
    }
    report["frames"]=frames;report["errorCode"]=error;
    report["status"]=frames>=3 && !error?"captured-and-stopped":"capture-failed-or-timed-out";
    return finish(frames>=3 && !error && report["thumbnailReady"].toBool()?0:1);
}
