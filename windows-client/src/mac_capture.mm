#include "mac_capture.h"
#include "mac_capture_image.h"
#include "mac_share_sources.h"
#include "mac_thumbnail_queue.h"
#import <AppKit/AppKit.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include <QCoreApplication>
#include <QDebug>
#include <QPointer>
#include <QScreen>
#include <string>

namespace {
NSDictionary* windowInfo(quintptr window){
    NSArray* list=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow,CGWindowID(window)));
    return list.firstObject;
}

MacShareSources::ActivationPolicy activationPolicy(NSRunningApplication* app) {
    using Policy = MacShareSources::ActivationPolicy;
    if (!app) return Policy::Unknown;
    switch (app.activationPolicy) {
    case NSApplicationActivationPolicyRegular: return Policy::Regular;
    case NSApplicationActivationPolicyAccessory: return Policy::Accessory;
    case NSApplicationActivationPolicyProhibited: return Policy::Prohibited;
    }
    return Policy::Unknown;
}

MacShareSources::DisplayRect displayRect(const QRect& rect) {
    return {rect.x(), rect.y(), rect.width(), rect.height()};
}

void reportCaptureError(NSError* error) {
    if (error && qEnvironmentVariableIsSet("NIMBO_QA_SCREEN_CAPTURE_DIAGNOSTICS")) {
        qWarning() << "ScreenCaptureKit" << QString::fromNSString(error.domain) << error.code;
    }
}

void captureThumbnail(MacThumbnailQueue::Source source, MacThumbnailQueue::Completion completion) {
    auto deliver = [completion = std::move(completion)](QImage image) {
        dispatch_async(dispatch_get_main_queue(), ^{ completion(image); });
    };
    if ((bool(source.window) == bool(source.displayId)) || source.pixels.isEmpty()
        || !CGPreflightScreenCaptureAccess()) {
        deliver({});
        return;
    }
    [SCShareableContent getShareableContentExcludingDesktopWindows:YES onScreenWindowsOnly:NO
      completionHandler:^(SCShareableContent* content, NSError* error) {
        @autoreleasepool {
            if (error || !content) {
                reportCaptureError(error);
                deliver({});
                return;
            }
            SCContentFilter* filter = nil;
            CGSize size = {};
            if (source.window) {
                for (SCWindow* window in content.windows) {
                    if (window.windowID != source.window) continue;
                    filter = [[SCContentFilter alloc] initWithDesktopIndependentWindow:window];
                    size = window.frame.size;
                    break;
                }
            } else {
                const pid_t ownPid = NSProcessInfo.processInfo.processIdentifier;
                NSMutableArray<SCRunningApplication*>* excluded = [NSMutableArray new];
                for (SCRunningApplication* app in content.applications) {
                    if (app.processID == ownPid) [excluded addObject:app];
                }
                for (SCDisplay* display in content.displays) {
                    if (display.displayID != source.displayId) continue;
                    filter = [[SCContentFilter alloc] initWithDisplay:display
                        excludingApplications:excluded exceptingWindows:@[]];
                    size = display.frame.size;
                    break;
                }
            }
            const QSize pixels = MacCaptureImage::thumbnailSize(size.width, size.height, source.pixels);
            if (!filter || pixels.isEmpty()) {
                deliver({});
                return;
            }
            SCStreamConfiguration* config = [SCStreamConfiguration new];
            config.width = pixels.width();
            config.height = pixels.height();
            config.showsCursor = NO;
            [SCScreenshotManager captureImageWithFilter:filter configuration:config
              completionHandler:^(CGImageRef image, NSError* error) {
                @autoreleasepool {
                    reportCaptureError(error);
                    deliver(error ? QImage{} : MacCaptureImage::copy(image, pixels));
                }
            }];
        }
    }];
}

QPointer<MacThumbnailQueue>& thumbnailQueue() {
    static QPointer<MacThumbnailQueue> queue;
    return queue;
}
} // namespace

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

QList<MacWindowSource> macCaptureWindows() {
    @autoreleasepool {
        QList<MacWindowSource> result;
        NSArray<NSDictionary*>* windows = CFBridgingRelease(
            CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID));
        const pid_t ownPid = NSProcessInfo.processInfo.processIdentifier;
        for (NSDictionary* window in windows) {
            const auto pid = [window[(__bridge NSString*)kCGWindowOwnerPID] intValue];
            NSNumber* layer = window[(__bridge NSString*)kCGWindowLayer];
            if (pid <= 0 || pid == ownPid || !layer || layer.intValue != 0) continue;
            CGRect bounds = {};
            NSDictionary* geometry = window[(__bridge NSString*)kCGWindowBounds];
            if (!geometry || !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)geometry, &bounds)) continue;
            auto* app = [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
            const std::string bundleId = app.bundleIdentifier.UTF8String ?: "";
            MacShareSources::WindowFacts facts;
            facts.windowId = [window[(__bridge NSString*)kCGWindowNumber] unsignedIntValue];
            facts.ownerPid = pid;
            facts.layer = layer.intValue;
            facts.width = bounds.size.width;
            facts.height = bounds.size.height;
            facts.activationPolicy = activationPolicy(app);
            facts.bundleId = bundleId;
            if (!MacShareSources::isApplicationWindow(facts, ownPid)) continue;
            QString title = QString::fromNSString(window[(__bridge NSString*)kCGWindowName]).trimmed();
            if (title.isEmpty()) title = QString::fromNSString(app.localizedName).trimmed();
            if (title.isEmpty()) {
                title = QString::fromNSString(window[(__bridge NSString*)kCGWindowOwnerName]).trimmed();
            }
            result.append({facts.windowId, title, QString::fromNSString(app.bundleURL.path), uint32_t(pid)});
        }
        return result;
    }
}

uint32_t macDisplayForScreen(QScreen* screen) {
    if (!screen) return 0;
    @autoreleasepool {
        // Qt Cocoa uses the primary display height to flip AppKit frames into
        // Qt's global, logical top-left coordinates.
        const double primaryHeight = CGDisplayBounds(CGMainDisplayID()).size.height;
        std::vector<MacShareSources::DisplayFacts> displays;
        for (NSScreen* native in NSScreen.screens) {
            const auto id = [native.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
            if (!id || CGDisplayMirrorsDisplay(id)) continue;
            const QRectF frame = QRectF::fromCGRect(native.frame);
            const QRect geometry = QRectF(frame.x(), primaryHeight - frame.bottom(),
                                         frame.width(), frame.height()).toRect();
            displays.push_back({id, displayRect(geometry)});
        }
        return MacShareSources::uniqueDisplayId(displayRect(screen->geometry()), displays);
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
void macCaptureThumbnailAsync(quintptr window, uint32_t displayId, QSize pixels,
                              QObject* context, std::function<void(QImage)> callback) {
    auto& queue = thumbnailQueue();
    if (!queue && qApp) queue = new MacThumbnailQueue(captureThumbnail, qApp);
    if (queue) queue->submit({window, displayId, pixels}, context, std::move(callback));
}

void macCancelCaptureThumbnails(QObject* context) {
    if (auto& queue = thumbnailQueue()) queue->cancel(context);
}
