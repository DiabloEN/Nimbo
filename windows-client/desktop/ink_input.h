#pragma once
#include "screen_ink.h"
#include <QMouseEvent>
#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <functional>

class InkInput : public QWidget {
public:
    explicit InkInput(QWidget* parent=nullptr):QWidget(parent){
        flush.setSingleShot(true);flush.setInterval(90);
        connect(&flush,&QTimer::timeout,this,[this]{publish(false);});
        handoffClock.start();
        handoffExpiry.setSingleShot(true);
        connect(&handoffExpiry,&QTimer::timeout,this,[this]{
            expireDrafts();scheduleExpiry();update();
        });
    }
    QString inkColor=ScreenInk::colors.first();
    bool drawing=false;
    std::function<void(QJsonObject)> submit;
    void finishStroke(){if(!points.isEmpty()){publish(true);rememberDraft();}reset();}
    void cancelStroke(){if(revision){publish(true);rememberDraft();}reset();}
    // The presenter burns ink into video. Keep the final local stroke until a
    // decoded frame actually contains it; a data ACK alone would arrive too soon.
    void observeInkFrame(const QImage& frame){
        expireDrafts();
        if(!frame.isNull())completed.removeIf([&](const PendingStroke& pending){
            return frameContainsStroke(frame,pending.stroke);
        });
        if(completed.isEmpty())completed.squeeze();
        scheduleExpiry();
    }
    void discardDrafts(){reset();completed.clear();completed.squeeze();handoffExpiry.stop();update();}
    void undoDraft(){if(!completed.isEmpty())completed.removeLast();if(completed.isEmpty())completed.squeeze();scheduleExpiry();update();}
    int pendingDrafts()const{return completed.size();}
protected:
    virtual QRect inkArea()const{return rect();}
    void paintDraft(QPainter& painter)const{
        for(const auto& pending:completed)ScreenInk::paint(painter,inkArea(),{pending.stroke});
        if(points.isEmpty())return;
        ScreenInk::paint(painter,inkArea(),{currentStroke()});
    }
    void mousePressEvent(QMouseEvent* e)override{
        if(!drawing || e->button()!=Qt::LeftButton || !inkArea().contains(e->position().toPoint()))return;
        cancelStroke();strokeId=QUuid::createUuid().toString(QUuid::WithoutBraces);
        append(e->position());e->accept();
    }
    void mouseMoveEvent(QMouseEvent* e)override{
        if(!points.isEmpty() && e->buttons().testFlag(Qt::LeftButton))append(e->position());
    }
    void mouseReleaseEvent(QMouseEvent* e)override{
        if(e->button()!=Qt::LeftButton || points.isEmpty())return;
        append(e->position());
        finishStroke();
    }
private:
    struct PendingStroke {ScreenInk::Stroke stroke;qint64 expires;};
    QList<PendingStroke> completed;
    QElapsedTimer handoffClock;
    QTimer flush,handoffExpiry;
    QString strokeId;
    ScreenInk::Stroke currentStroke()const{
        auto vertices=points;
        if(vertices.size()==1){const auto p=vertices.first();vertices.append({p.x()+(p.x()<.5?.0002:-.0002),p.y()});}
        return {{},strokeId,QColor(inkColor),ScreenInk::smoothPath(vertices)};
    }
    void rememberDraft(){
        if(points.isEmpty() || !submit)return;
        // Bound both allocation and lifetime if the presenter disconnects or
        // rejects a packet. Twelve paths are at most 12*350 normalized points.
        if(completed.size()==12)completed.removeFirst();
        completed.append({currentStroke(),handoffClock.elapsed()+10000});
        scheduleExpiry();
    }
    void expireDrafts(){
        const auto now=handoffClock.elapsed();
        completed.removeIf([now](const PendingStroke& p){return p.expires<=now;});
        if(completed.isEmpty())completed.squeeze();
    }
    void scheduleExpiry(){
        if(completed.isEmpty()){handoffExpiry.stop();return;}
        handoffExpiry.start(int(qMax<qint64>(1,completed.first().expires-handoffClock.elapsed())));
    }
    static bool frameContainsStroke(const QImage& frame,const ScreenInk::Stroke& stroke){
        if(stroke.path.isEmpty())return false;
        // H264 chroma subsampling softens a thin line. Check neighbourhoods of
        // the complete path, especially its final endpoint, rather than one
        // lucky matching pixel in an earlier, partially drawn frame.
        const int radius=qBound(1,int(std::ceil(qMax(2.,frame.height()/300.)*.5)),5);
        int matches=0;
        constexpr int samples=24;
        for(int i=0;i<samples;++i){
            const auto point=stroke.path.pointAtPercent(double(i)/(samples-1));
            const int x=qBound(0,qRound(point.x()*frame.width()),frame.width()-1);
            const int y=qBound(0,qRound(point.y()*frame.height()),frame.height()-1);
            bool found=false;
            for(int dy=-radius;dy<=radius&&!found;++dy)for(int dx=-radius;dx<=radius;++dx){
                const auto color=frame.pixelColor(qBound(0,x+dx,frame.width()-1),qBound(0,y+dy,frame.height()-1));
                if(qAbs(color.red()-stroke.color.red())<=48 && qAbs(color.green()-stroke.color.green())<=48 &&
                   qAbs(color.blue()-stroke.color.blue())<=48){found=true;break;}
            }
            if((i==0 || i==samples-1) && !found)return false;
            matches+=int(found);
        }
        return matches>=samples-2;
    }
    int revision=0;
    void reset(){
        flush.stop();revision=0;strokeId.clear();points.clear();points.squeeze();update();
    }
    void publish(bool complete){
        if(points.isEmpty() || !submit)return;
        QJsonArray pairs;
        for(auto p:points)pairs.append(QJsonArray{p.x(),p.y()});
        if(points.size()==1){
            const auto p=points.first();pairs.append(QJsonArray{p.x()+(p.x()<.5?.0002:-.0002),p.y()});
        }
        submit({{"type","stroke"},{"id",strokeId},{"revision",++revision},{"complete",complete},
                {"color",inkColor},{"points",pairs}});
    }
    QList<QPointF> points;
    void append(QPointF pos){
        const auto area=inkArea();if(area.isEmpty())return;
        auto coordinate=[](double x){return qRound(qBound(0.,x,1.)*10000)/10000.;};
        QPointF next(coordinate((pos.x()-area.x())/area.width()),coordinate((pos.y()-area.y())/area.height()));
        if(!points.isEmpty() && points.last()==next)return;
        if(points.size()>=350){
            for(int i=1;i<175;++i)points[i]=points[2*i];
            points.resize(175);
        }
        points.append(next);if(!flush.isActive())flush.start();update();
    }
};
