#pragma once
#include <QImage>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace BackgroundFilter {
// Three separable box convolutions approximate a Gaussian without the coarse
// grid produced by reducing a frame to width/radius and enlarging it again.
using Pixel = std::array<uint16_t,4>;
inline void box(const std::vector<Pixel>& source,std::vector<Pixel>& target,int w,int h,int radius,bool horizontal){
    if(!radius){target=source;return;}
    const int lines=horizontal?h:w,length=horizontal?w:h,step=horizontal?1:w;
    const uint32_t divisor=uint32_t(radius*2+1);
    for(int line=0;line<lines;++line){
        const int base=horizontal?line*w:line;
        std::array<uint32_t,4> sum{};
        for(int p=-radius;p<=radius;++p){
            const auto& value=source[size_t(base+std::clamp(p,0,length-1)*step)];
            for(int c=0;c<4;++c)sum[c]+=value[c];
        }
        for(int p=0;p<length;++p){
            auto& out=target[size_t(base+p*step)];
            for(int c=0;c<4;++c)out[c]=uint16_t((sum[c]+divisor/2)/divisor);
            const auto& remove=source[size_t(base+std::max(0,p-radius)*step)];
            const auto& add=source[size_t(base+std::min(length-1,p+radius+1)*step)];
            for(int c=0;c<4;++c)sum[c]=sum[c]-remove[c]+add[c];
        }
    }
}
inline std::array<int,3> radii(double sigma){
    int lower=int(std::floor(std::sqrt(4*sigma*sigma+1)));
    if(!(lower&1))--lower;
    lower=std::max(1,lower);
    const int count=std::clamp(int(std::lround((12*sigma*sigma-3*lower*lower-12*lower-9)/(-4.0*lower-4))),0,3);
    std::array<int,3> result{};
    for(int i=0;i<3;++i)result[i]=(lower+(i<count?0:2)-1)/2;
    return result;
}
inline QImage compose(const QImage& image,const QImage& confidence,int radius){
    if(image.isNull() || confidence.isNull())return image;
    auto original=image.convertToFormat(QImage::Format_RGBA8888);
    auto mask=confidence.scaled(original.size(),Qt::IgnoreAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
    radius=std::clamp(radius,1,60);
    // Bound scratch memory for strong effects; retain at least three pixels per
    // Gaussian sigma so interpolation cannot become the blur itself.
    const double reduction=std::max(1.0,std::min(double(std::max(original.width(),original.height()))/640.0,double(radius)/3.0));
    const QSize size(std::max(1,int(std::lround(original.width()/reduction))),std::max(1,int(std::lround(original.height()/reduction))));
    const auto source=original.scaled(size,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    const auto weights=mask.scaled(size,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    const int w=size.width(),h=size.height();
    std::vector<Pixel> pixels(size_t(w)*h),scratch(pixels.size());
    for(int y=0;y<h;++y){
        const auto* rgb=source.constScanLine(y);const auto* alpha=weights.constScanLine(y);
        for(int x=0;x<w;++x){
            const unsigned background=255-alpha[x];
            auto& p=pixels[size_t(y)*w+x];
            for(int c=0;c<3;++c)p[c]=uint16_t(rgb[x*4+c]*background);
            p[3]=uint16_t(255*background);
        }
    }
    for(int r:radii(radius/reduction)){
        box(pixels,scratch,w,h,r,true);
        box(scratch,pixels,w,h,r,false);
    }
    QImage background(size,QImage::Format_RGBA8888);
    for(int y=0;y<h;++y){
        auto* dst=background.scanLine(y);const auto* fallback=source.constScanLine(y);
        for(int x=0;x<w;++x){
            const auto& p=pixels[size_t(y)*w+x];
            // Normalized convolution excludes foreground colour from the blur:
            // an opaque face cannot produce a skin-coloured halo in the room.
            for(int c=0;c<3;++c)dst[x*4+c]=p[3]?uchar(std::min(255u,(unsigned(p[c])*255+p[3]/2)/p[3])):fallback[x*4+c];
            dst[x*4+3]=255;
        }
    }
    background=background.scaled(original.size(),Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    for(int y=0;y<original.height();++y){
        auto* dst=original.scanLine(y);const auto* bg=background.constScanLine(y);const auto* alpha=mask.constScanLine(y);
        for(int x=0;x<original.width();++x){
            const unsigned foreground=alpha[x];
            for(int c=0;c<3;++c)dst[x*4+c]=uchar((unsigned(dst[x*4+c])*foreground+unsigned(bg[x*4+c])*(255-foreground)+127)/255);
        }
    }
    return original;
}
}
