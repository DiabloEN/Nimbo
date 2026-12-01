#include "macos_ui.h"
#include <QApplication>
#include <QWidget>
#include <unistd.h>
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

namespace {
bool gameApplication(NSRunningApplication* app) {
    if (!app || app.processIdentifier == getpid()) return false;
    NSString* path = app.bundleURL.path.lowercaseString;
    if ([path containsString:@"launcher"] || [path containsString:@"editor"]) return false;
    NSBundle* bundle = app.bundleURL ? [NSBundle bundleWithURL:app.bundleURL] : nil;
    NSString* category = [bundle objectForInfoDictionaryKey:@"LSApplicationCategoryType"];
    return [category containsString:@"games"] || [path containsString:@"/steamapps/common/"] ||
           [path containsString:@"/gog games/"] || [path containsString:@"world of warcraft"];
}
QRect bounds(NSDictionary* item) {
    CGRect rect{};
    if (!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)item[(id)kCGWindowBounds], &rect)) return {};
    // CGWindow and Qt both use top-left logical display coordinates; do not scale Retina twice.
    return QRect(qRound(rect.origin.x), qRound(rect.origin.y), qRound(rect.size.width), qRound(rect.size.height));
}
}
namespace MacUi {
Foreground foreground() {
    @autoreleasepool {
        Foreground result;
        auto* front = NSWorkspace.sharedWorkspace.frontmostApplication;
        if (front.processIdentifier == getpid()) {
            if (auto* active=QApplication::activeWindow()) result.window=active->internalWinId();
            return result;
        }
        NSArray* windows=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly|kCGWindowListExcludeDesktopElements,kCGNullWindowID));
        for (NSDictionary* item in windows) {
            if ([item[(id)kCGWindowLayer] intValue] != 0 || bounds(item).isEmpty()) continue;
            const pid_t pid=[item[(id)kCGWindowOwnerPID] intValue];
            const WId windowId=[item[(id)kCGWindowNumber] unsignedIntValue];
            if (pid == front.processIdentifier && !result.window) result.window=windowId;
            // Avoid drawing over unrelated foreground apps even when a game is behind them.
            if (pid == front.processIdentifier && gameApplication(front)) {result.game=windowId;break;}
        }
        return result;
    }
}
QRect windowBounds(WId window) {
    @autoreleasepool {
        NSArray* items=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow,CGWindowID(window)));
        for (NSDictionary* item in items) {
            if (![item[(id)kCGWindowIsOnscreen] boolValue]) continue;
            if ([item[(id)kCGWindowNumber] unsignedIntValue] == window) return bounds(item);
        }
        return {};
    }
}
void configureOverlay(QWidget* widget, WId above) {
    if (!widget) return;
    NSView* view=(__bridge NSView*)reinterpret_cast<void*>(widget->winId());
    NSWindow* window=view.window;
    window.ignoresMouseEvents=YES;
    window.hidesOnDeactivate=NO;
    window.hasShadow=NO;
    window.collectionBehavior=NSWindowCollectionBehaviorCanJoinAllSpaces|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorIgnoresCycle;
    window.level=above ? NSNormalWindowLevel : NSFloatingWindowLevel;
    if (above) [window orderWindow:NSWindowAbove relativeTo:NSInteger(above)];
    else [window orderFrontRegardless];
}
void styleCaption(QWidget* widget) {
    NSView* view=(__bridge NSView*)reinterpret_cast<void*>(widget->winId());
    view.window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    view.window.backgroundColor=[NSColor colorWithWhite:16.0/255.0 alpha:1.0];
}
bool animationsEnabled() { return !NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion; }
}
