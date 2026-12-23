#pragma once

#include <QSize>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace CallGallery {
inline constexpr int gutter=8;
struct Fit {
    int columns=1;
    int rows=0;
    int gap=0;
    QSize tile{0,0};
    int extraWidth=0;
    int extraHeight=0;
    QSize tileAt(int index) const {
        return tile+QSize(int(index%columns<extraWidth),int(index/columns<extraHeight));
    }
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

// Preserve the fitted grid, but extend participant backgrounds to the complete
// lane. The painted avatar and video retain their own aspect ratio. Distribute
// the last whole pixels between rows/columns so the outside gutters stay exact.
inline Fit fillParticipants(QSize area,int count) {
    auto layout=fit(area,count);
    if(layout.rows<=0)return layout;
    // Keep the ordinary grid's spacing identical to the outside gutter.
    // Only a stage too small for one pixel per tile can reduce this spacing.
    const int maxColumnGap=layout.columns>1?(area.width()-layout.columns)/(layout.columns-1):gutter;
    const int maxRowGap=layout.rows>1?(area.height()-layout.rows)/(layout.rows-1):gutter;
    layout.gap=qBound(0,qMin(maxColumnGap,maxRowGap),gutter);
    const int width=area.width()-(layout.columns-1)*layout.gap;
    const int height=area.height()-(layout.rows-1)*layout.gap;
    if(width<layout.columns||height<layout.rows)return layout;
    layout.tile={width/layout.columns,height/layout.rows};
    layout.extraWidth=width%layout.columns;
    layout.extraHeight=height%layout.rows;
    return layout;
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
