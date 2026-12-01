#include "mac_capture.h"
#import <AppKit/AppKit.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <memory>
#include <QPointer>

namespace {
NSDictionary* windowInfo(quintptr window){
    NSArray* list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow,CGWindowID(window)));
    return list.firstObject;
}
QImage copyImage(CGImageRef source){
    if(!source)return {};
    QImage result(int(CGImageGetWidth(source)),int(CGImageGetHeight(source)),QImage::Format_RGBA8888_Premultiplied);
    if(result.isNull())return {};
    CGColorSpaceRef colors=CGColorSpaceCreateDeviceRGB();
    CGContextRef context=CGBitmapContextCreate(result.bits(),result.width(),result.height(),8,result.bytesPerLine(),colors,
        CGBitmapInfo(kCGImageAlphaPremultipliedLast)|kCGBitmapByteOrder32Big);
    CGColorSpaceRelease(colors);
    if(!context)return {};
    CGContextDrawImage(context,CGRectMake(0,0,result.width(),result.height()),source);
    CGContextRelease(context);return result;
}
}
uint32_t macWindowProcess(quintptr window){
    @autoreleasepool {return [windowInfo(window)[(__bridge NSString*)kCGWindowOwnerPID] unsignedIntValue];}
}
QString macWindowProgram(quintptr window){
    @autoreleasepool {
        auto pid=macWindowProcess(window);
        if(!pid || pid==uint32_t(NSProcessInfo.processInfo.processIdentifier))return {};
        auto* app=[NSRunningApplication runningApplicationWithProcessIdentifier:pid];
        return QString::fromUtf8(app.bundleURL.path.UTF8String);
    }
}
bool macScreenCaptureAllowed(){return CGPreflightScreenCaptureAccess();}
bool macRequestScreenCapture(){
    if(macScreenCaptureAllowed())return true;
    CGRequestScreenCaptureAccess();
    // A grant can require a full application restart. The request's return value
    // is not proof that this process can start a capture session now.
    return macScreenCaptureAllowed();
}
bool macOpenScreenCaptureSettings(){
    @autoreleasepool {
        return [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:
            @"x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"]];
    }
}
void macCaptureThumbnailAsync(quintptr window,const QRect& monitor,QObject* context,std::function<void(QImage)> callback){
    const QPointer<QObject> guard(context);
    auto deliver=[guard,callback=std::move(callback)](QImage image){
        dispatch_async(dispatch_get_main_queue(),^{
            if(guard)callback(image);
        });
    };
    if(!CGPreflightScreenCaptureAccess()){deliver({});return;}
    [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:NO
      completionHandler:^(SCShareableContent* content,NSError* error){
        if(error || !content){deliver({});return;}
        SCContentFilter* filter=nil;
        CGSize size={};
        if(window){
            for(SCWindow* candidate in content.windows)if(candidate.windowID==window){
                filter=[[SCContentFilter alloc] initWithDesktopIndependentWindow:candidate];
                size=candidate.frame.size;break;
            }
        }else{
            NSMutableArray<SCRunningApplication*>* excluded=[NSMutableArray new];
            for(SCRunningApplication* app in content.applications)
                if(app.processID==NSProcessInfo.processInfo.processIdentifier)[excluded addObject:app];
            for(SCDisplay* display in content.displays){
                const CGRect frame=display.frame;
                if(qRound(frame.origin.x)==monitor.x() && qRound(frame.origin.y)==monitor.y()){
                    filter=[[SCContentFilter alloc] initWithDisplay:display excludingApplications:excluded exceptingWindows:@[]];
                    size=frame.size;break;
                }
            }
        }
        if(!filter || size.width<=0 || size.height<=0){deliver({});return;}
        const QSize scaled=QSize(qRound(size.width),qRound(size.height)).scaled(320,180,Qt::KeepAspectRatio);
        SCStreamConfiguration* config=[SCStreamConfiguration new];
        config.width=scaled.width();config.height=scaled.height();config.showsCursor=NO;
        [SCScreenshotManager captureImageWithFilter:filter configuration:config completionHandler:^(CGImageRef image,NSError*){
            deliver(copyImage(image));
        }];
    }];
}
