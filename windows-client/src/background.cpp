#include "background.h"
#include "background_filter.h"
#include "background_mask.h"
#include <QCoreApplication>
#include <QLibrary>
#include <QFile>
#include <QScopeGuard>
#include <cmath>
#include <stdexcept>
// Native MediaPipe Tasks C ABI verified against the pinned 0.10.32 distribution.
// Keep the engine and original selfie model unloaded while the effect is off.
namespace {
struct Base{const char* bytes;unsigned length;const char* path;int delegate;};
struct Options{Base base;int mode;const char* locale;bool confidence,category;void* callback;};
struct Result{void** masks;unsigned count;void* category;unsigned hasCategory;float* scores;unsigned numScores;};
using Handle=void*;
}
struct BackgroundBlur::Engine {
#ifdef Q_OS_MACOS
    QLibrary lib{QCoreApplication::applicationDirPath()+"/../Frameworks/libmediapipe.dylib"};
#else
    QLibrary lib{QCoreApplication::applicationDirPath()+"/libmediapipe.dll"};
#endif
    Handle segmenter=nullptr;QByteArray model;BackgroundFilter::TemporalMask temporal;
    template<typename T>T symbol(const char* name){auto p=lib.resolve(name);if(!p)throw std::runtime_error("MediaPipe runtime unavailable");return reinterpret_cast<T>(p);}
    void (*freeError)(char*)=symbol<decltype(freeError)>("MpErrorFree");
    int (*create)(Options*,Handle*,char**)=symbol<decltype(create)>("MpImageSegmenterCreate");
    int (*image)(int,int,int,const uchar*,int,Handle*,char**)=symbol<decltype(image)>("MpImageCreateFromUint8Data");
    int (*segment)(Handle,Handle,void*,Result*,char**)=symbol<decltype(segment)>("MpImageSegmenterSegmentImage");
    int (*data)(Handle,const float**,char**)=symbol<decltype(data)>("MpImageDataFloat32");
    int (*width)(Handle)=symbol<decltype(width)>("MpImageGetWidth");
    int (*height)(Handle)=symbol<decltype(height)>("MpImageGetHeight");
    int (*stride)(Handle)=symbol<decltype(stride)>("MpImageGetWidthStep");
    void (*release)(Handle)=symbol<decltype(release)>("MpImageFree");
    void (*releaseResult)(Result*)=symbol<decltype(releaseResult)>("MpImageSegmenterCloseResult");
    int (*close)(Handle,char**)=symbol<decltype(close)>("MpImageSegmenterClose");
    void check(int status,char*& error){if(error){freeError(error);error=nullptr;}if(status)throw std::runtime_error("MediaPipe inference failed");}
    Engine(){QFile f(QCoreApplication::applicationDirPath()+"/assets/selfie_segmenter.tflite");if(!f.open(QIODevice::ReadOnly))throw std::runtime_error("Missing model");model=f.readAll();Options o{{model.constData(),unsigned(model.size()),nullptr,0},1,"en",true,false,nullptr};char* err=nullptr;
        try{check(create(&o,&segmenter,&err),err);}
        catch(...){if(segmenter){char* closeError=nullptr;close(segmenter,&closeError);segmenter=nullptr;if(closeError)freeError(closeError);}throw;}
    }
    ~Engine(){
        if(segmenter){char* error=nullptr;close(segmenter,&error);if(error)freeError(error);}
        lib.unload();
    }
    QImage mask(const QImage& original){
        auto small=original.scaledToWidth(256,Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBA8888);
        Handle input=nullptr;char* err=nullptr;auto releaseInput=qScopeGuard([&]{if(input)release(input);});
        check(image(2,small.width(),small.height(),small.constBits(),int(small.sizeInBytes()),&input,&err),err);
        Result r{};auto cleanup=qScopeGuard([&]{releaseResult(&r);});
        int status=segment(segmenter,input,nullptr,&r,&err);check(status,err);
        if(!r.count)throw std::runtime_error("No mask");Handle m=r.masks[r.count-1];const float* ptr=nullptr;check(data(m,&ptr,&err),err);
        const int w=width(m),h=height(m),bytesPerRow=stride(m);
        if(!ptr || w<=0 || h<=0 || bytesPerRow<int64_t(w)*int(sizeof(float)) || bytesPerRow%int(sizeof(float)))throw std::runtime_error("Invalid mask layout");
        const int step=bytesPerRow/int(sizeof(float));QImage mask(w,h,QImage::Format_Grayscale8);
        if(mask.isNull())throw std::runtime_error("Mask allocation failed");
        for(int y=0;y<h;++y){auto dst=mask.scanLine(y);for(int x=0;x<w;++x){const float value=ptr[y*step+x];dst[x]=std::isfinite(value)?uchar(qBound(0,int(std::clamp(value,0.f,1.f)*255),255)):0;}}return temporal.apply(mask,small);
    }
};
BackgroundBlur::BackgroundBlur()=default;BackgroundBlur::~BackgroundBlur()=default;
QImage BackgroundBlur::apply(const QImage& image,int radius){
    if(image.isNull())return {};if(!engine)engine=std::make_unique<Engine>();
    auto rgba=image.convertToFormat(QImage::Format_RGBA8888);
    return BackgroundFilter::compose(rgba,engine->mask(rgba),radius);
}
