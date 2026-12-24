#pragma once

#include "call_gallery.h"
#include <QScrollArea>
#include <QStyle>
#include <QResizeEvent>
#include <functional>

namespace CallGallery {
// Keep cards, focus, hover targets and the latest media frames mounted for the
// lifetime of the roster. A window resize only changes the lane and tile rects.
class Board final : public QWidget {
public:
    explicit Board(QWidget* parent,int screenCount):QWidget(parent){
        setObjectName("callGallery");
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        people.surface=new QWidget(this);
        people.surface->setObjectName("callPersonGallery");
        if(!screenCount)return;
        screens.surface=new QWidget(this);
        screens.surface->setObjectName("callScreenGallery");
        if(screenCount>1){
            scroll=new QScrollArea(this);
            scroll->setFrameShape(QFrame::NoFrame);
            scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            scroll->setWidget(screens.surface);
        }
    }
    struct Lane {
        QWidget* surface=nullptr;
        QList<QWidget*> cards;
        void append(QWidget* card){
            card->setParent(surface);
            cards.append(card);
            card->show();
        }
        void place(Fit fit) const{
            if(!fit.rows || cards.isEmpty())return;
            const int blockHeight=fit.rows*fit.tile.height()+fit.extraHeight+(fit.rows-1)*fit.gap;
            int y=qMax(0,(surface->height()-blockHeight)/2);
            for(int i=0;i<cards.size();){
                const int n=qMin(fit.columns,int(cards.size())-i);
                const int rowWidth=n*fit.tile.width()+qMin(n,fit.extraWidth)+(n-1)*fit.gap;
                const int rowHeight=fit.tileAt(i).height();
                int x=qMax(0,(surface->width()-rowWidth)/2);
                for(int col=0;col<n;++col,++i){
                    const auto tile=fit.tileAt(i);
                    auto* card=cards[i];
                    if(card->size()!=tile)card->setFixedSize(tile);
                    card->move(x,y);x+=tile.width()+fit.gap;
                }
                y+=rowHeight+fit.gap;
            }
        }
    };
    Lane people,screens;
    std::function<void()> viewersResized;
    void arrange(){
        const int count=screens.cards.size();
        const auto areas=split(size(),count);
        if(count){
            auto layout=fit(areas.screens,count,true);
            const auto extent=[&]{return layout.rows*layout.tile.height()+(layout.rows-1)*layout.gap;};
            const bool overflow=scroll && extent()>areas.screens.height();
            if(overflow){
                const auto bar=style()->pixelMetric(QStyle::PM_ScrollBarExtent);
                layout=fit(QSize(qMax(1,areas.screens.width()-bar),areas.screens.height()),count,true);
            }
            if(scroll){
                scroll->setGeometry(QRect(QPoint(),areas.screens));
                scroll->setVerticalScrollBarPolicy(overflow?Qt::ScrollBarAlwaysOn:Qt::ScrollBarAlwaysOff);
                screens.surface->resize(areas.screens.width()-(overflow?style()->pixelMetric(QStyle::PM_ScrollBarExtent):0),
                                        qMax(areas.screens.height(),extent()));
            }else screens.surface->setGeometry(QRect(QPoint(),areas.screens));
            screens.place(layout);
            if(viewersResized)viewersResized();
        }
        const QPoint origin=areas.stacked?QPoint(0,height()-areas.people.height()):QPoint(width()-areas.people.width(),0);
        people.surface->setGeometry(QRect(origin,areas.people));
        people.place(count?fit(areas.people,people.cards.size()):fillParticipants(areas.people,people.cards.size()));
    }
protected:
    void resizeEvent(QResizeEvent*) override {arrange();}
private:
    QScrollArea* scroll=nullptr;
};
}
