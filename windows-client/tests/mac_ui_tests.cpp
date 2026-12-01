#include <QtTest>
#include <QtWidgets>
#include "game_overlay.h"
#include "link_card.h"
#include "presenter_ink.h"
#include "youtube_surface.h"
#include "desktop_updates.h"
#include "stream_viewer.h"
#include <mach/mach.h>
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

class MacUiTests final : public QObject {
    Q_OBJECT
private slots:
    void inkReleaseWaitsForDecodedFrame() {
        StreamSurface surface;surface.setAttribute(Qt::WA_ShowWithoutActivating);surface.move(-20000,-20000);surface.resize(640,360);surface.drawing=true;
        QImage clean(640,360,QImage::Format_RGB32);clean.fill(QColor("#202020"));
        surface.frame=clean;surface.show();
        QJsonObject command;
        surface.submit=[&](QJsonObject value){command=value;};
        const QPoint begin(80,160),middle(320,160),end(560,160);
        QTest::mousePress(&surface,Qt::LeftButton,Qt::NoModifier,begin);
        QMouseEvent movement(QEvent::MouseMove,middle,surface.mapToGlobal(middle),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(&surface,&movement);
        QTest::qWait(100); // A partial revision may already be in the video pipeline.
        QTest::mouseRelease(&surface,Qt::LeftButton,Qt::NoModifier,end);
        QCOMPARE(surface.pendingDrafts(),1);
        QVERIFY(command["complete"].toBool());
        auto yellow=[](const QImage& image,QPoint logical){
            const auto c=image.pixelColor(logical*image.devicePixelRatio());
            return c.red()>200 && c.green()>145 && c.blue()<110;
        };
        QVERIFY(yellow(surface.grab().toImage(),QPoint(500,160)));
        for(int frame=0;frame<4;++frame){
            surface.observeInkFrame(clean);surface.frame=clean;
            QCOMPARE(surface.pendingDrafts(),1);
            QVERIFY(yellow(surface.grab().toImage(),QPoint(500,160)));
        }
        auto partial=clean.copy();
        QPainter partialPainter(&partial);
        ScreenInk::paint(partialPainter,partial.rect(),{{"peer","partial",QColor(surface.inkColor),
            ScreenInk::smoothPath({QPointF(.125,160./360),QPointF(.5,160./360)})}});
        partialPainter.end();surface.observeInkFrame(partial);surface.frame=partial;
        QCOMPARE(surface.pendingDrafts(),1); // Old partial frame cannot acknowledge the final endpoint.
        QVERIFY(yellow(surface.grab().toImage(),QPoint(500,160)));
        ScreenInk::Board board;board.session="fixture";command["session"]=board.session;
        // The captured final packet can have revision>1 because the partial was sent first.
        command["revision"]=1;QVERIFY(board.apply("mac",false,command));
        auto confirmed=clean.copy();QPainter finalPainter(&confirmed);
        ScreenInk::paint(finalPainter,confirmed.rect(),board.strokes);finalPainter.end();
        surface.observeInkFrame(confirmed);surface.frame=confirmed;
        QCOMPARE(surface.pendingDrafts(),0);
        QVERIFY(yellow(surface.grab().toImage(),QPoint(500,160)));
        StreamSurface remoteOnly;remoteOnly.resize(surface.size());remoteOnly.frame=confirmed;
        QCOMPARE(surface.grab().toImage(),remoteOnly.grab().toImage()); // No second local stroke/edge remains.
    }
    void inkDraftsAreBoundedAndReleased() {
        StreamSurface surface;surface.setAttribute(Qt::WA_ShowWithoutActivating);surface.move(-20000,-20000);surface.resize(640,360);surface.drawing=true;surface.show();
        surface.frame=QImage(640,360,QImage::Format_RGB32);surface.frame.fill(Qt::black);
        surface.submit=[](QJsonObject){};
        for(int i=0;i<20;++i){
            QTest::mousePress(&surface,Qt::LeftButton,Qt::NoModifier,QPoint(50,80+i*5));
            QTest::mouseRelease(&surface,Qt::LeftButton,Qt::NoModifier,QPoint(250,80+i*5));
        }
        QCOMPARE(surface.pendingDrafts(),12);
        surface.undoDraft();QCOMPARE(surface.pendingDrafts(),11);
        surface.discardDrafts();QCOMPARE(surface.pendingDrafts(),0);
        QTest::mousePress(&surface,Qt::LeftButton,Qt::NoModifier,QPoint(50,200));
        QTest::mouseRelease(&surface,Qt::LeftButton,Qt::NoModifier,QPoint(250,200));
        QCOMPARE(surface.pendingDrafts(),1);
        QTRY_COMPARE_WITH_TIMEOUT(surface.pendingDrafts(),0,11000); // Disconnected presenter must not retain paths forever.
    }
    void releasePresenterCanvases() {
        auto* screen=QGuiApplication::primaryScreen();QVERIFY(screen);
        for(int cycle=0;cycle<5;++cycle) {
            auto controller=std::make_unique<PresenterInk>(screen,WId(0));
            controller->refresh();QVERIFY(!controller->surface());
            ScreenInk::Board board;board.session="fixture";
            QVERIFY(board.apply("windows-viewer",false,{{"session","fixture"},{"type","stroke"},{"id","one"},
                {"color",ScreenInk::colors.first()},{"points",QJsonArray{QJsonArray{.4,.5},QJsonArray{.6,.5}}}}));
            controller->strokes=board.strokes;controller->refresh();
            QPointer<QWidget> canvas=controller->surface();QVERIFY(canvas);QVERIFY(canvas->isVisible());
            QVERIFY(canvas->windowFlags().testFlag(Qt::WindowTransparentForInput));
            const auto ink=canvas->grab().toImage();QVERIFY(!ink.isNull());
            bool yellow=false;
            for(int y=0;y<ink.height() && !yellow;++y)for(int x=0;x<ink.width();++x){
                const auto color=ink.pixelColor(x,y);
                if(color.alpha()>150 && color.red()>200 && color.green()>145 && color.blue()<110){yellow=true;break;}
            }
            QVERIFY(yellow);
            controller->strokes.clear();controller->refresh();QVERIFY(canvas.isNull());
            controller->strokes=board.strokes;controller->refresh();canvas=controller->surface();QVERIFY(canvas);
            controller.reset();QVERIFY(canvas.isNull());
        }
    }
    void releaseOverlayAndObserver() {
        QWidget main;main.setAttribute(Qt::WA_ShowWithoutActivating);main.move(-20000,-20000);main.resize(400,200);main.show();
        OverlayPreferences prefs;prefs.enabled=true;
        for(int cycle=0;cycle<5;++cycle){
            auto overlay=std::make_unique<GameOverlay>(main);
            QPointer<QWidget> tracked=overlay.get();
            overlay->configure(prefs);
            overlay->setPeople({{"identity","local"},{"name","Nimbo"},{"speaking",true},{"micKnown",true},{"mic",true}},
                QJsonArray{QJsonObject{{"identity","windows"},{"name","Windows"},{"micKnown",true},{"mic",false}}});
            overlay->show();QVERIFY(!overlay->grab().isNull());
            QVERIFY(overlay->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
            overlay.reset();QVERIFY(tracked.isNull());
            auto observer=std::make_unique<OverlayForeground>(prefs,[]{});
            QPointer<QObject> watched=observer.get();observer->refresh();observer.reset();QVERIFY(watched.isNull());
        }
    }
    void rejectWindowsUpdatePackage() {
        DesktopRelease release;
        QJsonObject manifest{{"schema",1},{"platform","windows-x64"},{"version","0.3.62"},
            {"sha256",QString(64,'a')},{"size",1024}};
        QVERIFY(!release.read(manifest));
        manifest["platform"]="macos-arm64";QVERIFY(release.read(manifest));
        QVERIFY(release.archive().path().endsWith("macos-arm64.zip"));
    }
    void localPlayerNativeLifecycleCycles(){
        if(QGuiApplication::platformName()!="cocoa")QSKIP("WKWebView requires a native macOS GUI session");
        QTemporaryDir fixture;QVERIFY(fixture.isValid());
        QFile page(fixture.filePath("video.html"));QVERIFY(page.open(QIODevice::WriteOnly));
        page.write(R"html(<!doctype html><html><head><style>html,body{margin:0;width:100%;height:100%;background:#2468ae;overflow:hidden}</style></head>
            <body><script>const report=value=>window.chrome.webview.postMessage(value);
            const hold=Number(new URLSearchParams(location.search).get('start')) ? 15500 : 100;
            window.startRequestedVideo=()=>{report('playing');setTimeout(()=>{report('pause:5000');report('pause:5000');report('pause:5000')},hold)};
            report('ready');</script></body></html>)html");page.close();
        auto footprint=[](){task_vm_info_data_t vm{};mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
            return task_info(mach_task_self(),TASK_VM_INFO,reinterpret_cast<task_info_t>(&vm),&count)==KERN_SUCCESS?qint64(vm.phys_footprint):qint64(-1);};
        const auto output=qEnvironmentVariable("NIMBO_PLAYER_MEMORY_REPORT");
        QFile report(output);if(!output.isEmpty())QVERIFY(report.open(QIODevice::WriteOnly));
        auto record=[&](QString phase,int cycle){
            auto counters=YoutubeSurface::nativeDiagnostics();
            counters["physicalFootprint"]=footprint();counters["phase"]=phase;counters["cycle"]=cycle;
            qInfo()<<phase<<cycle<<counters;
            if(report.isOpen()){report.write(QJsonDocument(counters).toJson(QJsonDocument::Compact)+"\n");report.flush();}
        };
        QWidget root;root.setAttribute(Qt::WA_ShowWithoutActivating);root.move(-20000,-20000);root.resize(1956,1536);root.show();root.move(-20000,-20000);
        @autoreleasepool {QTest::qWait(300);root.repaint();QTest::qWait(300);}
        record("baseline",0);
        for(int cycle=1;cycle<=5;++cycle){
            @autoreleasepool {
            QWidget card(&root);card.setGeometry(0,0,1956,1536);card.show();
            // The second view opens before the first release timer and outlives its deadline.
            auto player=std::make_unique<YoutubeSurface>(&card,"umogLehRxgc",cycle==2?5000:0,fixture.path());
            player->setGeometry(card.rect());QImage snapshot;QString error;bool paused=false;int completions=0;
            player->finished=[&](int,QString issue,QImage frame){snapshot=frame;error=issue;paused=true;++completions;};
            QTRY_VERIFY_WITH_TIMEOUT(paused,22000);QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(!snapshot.isNull());
            QCOMPARE(YoutubeSurface::nativeDiagnostics()["dataStores"].toInt(),1);
            record("paused-with-snapshot",cycle);
            qInfo()<<"snapshot bytes"<<snapshot.sizeInBytes()<<snapshot.size();
            QVERIFY(snapshot.width()<=qCeil(420*player->devicePixelRatioF()));
            QVERIFY(snapshot.height()<=qCeil(236*player->devicePixelRatioF()));
            QTest::qWait(100);QCOMPARE(completions,1);
            player.reset();snapshot={};
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
            QTest::qWait(300);
            record("deleted-before-pool-drain",cycle);
            }
            QTest::qWait(300);record("deleted-after-pool-drain",cycle);
            const auto idle=YoutubeSurface::nativeDiagnostics();
            QCOMPARE(idle["webViews"].toInt(),0);
            QCOMPARE(idle["dataStores"].toInt(),1);
        }
        QTRY_COMPARE_WITH_TIMEOUT(YoutubeSurface::nativeDiagnostics()["dataStores"].toInt(),0,17000);
        record("after-idle",5);
        const auto remaining=YoutubeSurface::nativeDiagnostics();
        QCOMPARE(remaining["browsers"].toInt(),0);QCOMPARE(remaining["webViews"].toInt(),0);
        QCOMPARE(remaining["delegates"].toInt(),0);QCOMPARE(remaining["nativeHosts"].toInt(),0);
        QCOMPARE(remaining["pendingSnapshots"].toInt(),0);
        QCOMPARE(remaining["dataStores"].toInt(),0);
    }
    void realYoutubeCardLifecycle() {
        const auto output=qEnvironmentVariable("NIMBO_QA_REAL_YOUTUBE_REPORT");
        if(output.isEmpty() || QGuiApplication::platformName()!="cocoa")
            QSKIP("Opt-in real YouTube test requires NIMBO_QA_REAL_YOUTUBE_REPORT and native macOS");
        qputenv("NIMBO_QA_SILENT_OUTPUT","1");
        QFile report(output);QVERIFY(report.open(QIODevice::WriteOnly));
        const auto mark=[&](const QString& text){
            report.write(QByteArray::number(QCoreApplication::applicationPid())+' '+text.toUtf8()+'\n');
            report.flush();
        };
        ServerApi api;
        QWidget root;root.setAttribute(Qt::WA_ShowWithoutActivating);root.resize(640,360);
        root.move(-20000,-20000);root.show();root.move(-20000,-20000);
        const auto makeCard=[&](const QString& id){
            const QString url="https://www.youtube.com/watch?v="+id;
            QUrlQuery query;query.addQueryItem("url",url);query.addQueryItem("channel","qa");query.addQueryItem("message",id);
            api.rememberPreview("/api/link-preview?"+query.toString(QUrl::FullyEncoded),{{"title","YouTube integration test"}});
            auto* card=new LinkCard(api,"qa",id,{url,QUrl(url)},[]{});
            card->setParent(&root);card->setGeometry(0,0,420,236);card->hide();
            return card;
        };
        auto* first=makeCard("umogLehRxgc");auto* second=makeCard("aqz-KE-bpKQ");
        int firstPosition=0,cycle=0;
        for(auto* card:{first,second,first}){
            int position=-1;QString error;QImage snapshot;
            auto current=[card]{return static_cast<YoutubeSurface*>(card->findChild<QWidget*>("youtubeSurface"));};
            mark("baseline "+QString::number(++cycle));card->show();
            @autoreleasepool {
                card->click();
                QTRY_VERIFY_WITH_TIMEOUT(current() && current()->accessibleName()==UiText::YoutubeVideoIsPlaying(),30000);
                mark("playing");
                auto done=current()->finished;
                current()->finished=[&position,&error,&snapshot,done](int time,QString issue,QImage frame){
                    position=time;error=issue;snapshot=frame;if(done)done(time,std::move(issue),std::move(frame));
                };
                QTest::qWait(1750);
                NSView* nativeRoot=(__bridge NSView*)reinterpret_cast<void*>(root.winId());
                WKWebView* web=nil;
                for(NSView* clip in nativeRoot.subviews)for(NSView* view in clip.subviews)
                    if([view isKindOfClass:WKWebView.class])web=(WKWebView*)view;
                QVERIFY(web);
                [web evaluateJavaScript:@"document.getElementById('player').contentWindow.postMessage(JSON.stringify({event:'command',func:'pauseVideo',args:[]}),'https://www.youtube-nocookie.com')" completionHandler:nil];
                QTRY_VERIFY_WITH_TIMEOUT(position>=0 && !current(),15000);
                QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(!snapshot.isNull());
            }
            QVERIFY(position>1000);
            if(cycle==1)firstPosition=position;
            if(cycle==3)QVERIFY(position>firstPosition+500);
            card->hide();
            mark("pause:"+QString::number(position)+" snapshot="+QString::number(snapshot.width()));mark("released");
            QElapsedTimer idle;idle.start();
            QTRY_COMPARE_WITH_TIMEOUT(YoutubeSurface::nativeDiagnostics()["dataStores"].toInt(),0,17000);
            QCOMPARE(YoutubeSurface::nativeDiagnostics()["webViews"].toInt(),0);
            mark("store-released");
            QTest::qWait(qMax(0,17000-int(idle.elapsed())));
        }
        mark("end");
    }
    void localPlayerSnapshotAndCleanup() {
        if(QGuiApplication::platformName()!="cocoa")QSKIP("WKWebView requires a native macOS GUI session");
        QTemporaryDir fixture;QVERIFY(fixture.isValid());
        QFile page(fixture.filePath("video.html"));QVERIFY(page.open(QIODevice::WriteOnly));
        page.write(R"html(<!doctype html><html><head><style>html,body{margin:0;width:100%;height:100%;background:#2468ae;overflow:hidden}</style></head>
            <body><script>
            const report=value=>window.chrome.webview.postMessage(value);
            window.startRequestedVideo=()=>{report('playing');setTimeout(()=>report('pause:12800'),2500)};
            report('ready');
            </script></body></html>)html");page.close();
        QScrollArea area;area.setAttribute(Qt::WA_ShowWithoutActivating);area.move(-20000,-20000);area.resize(560,375);
        auto* content=new QWidget;content->resize(500,1300);area.setWidget(content);
        QWidget card(content);card.setGeometry(12,70,420,236);area.show();
        auto player=std::make_unique<YoutubeSurface>(&card,"umogLehRxgc",5000,fixture.path());
        player->setGeometry(card.rect());int position=-1;QString error;QImage paused;bool started=false;
        player->started=[&]{started=true;};
        player->finished=[&](int ms,QString issue,QImage frame){position=ms;error=issue;paused=frame;};
        QTRY_VERIFY_WITH_TIMEOUT(started || !error.isEmpty(),15000);
        QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(started);
        QPointer<QWidget> host=area.findChild<QWidget*>("youtubeViewportHost",Qt::FindDirectChildrenOnly);QVERIFY(host);
        QVERIFY(!host->testAttribute(Qt::WA_NativeWindow));
        NSView* nativeRoot=(__bridge NSView*)reinterpret_cast<void*>(area.winId());
        NSView* nativeClip=nil;
        for(NSView* child in nativeRoot.subviews)
            for(NSView* grandchild in child.subviews)
                if([grandchild isKindOfClass:WKWebView.class])nativeClip=child;
        QVERIFY(nativeClip);QVERIFY(nativeClip.clipsToBounds);
        for(int offset:{0,145,550,0}){
            area.verticalScrollBar()->setValue(offset);
            const QRect full(player->mapTo(&area,QPoint()),player->size());
            const QRect viewport(area.viewport()->mapTo(&area,QPoint()),area.viewport()->size());
            const auto expected=full.intersected(viewport).intersected(area.rect());
            QCOMPARE(host->isVisible(),!expected.isEmpty());
            QCOMPARE(bool(nativeClip.hidden),expected.isEmpty());
            if(!expected.isEmpty()){
                QCOMPARE(nativeClip.frame.size.width,double(expected.width()));
                QCOMPARE(nativeClip.frame.size.height,double(expected.height()));
                QCOMPARE(nativeClip.frame.origin.x,double(expected.x()));
                QCOMPARE(nativeClip.frame.origin.y,nativeRoot.flipped?double(expected.y()):nativeRoot.bounds.size.height-expected.y()-expected.height());
            }
            if(!expected.isEmpty())QCOMPARE(host->geometry(),expected);
        }
        QTRY_COMPARE_WITH_TIMEOUT(position,12800,12000);QVERIFY(!paused.isNull());
        QCOMPARE(paused.pixelColor(paused.rect().center()),QColor("#2468ae"));
        QPointer<QObject> tracked=player.get();player.reset();QVERIFY(tracked.isNull());QVERIFY(host.isNull());
        // Releasing an in-flight navigation must disconnect all asynchronous native callbacks.
        int lateCalls=0;
        for(int cycle=0;cycle<5;++cycle){
            auto pending=std::make_unique<YoutubeSurface>(&card,"umogLehRxgc",0,fixture.path());
            pending->finished=[&](int,QString,QImage){++lateCalls;};
            pending.reset();
        }
        QTest::qWait(500);QCOMPARE(lateCalls,0);
        QVERIFY(area.findChildren<QWidget*>("youtubeViewportHost").isEmpty());
    }
};
int main(int argc,char** argv){
    QCoreApplication::setAttribute(Qt::AA_PluginApplication);
    QApplication app(argc,argv);MacUiTests tests;return QTest::qExec(&tests,argc,argv);
}
#include "mac_ui_tests.moc"
