#include "background.h"
#include <QCoreApplication>
#include <QImage>
#include <QElapsedTimer>
#include <iostream>

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    if(argc<2 || argc>3){std::cerr<<"Usage: background_smoke original-image.png [result.png]\n";return 2;}
    const QImage original=QImage(QString::fromLocal8Bit(argv[1])).scaledToWidth(512).convertToFormat(QImage::Format_RGBA8888);
    if(original.isNull())return 3;
    try{
        QImage expected;QElapsedTimer timer;timer.start();
        for(int cycle=0;cycle<5;++cycle){
            BackgroundBlur effect;
            QImage result;
            for(int frame=0;frame<10;++frame)result=effect.apply(original,12);
            if(cycle==0){expected=result;if(argc==3&&!result.save(QString::fromLocal8Bit(argv[2])))return 6;}
            else if(result!=expected)return 7;
            if(result.size()!=original.size() || result.format()!=QImage::Format_RGBA8888)return 4;
            int changed=0;
            for(int y=0;y<original.height();++y)for(int x=0;x<original.width();++x)
                changed+=result.pixel(x,y)!=original.pixel(x,y);
            if(!changed)return 5;
            std::cout<<"cycle="<<cycle+1<<" changed_pixels="<<changed<<'\n';
        }
        std::cout<<"elapsed_ms="<<timer.elapsed()<<" frames=50\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
    std::cout<<"MediaPipe original-model blur: five create/apply/destroy cycles passed\n";
}
