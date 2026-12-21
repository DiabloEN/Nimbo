#pragma once

#include <QSize>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace CallGallery {
struct Fit {
    int columns=1;
    int rows=0;
    int gap=0;
    QSize tile{0,0};
};

// Same maximum-width search and aspect-ratio limits as the web call gallery.
// Qt widget geometry uses whole logical pixels, so round down for the final row.
inline Fit fit(QSize area,int count,bool screens=false) {
    const int width=area.width(),height=area.height();
    if(width<=0 || height<=0 || count<=0)return {};
    const int normalGap=count>12 || width<450 || height<230?6:width<800?10:14;
    const auto gap=qFloor(qMin(double(normalGap),qMin(width,height)/qMax(1.,std::sqrt(count)*3.)));
    double best=0;
    int columns=1;
    for(int candidate=1;candidate<=count;++candidate){
        const int rows=(count+candidate-1)/candidate;
        const auto tile=qMin(double(width-(candidate-1)*gap)/candidate,
                             double(height-(rows-1)*gap)/rows*16./9.);
        if(tile>best){best=tile;columns=candidate;}
    }
    int tile=qMax(1,qFloor(best));
    if(screens && count==1)return {1,1,gap,area};
    const int minimum=qFloor(std::min({200.,double(width),double(height)*16./9.}));
    if(screens && minimum>tile){
        tile=minimum;
        columns=qBound(1,(width+gap)/(tile+gap),count);
        return {columns,(count+columns-1)/columns,gap,{tile,qMax(1,qFloor(tile*9./16.))}};
    }
    const int rows=(count+columns-1)/columns;
    return {columns,rows,gap,{tile,qMax(1,qMin(tile,(height-(rows-1)*gap)/rows))}};
}

struct Areas {
    QSize people;
    QSize screens;
    bool stacked=false;
    int gap=0;
};

inline Areas split(QSize stage,int screenCount) {
    if(!screenCount)return {stage,{0,0},false,0};
    const int width=stage.width(),height=stage.height();
    const bool stacked=width<700 || width<height*16./9.;
    const int gap=stacked?6:10;
    if(stacked){
        const int total=qMax(0,height-gap),screenHeight=total*3/4;
        return {{width,total-screenHeight},{width,screenHeight},true,gap};
    }
    const int total=qMax(0,width-gap),screenWidth=total*3/4;
    return {{total-screenWidth,height},{screenWidth,height},false,gap};
}
}
