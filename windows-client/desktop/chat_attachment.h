#pragma once
#include <QString>
#include <QSize>

namespace ChatAttachment {
inline QSize previewBounds(int width,int viewportHeight,bool besideCall,bool compact){
    const auto limits=besideCall
        ? QSize(1280,qBound(160,viewportHeight-104,800))
        : QSize(480,280);
    const int tileWidth=compact?qMax(1,(width-8)/2):width;
    return QSize(qBound(1,tileWidth,compact?limits.width()/2:limits.width()),
                 compact?(besideCall?limits.height()/2:120):limits.height());
}
inline bool isImage(const QString& ext){
    return ext=="jpg" || ext=="jpeg" || ext=="png" || ext=="gif" || ext=="webp" || ext=="avif";
}
inline bool isVideo(const QString& ext){
    return ext=="mp4" || ext=="webm" || ext=="ogv";
}
}
