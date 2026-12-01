#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>
#include <QWidget>
#include <functional>
#include <QByteArray>
#include <QJsonObject>

// Read-only metadata; never changes Control Center effects or captures frames.
QJsonObject macMemoryCameraEffects(const QByteArray& qtDeviceId)
{
    @autoreleasepool {
        NSString* identifier = [[NSString alloc] initWithBytes:qtDeviceId.constData()
            length:qtDeviceId.size() encoding:NSUTF8StringEncoding];
        AVCaptureDevice* device = [AVCaptureDevice deviceWithUniqueID:identifier];
        return {{"deviceFound", device != nil},
            {"portraitEnabled", bool([AVCaptureDevice isPortraitEffectEnabled])},
            {"portraitActive", device ? bool(device.portraitEffectActive) : false}};
    }
}

bool macMemoryPauseOnline(QWidget* widget)
{
    NSView* root = (__bridge NSView*)reinterpret_cast<void*>(widget->window()->winId());
    NSMutableArray<NSView*>* queue = [NSMutableArray arrayWithObject:root];
    while (queue.count) {
        NSView* view = queue.lastObject;
        [queue removeLastObject];
        if ([view isKindOfClass:WKWebView.class]) {
            [(WKWebView*)view evaluateJavaScript:
                @"(()=>{"
                @"const fixture=document.getElementById('fixture');"
                @"if(fixture){fixture.pause();return;}"
                @"document.getElementById('player').contentWindow.postMessage("
                @"JSON.stringify({event:'command',func:'pauseVideo',args:[]}),"
                @"'https://www.youtube-nocookie.com')})()"
                completionHandler:nil];
            return true;
        }
        [queue addObjectsFromArray:view.subviews];
    }
    return false;
}

void macMemoryWithAutoreleasePool(const std::function<void()>& action)
{
    @autoreleasepool {
        action();
    }
}
