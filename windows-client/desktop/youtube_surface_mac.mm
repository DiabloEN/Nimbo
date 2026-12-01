#include "interface_text.h"
#include "mac_memory.h"
#include "youtube_surface.h"
#include <QtWidgets>
#include <QTcpServer>
#include <QTcpSocket>
#include <atomic>
#import <objc/runtime.h>
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

namespace {
std::atomic_int liveBrowsers{0},liveWebViews{0},liveDelegates{0},liveHosts{0},pendingSnapshots{0},liveDataStores{0};
char lifetimeKey;
}
// Association lifetime follows the native object itself, not the C++ owner.
// This distinguishes released Qt wrappers from retained Cocoa/WebKit surfaces.
@interface NimboPlayerLifetime : NSObject {
@public
    std::atomic_int* counter;
}
@end
@implementation NimboPlayerLifetime
- (void)dealloc { if(counter)--*counter; }
@end
static void trackLifetime(id object,std::atomic_int& counter){
    if(!object || objc_getAssociatedObject(object,&lifetimeKey))return;
    NimboPlayerLifetime* lifetime=[NimboPlayerLifetime new];
    lifetime->counter=&counter;++counter;
    objc_setAssociatedObject(object,&lifetimeKey,lifetime,OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

namespace {
class YoutubeWebSession final : public QObject {
public:
    YoutubeWebSession() : QObject(qApp) {
        releaseTimer.setSingleShot(true);
        releaseTimer.setTimerType(Qt::PreciseTimer);
        connect(&releaseTimer,&QTimer::timeout,this,[this]{
            if(QCoreApplication::closingDown() || liveBrowsers.load()!=0 || !store)return;
            if(liveWebViews.load()!=0){releaseTimer.start(1000);return;}
            @autoreleasepool { store=nil; }
            MacMemory::scheduleRelease();
        });
    }

    WKWebsiteDataStore* acquire(){
        releaseTimer.stop();
        if(!store){
            store=WKWebsiteDataStore.nonPersistentDataStore;
            trackLifetime(store,liveDataStores);
            storeAge.start();
        }
        return store;
    }

    void releaseWhenIdle(){
        if(QCoreApplication::closingDown() || liveBrowsers.load()!=0 || !store)return;
        // On macOS 15.3, releasing an early-paused store too soon left a live
        // Networking process. Let both the store and the last closed view age.
        constexpr int minimumStoreAgeMs=15000, idleAfterCloseMs=5000;
        releaseTimer.start(int(qMax<qint64>(idleAfterCloseMs,minimumStoreAgeMs-storeAge.elapsed())));
    }

private:
    WKWebsiteDataStore* store=nil;
    QElapsedTimer storeAge;
    QTimer releaseTimer;
};

QPointer<YoutubeWebSession>& youtubeSession(){
    static QPointer<YoutubeWebSession> session;
    return session;
}

WKWebsiteDataStore* youtubeDataStore(){
    auto& session=youtubeSession();
    if(!session)session=new YoutubeWebSession;
    return session->acquire();
}
}

// The native bridge contains only guarded callbacks: WebKit must never retain a Qt widget.
@interface NimboPlayerDelegate : NSObject <WKScriptMessageHandler, WKNavigationDelegate, WKUIDelegate> {
@public
    std::function<void(QString)> message;
    std::function<void()> failed;
    NSString* initialURL;
}
@end
@implementation NimboPlayerDelegate
- (void)userContentController:(WKUserContentController*)controller didReceiveScriptMessage:(WKScriptMessage*)event {
    if (!event.frameInfo.mainFrame || ![event.body isKindOfClass:NSString.class] ||
        ![event.frameInfo.request.URL.absoluteString isEqualToString:initialURL]) return;
    if (message) message(QString::fromNSString((NSString*)event.body));
}
- (void)webView:(WKWebView*)view decidePolicyForNavigationAction:(WKNavigationAction*)action decisionHandler:(void (^)(WKNavigationActionPolicy))handler {
    const bool main=action.targetFrame.mainFrame;
    const bool allowed=action.targetFrame && (!main || [action.request.URL.absoluteString isEqualToString:initialURL]);
    handler(allowed ? WKNavigationActionPolicyAllow : WKNavigationActionPolicyCancel);
}
- (WKWebView*)webView:(WKWebView*)view createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration forNavigationAction:(WKNavigationAction*)action windowFeatures:(WKWindowFeatures*)features { return nil; }
- (void)webView:(WKWebView*)view requestMediaCapturePermissionForOrigin:(WKSecurityOrigin*)origin initiatedByFrame:(WKFrameInfo*)frame type:(WKMediaCaptureType)type decisionHandler:(void (^)(WKPermissionDecision))handler { handler(WKPermissionDecisionDeny); }
- (void)webView:(WKWebView*)view didFailProvisionalNavigation:(WKNavigation*)navigation withError:(NSError*)error { if (failed) failed(); }
- (void)webViewWebContentProcessDidTerminate:(WKWebView*)view { if (failed) failed(); }
@end

struct YoutubeSurface::Browser {
    WKWebView* web=nil;
    NSView* clip=nil;
    NimboPlayerDelegate* delegate=nil;
    QTcpServer server;
    bool completionQueued=false,snapshotRequested=false;
    Browser(){++liveBrowsers;}
    ~Browser() {
        const bool hadWebView=web!=nil;
        server.close();
        if (delegate) { delegate->message={};delegate->failed={}; }
        [web.configuration.userContentController removeScriptMessageHandlerForName:@"nimbo"];
        web.navigationDelegate=nil;web.UIDelegate=nil;
        [web stopLoading];
        // Stop media without starting another navigation during destruction.
        [web pauseAllMediaPlaybackWithCompletionHandler:nil];
        [web removeFromSuperview];web=nil;
        [clip removeFromSuperview];clip=nil;delegate=nil;--liveBrowsers;
        if(auto session=youtubeSession())session->releaseWhenIdle();
        if(hadWebView)MacMemory::scheduleRelease();
    }
};

YoutubeSurface::~YoutubeSurface() {
    for(auto widget:ancestors)if(widget)widget->removeEventFilter(this);
    disconnect(scrollConnection);
    if(fullscreen && host && host->parentWidget())host->parentWidget()->setWindowState(savedState);
    browser.reset();delete host.data();
}
// WKWebView deliberately has no public content-process PID API. The memory probe tracks
// WebKit processes separately instead of using an unsupported private selector.
quint32 YoutubeSurface::browserProcessId() const { return 0; }
QJsonObject YoutubeSurface::nativeDiagnostics(){
    return {{"browsers",liveBrowsers.load()},{"webViews",liveWebViews.load()},
        {"delegates",liveDelegates.load()},{"nativeHosts",liveHosts.load()},
        {"pendingSnapshots",pendingSnapshots.load()},{"dataStores",liveDataStores.load()}};
}

void YoutubeSurface::fit() {
    if(!host || !clipViewport || !host->parentWidget())return;
    auto* root=host->parentWidget();
    if(window()!=root || clipViewport->window()!=root){host->hide();browser->clip.hidden=YES;return;}
    const QRect full=fullscreen?root->rect():QRect(mapTo(root,QPoint()),size());
    const QRect clip(clipViewport->mapTo(root,QPoint()),clipViewport->size());
    const QRect visible=fullscreen?full:full.intersected(clip).intersected(root->rect());
    if(!visible.isEmpty() && host->geometry()!=visible)host->setGeometry(visible);
    const bool display=isVisible() && !visible.isEmpty();
    if(browser->web) {
        const QPoint offset=visible.isEmpty()?QPoint():full.topLeft()-visible.topLeft();
        NSView* rootView=(__bridge NSView*)reinterpret_cast<void*>(root->winId());
        if(!browser->clip){
            browser->clip=[NSView new];browser->clip.clipsToBounds=YES;
            trackLifetime(browser->clip,liveHosts);
        }
        NSView* clip=browser->clip;
        if(clip.superview!=rootView)[rootView addSubview:clip];
        const double clipY=rootView.flipped?visible.y():rootView.bounds.size.height-visible.y()-visible.height();
        clip.frame=NSMakeRect(visible.x(),clipY,visible.width(),visible.height());
        if(browser->web.superview!=clip)[clip addSubview:browser->web];
        const double y=clip.flipped?offset.y():visible.height()-offset.y()-full.height();
        browser->web.frame=NSMakeRect(offset.x(),y,full.width(),full.height());
        clip.hidden=!display;browser->web.hidden=!display;
    }
    if(display==host->isHidden())host->setVisible(display);
}
void YoutubeSurface::setFullscreen(bool enabled) {
    if(fullscreen==enabled || !host || !host->parentWidget())return;
    auto* root=host->parentWidget();fullscreen=enabled;
    if(enabled){savedState=root->windowState();root->showFullScreen();host->raise();}
    else root->setWindowState(savedState);
    fit();
}
void YoutubeSurface::exitFullscreen() {
    if(!fullscreen)return;
    [browser->web evaluateJavaScript:@"if(document.fullscreenElement)document.exitFullscreen()" completionHandler:nil];
    setFullscreen(false);
}
void YoutubeSurface::trackCard() {
    for(auto widget:ancestors)if(widget)widget->removeEventFilter(this);
    disconnect(scrollConnection);ancestors.clear();
    QWidget* viewport=parentWidget();
    for(auto* w=parentWidget();w;w=w->parentWidget()){
        if(auto* area=qobject_cast<QAbstractScrollArea*>(w);area && area->viewport()->isAncestorOf(this)){
            viewport=area->viewport();
            scrollConnection=connect(area->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{fit();});break;
        }
    }
    clipViewport=viewport;
    auto* root=viewport->window();
    if(!host){
        host=new QWidget(root);host->setObjectName("youtubeViewportHost");
        // Geometry proxy only: a native Qt child can retain another full-window
        // backing-store IOSurface. The lightweight Cocoa clip is owned directly.
        host->setAttribute(Qt::WA_TransparentForMouseEvents);
        host->setAttribute(Qt::WA_NoSystemBackground);
    }else if(host->parentWidget()!=root)host->setParent(root);
    for(auto* w=parentWidget();w;w=w->parentWidget()){
        ancestors.append(w);w->installEventFilter(this);if(w==root)break;
    }
    fit();
}
bool YoutubeSurface::eventFilter(QObject* obj,QEvent* event) {
    if(fullscreen && event->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape){exitFullscreen();return true;}
    switch(event->type()){
    case QEvent::Move:case QEvent::Resize:case QEvent::Show:case QEvent::Hide:case QEvent::LayoutRequest:fit();break;
    default:break;
    }
    return QWidget::eventFilter(obj,event);
}
void YoutubeSurface::resizeEvent(QResizeEvent* event){QWidget::resizeEvent(event);fit();}

YoutubeSurface::YoutubeSurface(QWidget* parent,const QString& videoId,int startMs,const QString& playerFolder)
    :QWidget(parent),browser(std::make_unique<Browser>()) {
    hide();setObjectName("youtubeSurface");trackCard();
    QPointer<YoutubeSurface> guard(this);
    const auto finish=[guard](int time,QString error,QImage still={}) {
        if(!guard || guard->browser->completionQueued)return;
        guard->browser->completionQueued=true;
        QTimer::singleShot(0,guard,[guard,time,error,still=std::move(still)]{
            if(guard){auto done=guard->finished;if(done)done(time,error,still);}
        });
    };
    const auto fail=[finish]{finish(0,QString::fromUtf8(UiText::CouldNotOpenTheYoutubePlayerOpen()));};
    auto* deadline=new QTimer(this);deadline->setSingleShot(true);
    connect(deadline,&QTimer::timeout,this,fail);deadline->start(30000);
    const QString folder=playerFolder.isEmpty()?QCoreApplication::applicationDirPath()+"/assets/player":playerFolder;
    QFile player(folder+"/video.html");
    if(!player.open(QIODevice::ReadOnly) || !browser->server.listen(QHostAddress::LocalHost)){fail();return;}
    const QByteArray html=player.readAll();
    const QByteArray path="/"+QUuid::createUuid().toByteArray(QUuid::WithoutBraces)+"/video.html";
    const QByteArray authority="127.0.0.1:"+QByteArray::number(browser->server.serverPort());
    const QString url=QString::fromLatin1("http://"+authority+path)+"?id="+videoId+"&start="+QString::number(startMs)
        +"&hl="+UiText::locale().bcp47Name()+"&title="+QString::fromLatin1(QUrl::toPercentEncoding(UiText::YoutubePlayerTitle()));
    // Serve only the packaged HTML on loopback. A real HTTP origin is required for YouTube's
    // referrer checks; no profile data or arbitrary local files are exposed.
    connect(&browser->server,&QTcpServer::newConnection,this,[this,html,path,authority] {
        while(auto* socket=browser->server.nextPendingConnection()) {
            socket->setReadBufferSize(8192);
            auto request=std::make_shared<QByteArray>();
            connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            QTimer::singleShot(5000,socket,[socket]{socket->abort();});
            connect(socket,&QTcpSocket::readyRead,socket,[socket,request,html,path,authority] {
                request->append(socket->readAll());
                if(request->size()>8192){socket->abort();return;}
                if(!request->contains("\r\n\r\n"))return;
                const auto first=request->split('\n').value(0).trimmed().split(' ');
                const auto target=first.value(1).split('?').value(0);
                bool validHost=false;
                for(const auto& line:request->split('\n')){
                    const auto colon=line.indexOf(':');
                    if(colon>0 && line.left(colon).trimmed().toLower()=="host")validHost=line.mid(colon+1).trimmed()==authority;
                }
                const bool valid=validHost && first.value(0)=="GET" && target==path;
                const QByteArray body=valid?html:QByteArray("Not found");
                socket->write(QByteArray(valid?"HTTP/1.1 200 OK\r\n":"HTTP/1.1 404 Not Found\r\n")+
                    "Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);
                socket->disconnectFromHost();
            });
        }
    });
    WKWebViewConfiguration* config=[WKWebViewConfiguration new];
    config.websiteDataStore=youtubeDataStore();
    config.mediaTypesRequiringUserActionForPlayback=WKAudiovisualMediaTypeNone;
    config.preferences.javaScriptCanOpenWindowsAutomatically=NO;
    if(@available(macOS 12.3,*))config.preferences.elementFullscreenEnabled=YES;
    auto* delegate=[NimboPlayerDelegate new];trackLifetime(delegate,liveDelegates);browser->delegate=delegate;delegate->initialURL=url.toNSString();delegate->failed=fail;
    NSString* bridge=@"window.chrome={webview:{postMessage:v=>window.webkit.messageHandlers.nimbo.postMessage(String(v))}};document.addEventListener('fullscreenchange',()=>window.chrome.webview.postMessage(document.fullscreenElement?'fullscreen:on':'fullscreen:off'));";
    [config.userContentController addUserScript:[[WKUserScript alloc] initWithSource:bridge injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:YES]];
    const QString wheelScript=QStringLiteral(R"js(
        if(location.origin==='https://www.youtube-nocookie.com' && window!==parent){
            window.addEventListener('wheel',e=>{
                if(e.ctrlKey||e.shiftKey||document.fullscreenElement||!e.deltaY||
                   e.composedPath().some(n=>n instanceof Element && (n.matches('[role=menu], [role=listbox], input, .ytp-popup') ||
                   (n.scrollHeight>n.clientHeight && /scroll|auto/.test(getComputedStyle(n).overflowY)))))return;
                e.preventDefault();
                parent.postMessage({nimboScroll:e.deltaY*(e.deltaMode===1?16:e.deltaMode===2?innerHeight:1)},'http://%1');
            },{passive:false});
        })js").arg(QString::fromLatin1(authority));
    [config.userContentController addUserScript:[[WKUserScript alloc] initWithSource:wheelScript.toNSString() injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:NO]];
    [config.userContentController addScriptMessageHandler:delegate name:@"nimbo"];
    WKWebView* web=[[WKWebView alloc] initWithFrame:NSZeroRect configuration:config];
    trackLifetime(web,liveWebViews);
    browser->web=web;web.navigationDelegate=delegate;web.UIDelegate=delegate;
    delegate->message=[guard,deadline,finish,fail](QString msg) {
        if(!guard || guard->browser->completionQueued || guard->browser->snapshotRequested)return;
        WKWebView* web=guard->browser->web;
        if(msg=="ready"){
            guard->show();guard->fit();if(guard->host)guard->host->raise();
            if(qEnvironmentVariableIsSet("NIMBO_QA_SILENT_OUTPUT"))
                [web evaluateJavaScript:@"document.getElementById('player').contentWindow.postMessage(JSON.stringify({event:'command',func:'mute',args:[]}),'https://www.youtube-nocookie.com')" completionHandler:nil];
            [web evaluateJavaScript:@"window.startRequestedVideo()" completionHandler:^(id,NSError* error){if(error)fail();}];return;
        }
        if(msg=="fullscreen:on" || msg=="fullscreen:off"){guard->setFullscreen(msg.endsWith(":on"));return;}
        if(msg.startsWith("wheel:") && guard->host && guard->host->isVisible()){
            if(auto* area=guard->clipViewport?qobject_cast<QAbstractScrollArea*>(guard->clipViewport->parentWidget()):nullptr){
                auto* bar=area->verticalScrollBar();bar->setValue(bar->value()+qBound(-800,msg.mid(6).toInt(),800));
            }
            return;
        }
        if(msg=="playing" || msg=="blocked"){
            deadline->stop();guard->show();guard->fit();
            guard->setAccessibleName(msg=="playing"?UiText::YoutubeVideoIsPlaying():UiText::PlayYoutubeVideo());
            if(guard->started)guard->started();return;
        }
        if(msg.startsWith("pause:")){
            bool ok=false;const int time=msg.mid(6).toInt(&ok);if(!ok || time<0)return;
            deadline->stop();guard->browser->snapshotRequested=true;
            // Pause keeps a card preview, never a full-screen Retina framebuffer.
            // Limit the native snapshot before WebKit allocates its image and PNG intermediates.
            const QSizeF preview(qMax(1,qMin(420,guard->width())),qMax(1,qMin(236,guard->height())));
            const QSizeF bounds(web.bounds.size.width,web.bounds.size.height);
            const QSizeF fitted=bounds.scaled(preview,Qt::KeepAspectRatio);
            const QSize pixelLimit=(preview*guard->devicePixelRatioF()).toSize();
            WKSnapshotConfiguration* snapshot=[WKSnapshotConfiguration new];
            snapshot.snapshotWidth=@(qMax(1.,fitted.width()));
            ++pendingSnapshots;
            [web takeSnapshotWithConfiguration:snapshot completionHandler:^(NSImage* image,NSError*){
                --pendingSnapshots;
                if(!guard)return;
                @autoreleasepool {
                    NSData* png=image?[[NSBitmapImageRep imageRepWithData:image.TIFFRepresentation] representationUsingType:NSBitmapImageFileTypePNG properties:@{}]:nil;
                    QImage still;if(png.length<=8*1024*1024)still=QImage::fromData((const uchar*)png.bytes,int(png.length),"PNG");
                    if(still.width()>pixelLimit.width() || still.height()>pixelLimit.height())
                        still=still.scaled(pixelLimit,Qt::KeepAspectRatio,Qt::SmoothTransformation);
                    finish(time,{},still);
                }
            }];
        }else if(msg=="ended")finish(0,{});else if(msg=="error" || msg.startsWith("error:"))fail();
    };
    fit();[web loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:url.toNSString()]]];
}
