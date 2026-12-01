#include "background_filter.h"
#include "background_mask.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <iostream>
#include <cstdlib>
#define REQUIRE(x) do{if(!(x)){std::cerr<<"Failed: " #x <<" at "<<__LINE__<<'\n';return 1;}}while(false)
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    QImage image(96,64,QImage::Format_RGBA8888),mask(image.size(),QImage::Format_Grayscale8);
    mask.fill(0);image.fill(QColor(31,83,137));
    for(int radius:{1,12,60})REQUIRE(BackgroundFilter::compose(image,mask,radius)==image);
    // A one-pixel shift of an impulse must translate the blur, not change its
    // shape with its position in the old downsample grid.
    image.fill(Qt::black);image.setPixelColor(40,30,Qt::white);
    auto first=BackgroundFilter::compose(image,mask,6);
    image.fill(Qt::black);image.setPixelColor(41,30,Qt::white);
    auto second=BackgroundFilter::compose(image,mask,6);
    for(int y=10;y<50;++y)for(int x=20;x<70;++x)REQUIRE(first.pixel(x,y)==second.pixel(x+1,y));
    // Foreground colour must neither be blurred nor leak into background.
    image.fill(QColor(0,0,180));
    for(int y=16;y<48;++y)for(int x=24;x<72;++x){image.setPixelColor(x,y,QColor(255,0,0));mask.scanLine(y)[x]=255;}
    auto result=BackgroundFilter::compose(image,mask,12);
    REQUIRE(image.pixelColor(32,32)==QColor(255,0,0));
    for(int y=0;y<64;++y)for(int x=0;x<96;++x){
        if(mask.constScanLine(y)[x])REQUIRE(result.pixel(x,y)==image.pixel(x,y));
        else{auto c=result.pixelColor(x,y);REQUIRE(c.red()==0);REQUIRE(std::abs(c.blue()-180)<=1);}
    }
    // A checkerboard background must lose its high-frequency blocks.
    mask.fill(0);for(int y=0;y<64;++y)for(int x=0;x<96;++x)image.setPixelColor(x,y,((x/2+y/2)&1)?Qt::white:Qt::black);
    result=BackgroundFilter::compose(image,mask,12);
    for(int y=24;y<40;++y)for(int x=32;x<64;++x)REQUIRE(std::abs(result.pixelColor(x,y).red()-128)<=2);
    // A stationary textured scene with unstable headphone-edge confidence.
    // Compare visible frame-to-frame changes at maximum blur, not just alpha.
    BackgroundFilter::TemporalMask temporal;
    QImage previousRaw, previousStable;
    double rawVariation=0,stableVariation=0;
    for(int frame=0;frame<60;++frame){
        mask.fill(0);
        for(int y=12;y<52;++y)for(int x=28;x<68;++x)mask.scanLine(y)[x]=255;
        for(int y=24;y<42;++y)for(int x=23;x<28;++x)mask.scanLine(y)[x]=(frame&1)?190:70;
        auto stableMask=temporal.apply(mask,image);
        auto raw=BackgroundFilter::compose(image,mask,60);
        auto stable=BackgroundFilter::compose(image,stableMask,60);
        if(frame>10){
            for(int y=20;y<46;++y)for(int x=20;x<32;++x){
                rawVariation+=std::abs(raw.pixelColor(x,y).red()-previousRaw.pixelColor(x,y).red());
                stableVariation+=std::abs(stable.pixelColor(x,y).red()-previousStable.pixelColor(x,y).red());
            }
        }
        previousRaw=raw;previousStable=stable;
    }
    REQUIRE(rawVariation>0);
    REQUIRE(stableVariation<rawVariation*.3);
    // Moving foreground: newly covered and revealed pixels must update on the
    // first frame, even after a long stable history (no delayed mask trail).
    BackgroundFilter::TemporalMask moving;
    for(int frame=0;frame<16;++frame){
        image.fill(QColor(160,180,200));mask.fill(0);
        const int offset=frame<8?24:48;
        for(int y=16;y<48;++y)for(int x=offset;x<offset+16;++x){
            image.setPixelColor(x,y,Qt::black);mask.scanLine(y)[x]=255;
        }
        REQUIRE(moving.apply(mask,image)==mask);
    }
    QImage low(256,144,QImage::Format_Grayscale8);low.fill(127);
    QImage camera(1280,720,QImage::Format_RGBA8888);camera.fill(QColor(80,90,100));
    QElapsedTimer temporalTimer;temporalTimer.start();
    for(int frame=0;frame<300;++frame){
        low.scanLine(72)[128]=uchar((frame&1)?110:150);
        moving.apply(low,camera);
        REQUIRE(moving.retainedBytes()==256*144*5);
    }
    const double temporalMs=temporalTimer.nsecsElapsed()/300000000.0;
    const auto inferenceFrame=camera.scaled(low.size());
    temporalTimer.restart();
    for(int frame=0;frame<300;++frame)moving.apply(low,inferenceFrame);
    const double inferenceMs=temporalTimer.nsecsElapsed()/300000000.0;
    QImage resized(128,72,QImage::Format_Grayscale8);resized.fill(222);
    REQUIRE(moving.apply(resized,camera)==resized);
    REQUIRE(moving.retainedBytes()==128*72*5);
    REQUIRE(moving.apply({},{}).isNull());REQUIRE(moving.retainedBytes()==0);
    std::cout<<"Temporal mask: max-blur flicker ratio="<<stableVariation/rawVariation
             <<"; movement immediate; retained720p_bytes="<<256*144*5
             <<"; mean_with_downscale_ms="<<temporalMs<<"; production_mean_ms="<<inferenceMs<<'\n';
    QImage large(1280,720,QImage::Format_RGBA8888),largeMask(large.size(),QImage::Format_Grayscale8);large.fill(Qt::blue);largeMask.fill(0);
    QElapsedTimer timer;timer.start();
    for(int i=0;i<10;++i)result=BackgroundFilter::compose(large,largeMask,12);
    std::cout<<"Background filter: invariance, smooth convolution, unchanged foreground, no foreground halo passed; mean720p_ms="<<timer.elapsed()/10.0<<'\n';
}
