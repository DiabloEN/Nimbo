#pragma once
#include <QCoreApplication>
#include <QMediaPlayer>
#include <QVideoSink>
#include <QVideoFrame>
#include <private/qvideoframeconverter_p.h>
#include <QImage>
#include <QPointer>
#include <QQueue>
#include <QTimer>
#include <functional>
#include "mac_memory.h"

class MediaPreviewQueue final : public QObject {
    friend class NativeDesktopTests;
public:
    using Result=std::function<void(qint64,QImage)>;
    static void request(QObject* card,QString path,QSize bounds,Result result){
        if(!card)return;
        auto& queue=instance();
        if(!queue)queue=new MediaPreviewQueue(qApp);
        queue->cancelOwner(card);
        Job job{card,std::move(path),bounds,std::move(result),{}};
        job.ownerGone=connect(card,&QObject::destroyed,queue,[queue,card]{
            if(queue)queue->cancelOwner(card);
        });
        queue->jobs.enqueue(std::move(job));
        queue->startNext();
    }
    static void cancel(QObject* card){
        if(auto* queue=instance().data())queue->cancelOwner(card);
    }
    static int activeDecoders(){
        auto* queue=instance().data();
        return queue && queue->active && !queue->active->source().isEmpty()?1:0;
    }
    static int queuedJobs(){
        auto* queue=instance().data();return queue?queue->jobs.size():0;
    }
private:
    using QObject::QObject;
    struct Job {
        QPointer<QObject> card;
        QString path;
        QSize bounds;
        Result result;
        QMetaObject::Connection ownerGone;
    };
    static QPointer<MediaPreviewQueue>& instance(){
        static QPointer<MediaPreviewQueue> queue;return queue;
    }
    QQueue<Job> jobs;
    QMediaPlayer* active=nullptr;
    QPointer<QObject> activeCard;
    void cancelOwner(QObject* card){
        jobs.removeIf([card](const Job& job){
            if(job.card && job.card!=card)return false;
            disconnect(job.ownerGone);return true;
        });
        if(jobs.isEmpty())jobs.squeeze();
        if(active && activeCard==card){
            active->setProperty("cancelled",true);
            releaseDecoder(active);
        }
    }
    void releaseDecoder(QMediaPlayer* player){
        if(player->property("releasing").toBool())return;
        player->setProperty("releasing",true);
        disconnect(player,nullptr,player,nullptr);
        auto* sink=player->videoSink();
        if(sink)disconnect(sink,nullptr,player,nullptr);
        player->stop();
        player->setVideoSink(nullptr);
        player->setSource({});
        if(sink)sink->setVideoFrame({});
        player->deleteLater();
        MacMemory::scheduleRelease();
    }
    void startNext(){
        if(active)return;
        while(!jobs.isEmpty() && !jobs.head().card){
            disconnect(jobs.head().ownerGone);jobs.dequeue();
        }
        if(jobs.isEmpty()){jobs.squeeze();return;}
        auto job=jobs.dequeue();disconnect(job.ownerGone);
        auto* player=new QMediaPlayer(this);
        player->setObjectName("mediaPreviewDecoder");
        active=player;activeCard=job.card;
        auto finish=[this,job,player](QImage image={}){
            if(active!=player || player->property("finished").toBool() || player->property("releasing").toBool())return;
            player->setProperty("finished",true);
            const auto duration=player->duration();
            // Return from the native frame/status callback before stopping it.
            QTimer::singleShot(0,player,[this,job,player,duration,image=std::move(image)]() mutable {
                if(active!=player || player->property("cancelled").toBool())return;
                releaseDecoder(player);
                if(job.card)job.result(duration,std::move(image));
            });
        };
        connect(player,&QObject::destroyed,this,[this,player]{
            if(active==player){active=nullptr;activeCard.clear();}
            QTimer::singleShot(0,this,[this]{startNext();});
        });
        connect(job.card,&QObject::destroyed,player,[this,player]{
            player->setProperty("cancelled",true);releaseDecoder(player);
        });
        if(!job.bounds.isEmpty()){
            auto* sink=new QVideoSink(player);
            player->setVideoSink(sink);
            connect(sink,&QVideoSink::videoFrameChanged,player,[finish,bounds=job.bounds](const QVideoFrame& frame){
                if(!frame.isValid())return;
                auto image=qImageFromVideoFrame(frame,true);
                if(!image.isNull())finish(image.scaled(bounds,Qt::KeepAspectRatio,Qt::SmoothTransformation));
            });
        }
        connect(player,&QMediaPlayer::mediaStatusChanged,player,[player,finish,video=!job.bounds.isEmpty()](auto status){
            if(status==QMediaPlayer::LoadedMedia){if(video)player->play();else finish();}
            if(status==QMediaPlayer::InvalidMedia || status==QMediaPlayer::EndOfMedia)finish();
        });
        QTimer::singleShot(8000,player,[finish]{finish();});
        player->setSource(QUrl::fromLocalFile(job.path));
    }
};
