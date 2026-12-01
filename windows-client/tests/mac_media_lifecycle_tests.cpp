#include <QtTest>
#include <QtWidgets>
#include "audio_attachment.h"
#include "video_attachment.h"
#include "media_preview.h"

class NativeDesktopTests final : public QObject {
    Q_OBJECT
    QString videoPath,audioPath;
    QTemporaryDir fixtures;
    static void drainDeletes(){
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QCoreApplication::processEvents();
    }
private slots:
    void initTestCase(){
        qputenv("NIMBO_QA_SILENT_OUTPUT","1");
        qputenv("NIMBO_QA_DISABLE_HEAP_RELEASE","1");
        videoPath=qEnvironmentVariable("NIMBO_QA_VIDEO_FIXTURE");
        audioPath=qEnvironmentVariable("NIMBO_QA_AUDIO_FIXTURE");
        QVERIFY(fixtures.isValid());
        if(videoPath.isEmpty()){
            videoPath=fixtures.filePath("video.mp4");
            QProcess generator;
            generator.start(QStringLiteral(NIMBO_MEDIA_FIXTURE_GENERATOR),{videoPath});
            QVERIFY(generator.waitForStarted());QVERIFY(generator.waitForFinished(45000));
            QCOMPARE(generator.exitStatus(),QProcess::NormalExit);QCOMPARE(generator.exitCode(),0);
        }
        if(audioPath.isEmpty()){
            audioPath=fixtures.filePath("audio.wav");QFile audio(audioPath);
            QVERIFY(audio.open(QIODevice::WriteOnly));
            QDataStream wave(&audio);wave.setByteOrder(QDataStream::LittleEndian);
            const QByteArray silence(160000,0);
            wave.writeRawData("RIFF",4);wave<<quint32(36+silence.size());wave.writeRawData("WAVEfmt ",8);
            wave<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(8000)<<quint32(16000)<<quint16(2)<<quint16(16);
            wave.writeRawData("data",4);wave<<quint32(silence.size());audio.write(silence);audio.close();
        }
        QVERIFY(QFileInfo::exists(videoPath));QVERIFY(QFileInfo::exists(audioPath));
    }
    void cleanup(){
        drainDeletes();
        QTRY_COMPARE(MediaPreviewQueue::activeDecoders(),0);
        QTRY_COMPARE(MediaPreviewQueue::queuedJobs(),0);
        QTRY_VERIFY(qApp->findChildren<QMediaPlayer*>().isEmpty());
    }
    void cancelledPreviewCannotDeliverLateFrame(){
        QObject owner;int callbacks=0;
        MediaPreviewQueue::request(&owner,videoPath,{320,180},[&](qint64,QImage){++callbacks;});
        auto* queue=MediaPreviewQueue::instance().data();QVERIFY(queue);
        QPointer<QMediaPlayer> oldPlayer=queue->active;QVERIFY(oldPlayer);
        MediaPreviewQueue::cancel(&owner);
        QCOMPARE(MediaPreviewQueue::activeDecoders(),0);
        QVERIFY(oldPlayer->source().isEmpty());QVERIFY(!oldPlayer->videoSink());
        QTRY_VERIFY(oldPlayer.isNull());QTest::qWait(250);
        QCOMPARE(callbacks,0);
    }
    void cancelOnRealFrameSuppressesQueuedResult(){
        QObject owner;int callbacks=0;bool received=false;bool cleared=false;
        MediaPreviewQueue::request(&owner,videoPath,{320,180},[&](qint64,QImage){++callbacks;});
        auto* player=MediaPreviewQueue::instance()->active;
        QPointer<QVideoSink> sink=player->videoSink();QVERIFY(sink);
        connect(sink,&QVideoSink::videoFrameChanged,&owner,[&](const QVideoFrame& frame){
            if(!frame.isValid() || received)return;
            received=true;MediaPreviewQueue::cancel(&owner);
            cleared=player->source().isEmpty() && !player->videoSink() && !sink->videoFrame().isValid();
        });
        QTRY_VERIFY_WITH_TIMEOUT(received,15000);QVERIFY(cleared);
        QTRY_VERIFY(sink.isNull());QTest::qWait(250);QCOMPARE(callbacks,0);
    }
    void queuedOwnerCancellationReleasesCallbackPayload(){
        QObject activeOwner,queuedOwner;
        auto payload=std::make_shared<int>(17);std::weak_ptr<int> weak=payload;
        int callbacks=0;
        MediaPreviewQueue::request(&activeOwner,videoPath,{320,180},[&](qint64,QImage){++callbacks;});
        MediaPreviewQueue::request(&queuedOwner,videoPath,{320,180},[payload](qint64,QImage){});
        payload.reset();QVERIFY(!weak.expired());
        QCOMPARE(MediaPreviewQueue::queuedJobs(),1);
        MediaPreviewQueue::cancel(&queuedOwner);
        QVERIFY(weak.expired());QCOMPARE(MediaPreviewQueue::queuedJobs(),0);
        MediaPreviewQueue::cancel(&activeOwner);drainDeletes();QCOMPARE(callbacks,0);
    }
    void channelDestructionCancelsActiveAndQueuedOwners(){
        auto channel=std::make_unique<QObject>();
        auto* first=new QObject(channel.get());auto* second=new QObject(channel.get());
        int callbacks=0;
        MediaPreviewQueue::request(first,videoPath,{320,180},[&](qint64,QImage){++callbacks;});
        MediaPreviewQueue::request(second,audioPath,{},[&](qint64,QImage){++callbacks;});
        QCOMPARE(MediaPreviewQueue::activeDecoders(),1);QCOMPARE(MediaPreviewQueue::queuedJobs(),1);
        channel.reset();
        QCOMPARE(MediaPreviewQueue::activeDecoders(),0);QCOMPARE(MediaPreviewQueue::queuedJobs(),0);
        drainDeletes();QTest::qWait(250);QCOMPARE(callbacks,0);
    }
    void previewStopsDecoderBeforeResultCallback(){
        QObject owner;bool delivered=false;bool released=false;QImage image;
        MediaPreviewQueue::request(&owner,videoPath,{320,180},[&](qint64 duration,QImage poster){
            auto* queue=MediaPreviewQueue::instance().data();
            released=queue->active->source().isEmpty() && !queue->active->videoSink()
                && MediaPreviewQueue::activeDecoders()==0;
            delivered=duration>0;image=std::move(poster);
        });
        QTRY_VERIFY_WITH_TIMEOUT(delivered,15000);QVERIFY(released);QVERIFY(!image.isNull());
        QVERIFY(image.width()<=320 && image.height()<=180);
    }
    void compactOpenKeepsPendingPoster(){
        ServerApi api;VideoAttachment card(api,"/test","video.mp4",true);
        card.started=true;card.files=std::make_shared<QTemporaryDir>();
        int enlarged=0;card.enlarge=[&]{++enlarged;};
        MediaPreviewQueue::request(&card,videoPath,{240,120},[&](qint64 duration,QImage poster){
            card.showPoster(duration,std::move(poster));
        });
        card.open();QCOMPARE(enlarged,1);QVERIFY(!card.userPlayback);
        QTRY_VERIFY_WITH_TIMEOUT(card.property("posterReady").toBool(),15000);
        QVERIFY(!card.frame.isNull());QVERIFY(card.seek->maximum()>0);
    }
    void userPlaybackCancelsParallelPreviewAndResumesVideo(){
        ServerApi api;VideoAttachment card(api,"/test","video.mp4",false);
        card.started=true;card.localFile=videoPath;
        card.frame=QImage(320,180,QImage::Format_RGB32);card.frame.fill(Qt::black);
        int latePosters=0;
        MediaPreviewQueue::request(&card,videoPath,{320,180},[&](qint64,QImage){++latePosters;});
        QPointer<QMediaPlayer> preview=MediaPreviewQueue::instance()->active;
        card.toggle();
        QCOMPARE(MediaPreviewQueue::activeDecoders(),0);QVERIFY(preview->source().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(card.player && card.player->position()>500,15000);
        QTRY_VERIFY(preview.isNull());QCOMPARE(latePosters,0);
        card.player->setPosition(4000);QTRY_VERIFY(card.player->position()>=4000);
        QPointer<AttachmentPlayback> first=card.player.get();card.pause();
        QVERIFY(first.isNull());QVERIFY(!card.player);
        const auto position=card.resumePosition;QVERIFY(position>=4000);
        QTest::qWait(250);QCOMPARE(card.resumePosition,position);
        card.toggle();
        QTRY_VERIFY_WITH_TIMEOUT(card.player && card.player->position()>position+150,2000);
        card.pause();QVERIFY(!card.player);QCOMPARE(latePosters,0);
    }
    void userPlaybackCancelsDurationProbeAndResumesAudio(){
        ServerApi api;AudioAttachment card(api,"audio.wav","/test",[]{});
        card.requested=true;card.localFile=audioPath;card.play->setEnabled(true);
        int lateDurations=0;
        MediaPreviewQueue::request(&card,audioPath,{},[&](qint64,QImage){++lateDurations;});
        QPointer<QMediaPlayer> preview=MediaPreviewQueue::instance()->active;
        card.play->click();QCOMPARE(MediaPreviewQueue::activeDecoders(),0);
        QTRY_VERIFY_WITH_TIMEOUT(card.player && card.player->position()>500,15000);
        QTRY_VERIFY(preview.isNull());QCOMPARE(lateDurations,0);
        card.player->setPosition(4000);QTRY_VERIFY(card.player->position()>=4000);
        QPointer<AttachmentPlayback> first=card.player.get();card.play->click();
        QVERIFY(first.isNull());QVERIFY(!card.player);
        const auto position=card.resumePosition;QVERIFY(position>=4000);
        QTest::qWait(250);QCOMPARE(card.resumePosition,position);
        card.play->click();
        QTRY_VERIFY_WITH_TIMEOUT(card.player && card.player->position()>position+150,2000);
        card.play->click();QVERIFY(!card.player);QCOMPARE(lateDurations,0);
    }
};
QTEST_MAIN(NativeDesktopTests)
#include "mac_media_lifecycle_tests.moc"
