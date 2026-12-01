#include "window.h"
#include "media_session.h"
#include "profile.h"
#include "version.h"
#include <QtWidgets>
#include <QtTest>
#include <QPermissions>
#include <QMediaDevices>
#include <QCameraDevice>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include "video_attachment.h"
#include "audio_attachment.h"
#include "link_card.h"
#include "mac_memory.h"
#include <QWindow>

QJsonObject macMemoryCameraEffects(const QByteArray& qtDeviceId);
bool macMemoryPauseOnline(QWidget* widget);
void macMemoryWithAutoreleasePool(const std::function<void()>& action);

// One real DesktopWindow, a disposable Go/LiveKit server, no user profile, no
// snapshots. Heap relief is disabled unless a separate diagnostic experiment
// explicitly requests it. This fixture reports footprint; object lifetime is
// asserted independently because footprint alone cannot establish a leak.
class NativeDesktopTests final : public QObject {
    Q_OBJECT
    QFile samples;
    QElapsedTimer clock;
    quint64 base=0;
    bool physical=false;
    qint64 cameraFrames=0,lastCameraFrames=0,lastSampleMs=0;
    qint64 cycleFrames=0,firstFrameMs=0,lastFrameMs=0;
    QSize lastFrameSize;
    QJsonObject allocatorRelief;
    qint64 firstVideoReadyMs=-1, afterReliefVideoReadyMs=-1;
    template<class T> static T* child(QWidget& window){
        for(auto* object:window.findChildren<QWidget*>())if(auto* value=dynamic_cast<T*>(object))return value;
        return nullptr;
    }
    static qint64 diskBytes(const QString& path){
        if(path.isEmpty())return 0;
        qint64 bytes=0;QDirIterator it(path,QDir::Files,QDirIterator::Subdirectories);
        while(it.hasNext()){it.next();bytes+=it.fileInfo().size();}return bytes;
    }
    void sample(const QString& phase,int cycle,const QString& state,int waitMs,DesktopWindow* window) {
        task_vm_info_data_t vm{};mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
        QVERIFY(task_info(mach_task_self(),TASK_VM_INFO,reinterpret_cast<task_info_t>(&vm),&count)==KERN_SUCCESS);
        if(!base)base=vm.phys_footprint;
        QJsonObject data{{"phase",phase},{"cycle",cycle},{"state",state},{"waitMs",waitMs},
            {"elapsedMs",clock.elapsed()},{"physicalFootprintBytes",double(vm.phys_footprint)},
            {"deltaBytes",double(qint64(vm.phys_footprint)-qint64(base))},{"pid",double(QCoreApplication::applicationPid())},
            {"cameraSource",physical?"physical-permission-already-granted":"synthetic-pattern"},
            {"profile","ephemeral-test-only"},{"purged",!allocatorRelief.isEmpty() || MacMemory::state().operations>0},
            {"blurEnabled",qEnvironmentVariableIsSet("NIMBO_QA_MEMORY_BLUR")},
            {"windowHidden",qEnvironmentVariableIsSet("NIMBO_QA_MEMORY_HIDE")}};
        if(!allocatorRelief.isEmpty())data["allocatorReliefExperiment"]=allocatorRelief;
        const auto& reclamation=MacMemory::state();
        data["allocatorReclamationEnabled"]=qEnvironmentVariableIntValue("NIMBO_QA_DISABLE_HEAP_RELEASE")!=1;
        data["allocatorReclamation"]=QJsonObject{{"operations",double(reclamation.operations)},
            {"lastNanoseconds",double(reclamation.lastNs)},{"peakNanoseconds",double(reclamation.peakNs)},
            {"returnedBytes",double(reclamation.returnedBytes)},
            {"pending",reclamation.timer && reclamation.timer->isActive()}};
        data["firstVideoReadyMs"]=firstVideoReadyMs;
        data["afterReliefVideoReadyMs"]=afterReliefVideoReadyMs;
        data["previewActiveDecoders"]=MediaPreviewQueue::activeDecoders();
        data["previewQueuedJobs"]=MediaPreviewQueue::queuedJobs();
        data["previewPlayerObjects"]=qApp->findChildren<QMediaPlayer*>("mediaPreviewDecoder").size();
        data["mallocNanoZoneEnv"]=qEnvironmentVariable("MallocNanoZone","unset");
        data["mallocStackLoggingEnv"]=qEnvironmentVariable("MallocStackLogging","unset");
        const auto now=clock.elapsed();
        data["localCameraFrames"]=cameraFrames;
        data["localFrameWidth"]=lastFrameSize.width();data["localFrameHeight"]=lastFrameSize.height();
        data["localFrameFpsSinceSample"]=(now>lastSampleMs)?1000.*(cameraFrames-lastCameraFrames)/(now-lastSampleMs):0.;
        data["localFrameCadenceFps"]=(cycleFrames>1 && lastFrameMs>firstFrameMs)?1000.*(cycleFrames-1)/(lastFrameMs-firstFrameMs):0.;
        lastCameraFrames=cameraFrames;lastSampleMs=now;
        if(physical)data["macCameraEffects"]=macMemoryCameraEffects(QMediaDevices::defaultVideoInput().id());
        if(window){
            data["devicePixelRatio"]=window->devicePixelRatioF();data["windowVisible"]=window->isVisible();
            data["windowExposed"]=window->windowHandle() && window->windowHandle()->isExposed();
            data["windowWidth"]=window->width();data["windowHeight"]=window->height();
            data["windowX"]=window->x();data["windowY"]=window->y();
            data["ownedWidgets"]=window->findChildren<QWidget*>().size();
            data["mediaSession"]=bool(window->media);data["videoFrames"]=window->trackFrames.size();
            data["voiceTimer"]=window->voiceControlTimer.isActive();data["inCall"]=window->inCall;
            data["overlay"]=bool(window->gameOverlay);data["viewer"]=bool(window->viewer);
            data["sounds"]=window->callSounds.size();data["cameraMode"]=window->cameraMode;
            if(window->media)data["mediaResources"]=window->media->diagnostics();
            data["mediaPlayers"]=window->findChildren<QMediaPlayer*>().size()+qApp->findChildren<QMediaPlayer*>().size();
            data["videoSinks"]=window->findChildren<QVideoSink*>().size()+qApp->findChildren<QVideoSink*>().size();
            data["audioBufferOutputs"]=window->findChildren<QAudioBufferOutput*>().size();
            data["webKit"]=YoutubeSurface::nativeDiagnostics();
            qint64 stillBytes=0,pixmapBytes=0;int localPlayers=0,cards=0;
            for(auto* object:window->findChildren<QWidget*>()){
                if(auto* card=dynamic_cast<VideoAttachment*>(object)){stillBytes+=card->frame.sizeInBytes();localPlayers+=bool(card->player);++cards;}
                if(auto* card=dynamic_cast<AudioAttachment*>(object)){localPlayers+=bool(card->player);++cards;}
                if(auto* card=dynamic_cast<LinkCard*>(object)){
                    for(auto* pixmap:{&card->picture,&card->pausedPicture})pixmapBytes+=qint64(pixmap->width())*pixmap->height()*pixmap->depth()/8;
                    ++cards;
                }
            }
            data["attachmentPlayers"]=localPlayers;data["attachmentCards"]=cards;
            data["retainedAttachmentImageBytes"]=double(stillBytes);data["retainedLinkPixmapBytes"]=double(pixmapBytes);
            data["apiPreviewCacheKiB"]=window->api.previews.totalCost();
            data["diskMediaCacheBytes"]=double(diskBytes(window->api.mediaDir));
        }
        samples.write(QJsonDocument(data).toJson(QJsonDocument::Compact)+"\n");samples.flush();
        qInfo().noquote()<<phase<<cycle<<state<<"footprintMiB"<<double(vm.phys_footprint)/1048576.;
        if(qEnvironmentVariableIsSet("NIMBO_QA_VM_SNAPSHOT") && QStringList{"quiet-server","loaded","active","paused-1s","paused-30s"}.contains(state)){
            const auto ack=qEnvironmentVariable("NIMBO_QA_ARTIFACTS")+"/.vmmap-"+phase+"-"+QString::number(cycle)+"-"+state;
            const int limit=qEnvironmentVariableIsSet("NIMBO_QA_HEAP_STACKS")?240000:25000;
            QElapsedTimer waiting;waiting.start();while(!QFileInfo::exists(ack) && waiting.elapsed()<limit)QTest::qWait(50);
            QVERIFY2(QFileInfo::exists(ack),"vmmap stage acknowledgement timed out");
        }
    }
    void quietSamples(const QString& phase,DesktopWindow& window){
        QTest::qWait(5000);sample(phase,0,"idle-5s",5000,&window);
        QTest::qWait(25000);sample(phase,0,"idle-30s",30000,&window);
    }
    static void selectVoice(DesktopWindow& window){
        for(int i=0;i<window.channels->count();++i)
            if(window.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice"){
                window.channels->setCurrentRow(i);return;
            }
        QFAIL("Synthetic server has no voice channel");
    }
    void pauseSamples(QString phase,int cycle,DesktopWindow& w,int cycles){
        QTest::qWait(1000);sample(phase,cycle,"paused-1s",1000,&w);
        QTest::qWait(4000);sample(phase,cycle,"paused-5s",5000,&w);
        if(!qEnvironmentVariableIsSet("NIMBO_QA_QUIET_CLEANUP") && (cycle==1 || cycle==cycles)){
            QTest::qWait(25000);sample(phase,cycle,"paused-30s",30000,&w);
        }
    }
    void sequence(DesktopWindow& w){
        const auto stages=qEnvironmentVariable("NIMBO_QA_SEQUENCE_STAGES", "camera,video,audio,online").split(',');
        const int cycles=qBound(1,qEnvironmentVariableIntValue("NIMBO_QA_MEMORY_CYCLES"),20);
        int textRow=-1;
        for(int i=0;i<w.channels->count();++i)
            if(w.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="text"){textRow=i;break;}
        QVERIFY(textRow>=0);
        const auto channel=w.channels->item(textRow)->data(Qt::UserRole).toJsonObject()["id"].toString();
        const QString link="https://www.youtube.com/watch?v=umogLehRxgc";
        QUrlQuery query;query.addQueryItem("url",link);query.addQueryItem("channel",channel);query.addQueryItem("message",qEnvironmentVariable("NIMBO_QA_LINK_MESSAGE_ID"));
        w.api.rememberPreview("/api/link-preview?"+query.toString(QUrl::FullyEncoded),{{"title","Local synthetic video fixture"}});
        w.channels->setCurrentRow(textRow);
        QTRY_VERIFY_WITH_TIMEOUT(child<VideoAttachment>(w) && child<AudioAttachment>(w) && child<LinkCard>(w),15000);
        auto expose=[&](QWidget* card){
            for(int i=0;i<w.messages->count();++i){auto* row=w.messages->itemWidget(w.messages->item(i));
                if(row && row->isAncestorOf(card)){w.messages->scrollToItem(w.messages->item(i),QAbstractItemView::PositionAtCenter);break;}}
            card->update();QTest::qWait(500);
        };
        expose(child<VideoAttachment>(w));QTRY_VERIFY_WITH_TIMEOUT(child<VideoAttachment>(w)->property("posterReady").toBool(),15000);
        expose(child<AudioAttachment>(w));QTRY_VERIFY_WITH_TIMEOUT(child<AudioAttachment>(w)->play->isEnabled(),15000);
        QTest::qWait(5000);sample("sequence-fixtures",0,"loaded",5000,&w);
        for(int cycle=1;cycle<=cycles;++cycle){
            sample("sequence",cycle,"baseline",0,&w);
            if(stages.contains("camera")){
            macMemoryWithAutoreleasePool([&]{
            selectVoice(w);w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,12000);
            w.media->setBlur(qEnvironmentVariableIsSet("NIMBO_QA_MEMORY_BLUR"),12);
            cycleFrames=0;firstFrameMs=lastFrameMs=0;
            QObject cameraObserver;
            connect(w.media.get(),&VoiceEvents::participantFrame,&cameraObserver,[&](QString who,bool share,const QImage& frame){
                if(who.isEmpty() && !share && !frame.isNull()){
                    ++cameraFrames;lastFrameSize=frame.size();lastFrameMs=clock.elapsed();
                    if(!cycleFrames++)firstFrameMs=lastFrameMs;
                }
            });
            w.media->changeVideo(false,physical?2:1,{}, {},{});
            QTRY_COMPARE_WITH_TIMEOUT(w.cameraMode,physical?2:1,12000);
            QTRY_VERIFY_WITH_TIMEOUT(!w.trackFrames.isEmpty(),15000);
            QTest::qWait(2000);sample("sequence-camera",cycle,"active",2000,&w);
            w.media->changeVideo(false,0,{}, {},{});QTRY_COMPARE_WITH_TIMEOUT(w.cameraMode,0,10000);
            });if(QTest::currentTestFailed())return;
            pauseSamples("sequence-camera",cycle,w,cycles);
            macMemoryWithAutoreleasePool([&]{
            w.leaveCall();QTRY_VERIFY_WITH_TIMEOUT(!w.inCall&&!w.media,10000);
            w.channels->setCurrentRow(textRow);
            QTRY_VERIFY_WITH_TIMEOUT(child<VideoAttachment>(w)&&child<AudioAttachment>(w)&&child<LinkCard>(w),15000);
            sample("sequence-camera-left",cycle,"idle",0,&w);
            });if(QTest::currentTestFailed())return;
            }
            if(stages.contains("video")){
            macMemoryWithAutoreleasePool([&]{
            auto* videoCard=child<VideoAttachment>(w);expose(videoCard);
            QElapsedTimer playbackTimer;playbackTimer.start();videoCard->play->click();
            QTRY_VERIFY_WITH_TIMEOUT(videoCard->player && videoCard->player->position()>100,15000);
            if(firstVideoReadyMs<0)firstVideoReadyMs=playbackTimer.elapsed();
            QTest::qWait(1500);sample("sequence-local-video",cycle,"active",1500,&w);
            videoCard->play->click();QTRY_VERIFY(!videoCard->player);
            });if(QTest::currentTestFailed())return;
            pauseSamples("sequence-local-video",cycle,w,cycles);
            }
            if(stages.contains("audio")){
            macMemoryWithAutoreleasePool([&]{
            auto* audioCard=child<AudioAttachment>(w);expose(audioCard);
            QTRY_VERIFY_WITH_TIMEOUT(audioCard->play->isEnabled(),15000);audioCard->play->click();
            QTRY_VERIFY_WITH_TIMEOUT(audioCard->player && audioCard->player->position()>100,15000);
            QTest::qWait(1500);sample("sequence-local-audio",cycle,"active",1500,&w);
            audioCard->play->click();QTRY_VERIFY(!audioCard->player);
            });if(QTest::currentTestFailed())return;
            pauseSamples("sequence-local-audio",cycle,w,cycles);
            }
            if(stages.contains("online")){
            macMemoryWithAutoreleasePool([&]{
            auto* linkCard=child<LinkCard>(w);expose(linkCard);linkCard->click();
            QTRY_VERIFY_WITH_TIMEOUT(linkCard->player && linkCard->player->accessibleName()==UiText::YoutubeVideoIsPlaying(),30000);
            QTest::qWait(750);sample("sequence-online",cycle,"active",750,&w);
            QTest::qWait(1000);QVERIFY(macMemoryPauseOnline(&w));
            QTRY_VERIFY_WITH_TIMEOUT(!linkCard->player,15000);QVERIFY(!linkCard->pausedPicture.isNull());
            });if(QTest::currentTestFailed())return;
            pauseSamples("sequence-online",cycle,w,cycles);
            }
        }
        if(qEnvironmentVariableIsSet("NIMBO_QA_QUIET_CLEANUP") || qEnvironmentVariableIsSet("NIMBO_QA_FINAL_QUIET_CLEANUP")){
            macMemoryWithAutoreleasePool([&]{
                selectVoice(w);
                QTRY_VERIFY(!child<VideoAttachment>(w) && !child<AudioAttachment>(w) && !child<LinkCard>(w));
                QVERIFY(!w.media && !w.inCall && w.trackFrames.isEmpty());
                QTRY_COMPARE(YoutubeSurface::nativeDiagnostics()["webViews"].toInt(),0);
            });if(QTest::currentTestFailed())return;
            pauseSamples("quiet-channel",0,w,1);
            QTest::qWait(25000);sample("quiet-channel",0,"paused-30s",30000,&w);
            if(qEnvironmentVariableIsSet("NIMBO_QA_ALLOCATOR_RELIEF_EXPERIMENT")){
                malloc_statistics_t before{}, after{};
                task_vm_info_data_t vmBefore{}, vmAfter{};
                mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
                task_info(mach_task_self(),TASK_VM_INFO,reinterpret_cast<task_info_t>(&vmBefore),&count);
                malloc_zone_statistics(nullptr,&before);
                QElapsedTimer timer;timer.start();
                const bool allZones=qEnvironmentVariableIsSet("NIMBO_QA_ALLOCATOR_RELIEF_ALL_ZONES");
                const auto released=malloc_zone_pressure_relief(allZones?nullptr:malloc_default_zone(),0);
                const auto elapsed=timer.nsecsElapsed();
                malloc_zone_statistics(nullptr,&after);
                count=TASK_VM_INFO_COUNT;
                task_info(mach_task_self(),TASK_VM_INFO,reinterpret_cast<task_info_t>(&vmAfter),&count);
                allocatorRelief={{"returnedBytes",double(released)},{"elapsedNanoseconds",double(elapsed)},
                    {"liveBytesBefore",double(before.size_in_use)},{"liveBytesAfter",double(after.size_in_use)},
                    {"liveBlocksBefore",double(before.blocks_in_use)},{"liveBlocksAfter",double(after.blocks_in_use)},
                    {"footprintBytesBefore",double(vmBefore.phys_footprint)},{"footprintBytesAfter",double(vmAfter.phys_footprint)},
                    {"zone",allZones?"all-zones":"malloc_default_zone"},{"evidenceOfLeakFix",false}};
                QTest::qWait(1000);sample("allocator-relief",0,"paused-1s",1000,&w);
                QTest::qWait(4000);sample("allocator-relief",0,"paused-5s",5000,&w);
                macMemoryWithAutoreleasePool([&]{
                    w.channels->setCurrentRow(textRow);
                    QTRY_VERIFY_WITH_TIMEOUT(child<VideoAttachment>(w),15000);
                    auto* videoCard=child<VideoAttachment>(w);expose(videoCard);
                    QTRY_VERIFY_WITH_TIMEOUT(videoCard->play->isEnabled(),15000);
                    QElapsedTimer playbackTimer;playbackTimer.start();videoCard->play->click();
                    QTRY_VERIFY_WITH_TIMEOUT(videoCard->player && videoCard->player->position()>100,15000);
                    afterReliefVideoReadyMs=playbackTimer.elapsed();
                    QTest::qWait(1500);sample("allocator-relief-replay",0,"active",1500,&w);
                    videoCard->play->click();QTRY_VERIFY(!videoCard->player);
                    selectVoice(w);
                });if(QTest::currentTestFailed())return;
                QTest::qWait(1000);sample("allocator-relief-replay",0,"paused-1s",1000,&w);
            }
        }
    }
private slots:
    void initTestCase(){
        QApplication::setStyle("Fusion");
        QCoreApplication::setOrganizationName("Nimbo QA");
        QCoreApplication::setApplicationName("Nimbo memory cycle tests");
        QCoreApplication::setApplicationVersion(NIMBO_DESKTOP_VERSION);
        const auto output=qEnvironmentVariable("NIMBO_QA_ARTIFACTS");QVERIFY(!output.isEmpty());
        QVERIFY(QDir().mkpath(output));samples.setFileName(output+"/memory.jsonl");
        QVERIFY(samples.open(QIODevice::WriteOnly));clock.start();
        physical=qEnvironmentVariableIsSet("NIMBO_QA_PHYSICAL_CAMERA");
        if(physical && qApp->checkPermission(QCameraPermission{})!=Qt::PermissionStatus::Granted)
            QSKIP("Physical camera permission is not already granted; no permission request was made");
        if(physical){
            const auto device=QMediaDevices::defaultVideoInput();QJsonArray formats;
            for(const auto& format:device.videoFormats())formats.append(QJsonObject{
                {"width",format.resolution().width()},{"height",format.resolution().height()},
                {"minFps",format.minFrameRate()},{"maxFps",format.maxFrameRate()},
                {"pixelFormat",int(format.pixelFormat())}});
            QFile metadata(output+"/camera-metadata.json");QVERIFY(metadata.open(QIODevice::WriteOnly));
            metadata.write(QJsonDocument(QJsonObject{{"description",device.description()},
                {"defaultDevice",device.isDefault()},{"supportedFormats",formats},
                {"framesSaved",false}}).toJson());
        }
    }
    void cycles(){
        const QUrl server(qEnvironmentVariable("NIMBO_NATIVE_TEST_URL"));
        QVERIFY(server.scheme()=="http" && server.host()=="127.0.0.1");
        const auto phase=qEnvironmentVariable("NIMBO_QA_MEMORY_PHASE","all");
        QTemporaryDir store;QVERIFY(store.isValid());
        auto window=std::make_unique<DesktopWindow>(store.path(),true);
        auto& w=*window;w.resize(1150,780);
        if(qEnvironmentVariableIsSet("NIMBO_QA_MEMORY_HIDE"))w.setAttribute(Qt::WA_DontShowOnScreen);
        w.setWindowTitle("Nimbo — isolated memory QA");w.show();
        if(qEnvironmentVariableIsSet("NIMBO_QA_MEMORY_OFFSCREEN")){QTest::qWait(250);w.move(-w.width()+1,30);}
        w.address->setText(server.toString());w.nickname->setText("Memory QA");
        w.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));w.loginButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.rooms.isEmpty() && !w.selfId.isEmpty(),10000);
        selectVoice(w);QTest::qWait(5000);sample("baseline",0,"quiet-server",5000,&w);
        if(phase=="sequence")sequence(w);
        if(phase=="all" || phase=="voice"){
            for(int cycle=1;cycle<=5;++cycle){
                w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,12000);
                QTest::qWait(1000);sample("voice",cycle,"joined",1000,&w);
                w.leaveCall();QTRY_VERIFY_WITH_TIMEOUT(!w.inCall && !w.media,10000);
                QTest::qWait(1000);sample("voice",cycle,"left",1000,&w);
                QCOMPARE(w.trackFrames.size(),0);QVERIFY(!w.gameOverlay && !w.presenterInk);
                QVERIFY(!w.voiceControlTimer.isActive());
            }
            quietSamples("voice",w);
        }
        if(phase=="all" || phase=="camera"){
            w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,12000);
            QTest::qWait(1000);sample("camera",0,"voice-before-camera",1000,&w);
            w.media->setBlur(qEnvironmentVariableIsSet("NIMBO_QA_MEMORY_BLUR"),12);
            QObject observer;
            connect(w.media.get(),&VoiceEvents::participantFrame,&observer,[&](QString who,bool share,const QImage& frame){
                if(who.isEmpty() && !share && !frame.isNull()){
                    ++cameraFrames;lastFrameSize=frame.size();lastFrameMs=clock.elapsed();
                    if(!cycleFrames++)firstFrameMs=lastFrameMs;
                }
            });
            for(int cycle=1;cycle<=5;++cycle){
                const auto before=cameraFrames;
                cycleFrames=0;firstFrameMs=lastFrameMs=0;
                w.media->changeVideo(false,physical?2:1,{}, {},{});
                QTRY_COMPARE_WITH_TIMEOUT(w.cameraMode,physical?2:1,12000);
                if(physical)QTRY_VERIFY_WITH_TIMEOUT(cameraFrames>before,12000);
                QTest::qWait(1000);sample("camera",cycle,"on",1000,&w);
                w.media->changeVideo(false,0,{}, {},{});
                QTRY_COMPARE_WITH_TIMEOUT(w.cameraMode,0,10000);
                QTest::qWait(1000);sample("camera",cycle,"off-voice-continues",1000,&w);
                QVERIFY(w.inCall);const auto resources=w.media->diagnostics();
                QCOMPARE(resources["captures"].toInt(),0);QCOMPARE(resources["effects"].toInt(),0);
                QCOMPARE(resources["encoderQueues"].toInt(),0);
            }
            quietSamples("camera-off-voice",w);
            w.leaveCall();QTRY_VERIFY_WITH_TIMEOUT(!w.inCall && !w.media,10000);
            QTest::qWait(1000);sample("camera",0,"left",1000,&w);
            QCOMPARE(w.trackFrames.size(),0);QVERIFY(!w.gameOverlay && !w.presenterInk);
            quietSamples("camera-left",w);
        }
        w.close();window.reset();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QTest::qWait(1000);sample("end",0,"window-destroyed",1000,nullptr);
        if(qEnvironmentVariableIsSet("NIMBO_QA_MEMORY_LEAK_HOLD"))QTest::qWait(15000);
    }
};
QTEST_MAIN(NativeDesktopTests)
#include "mac_memory_cycle_tests.moc"
