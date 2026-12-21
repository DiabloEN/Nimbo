#include "interface_text.h"
#include "share_picker.h"
#include "window_share_source.h"
#include "ui.h"
#include <QtWidgets>
#include <QWindowCapture>
#include <private/qcapturablewindow_p.h>
#include <QtGui/qscreen_platform.h>
#include <windows.h>
#include <dwmapi.h>
#include <winver.h>
#include <tlhelp32.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <algorithm>
#pragma comment(lib,"Version.lib")

namespace {
struct Source {
    QString title,program;
    QPointer<QScreen> monitor;
    HWND handle=nullptr;
    QPixmap image;
    DWORD pid=0;
    std::shared_ptr<const WindowShareSource> identity;
};

QString executablePath(DWORD pid){
    if(pid==GetCurrentProcessId())return {};
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process)return {};
    wchar_t path[32768];DWORD length=std::size(path);
    const bool ok=QueryFullProcessImageNameW(process,0,path,&length);
    CloseHandle(process);
    return ok?QString::fromWCharArray(path,int(length)):QString();
}

QString programPath(HWND window){
    DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    return executablePath(pid);
}

QPixmap monitorPreview(QScreen* screen){
    auto* native=screen->nativeInterface<QNativeInterface::QWindowsScreen>();
    MONITORINFO info{sizeof(MONITORINFO)};
    if(!native || !GetMonitorInfoW(native->handle(),&info))return {};
    const RECT r=info.rcMonitor;
    const QSize physical(r.right-r.left,r.bottom-r.top);
    const QSize target=physical.scaled(320,180,Qt::KeepAspectRatio);
    HDC desktop=GetDC(nullptr);
    if(!desktop)return {};
    HDC output=CreateCompatibleDC(desktop);
    HBITMAP bitmap=CreateCompatibleBitmap(desktop,target.width(),target.height());
    QPixmap result;
    if(output && bitmap){
        auto previous=SelectObject(output,bitmap);
        SetStretchBltMode(output,HALFTONE);
        SetBrushOrgEx(output,0,0,nullptr);
        const bool copied=StretchBlt(output,0,0,target.width(),target.height(),desktop,
                                     r.left,r.top,physical.width(),physical.height(),SRCCOPY|CAPTUREBLT);
        SelectObject(output,previous);
        if(copied)result=QPixmap::fromImage(QImage::fromHBITMAP(bitmap));
    }
    if(bitmap)DeleteObject(bitmap);
    if(output)DeleteDC(output);
    ReleaseDC(nullptr,desktop);
    return result;
}

BOOL CALLBACK collectProgram(HWND h,LPARAM data){
    const int length=GetWindowTextLengthW(h);
    if(!IsWindowVisible(h) || GetAncestor(h,GA_ROOT)!=h || length<=0)return TRUE;
    const auto style=GetWindowLongPtrW(h,GWL_EXSTYLE);
    if((style&WS_EX_TOOLWINDOW) || (GetWindow(h,GW_OWNER) && !(style&WS_EX_APPWINDOW)))return TRUE;
    DWORD cloaked=0;DwmGetWindowAttribute(h,DWMWA_CLOAKED,&cloaked,sizeof(cloaked));
    wchar_t classBuffer[256]={};GetClassNameW(h,classBuffer,256);
    const QString cls=QString::fromWCharArray(classBuffer);
    if(cloaked || cls=="Progman" || cls=="WorkerW" || cls=="Shell_TrayWnd" || cls=="Shell_SecondaryTrayWnd")return TRUE;
    const auto path=programPath(h);const auto exe=QFileInfo(path).fileName().toLower();
    if(path.isEmpty() || exe=="textinputhost.exe" || exe=="shellexperiencehost.exe" || exe=="startmenuexperiencehost.exe")return TRUE;
    std::wstring buffer(size_t(length)+1,L'\0');
    const int count=GetWindowTextW(h,buffer.data(),int(buffer.size()));
    const auto title=QString::fromWCharArray(buffer.data(),count).trimmed();
    if(!title.isEmpty() && !title.startsWith("Window 0x",Qt::CaseInsensitive))
        reinterpret_cast<QList<Source>*>(data)->append({title,path,nullptr,h,{},0,WindowShareSource::identify(h)});
    return TRUE;
}

QList<Source> programs(){
    QList<Source> result;
    EnumWindows(collectProgram,reinterpret_cast<LPARAM>(&result));
    return result;
}
QString applicationName(const QString& path){
    const auto native=path.toStdWString();
    DWORD unused=0;
    const DWORD size=GetFileVersionInfoSizeW(native.c_str(),&unused);
    if(size && size<=1024*1024){
        QByteArray data(int(size),Qt::Uninitialized);
        if(GetFileVersionInfoW(native.c_str(),0,size,data.data())){
            void* table=nullptr;UINT length=0;
            if(VerQueryValueW(data.data(),L"\\VarFileInfo\\Translation",&table,&length) && length>=4){
                auto* languages=static_cast<const WORD*>(table);
                const auto query=QString("\\StringFileInfo\\%1%2\\FileDescription")
                    .arg(languages[0],4,16,QChar('0')).arg(languages[1],4,16,QChar('0')).toStdWString();
                void* value=nullptr;UINT count=0;
                if(VerQueryValueW(data.data(),query.c_str(),&value,&count) && count>1){
                    const auto name=QString::fromWCharArray(static_cast<const wchar_t*>(value),int(count-1)).simplified();
                    if(!name.isEmpty())return name;
                }
            }
        }
    }
    return QFileInfo(path).completeBaseName();
}
class AudibleApplications {
    using EndpointEnumerator=Microsoft::WRL::ComPtr<IMMDeviceEnumerator>;
public:
    AudibleApplications(){
        apartment=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        if(SUCCEEDED(apartment) || apartment==RPC_E_CHANGED_MODE)
            CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&devices));
        age.start();
    }
    ~AudibleApplications(){devices.Reset();if(SUCCEEDED(apartment))CoUninitialize();}
    QList<Source> sample(){
        using Microsoft::WRL::ComPtr;
        QSet<DWORD> playing;
        ComPtr<IMMDeviceCollection> outputs;
        UINT endpoints=0;
        if(devices && SUCCEEDED(devices->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&outputs)))
            outputs->GetCount(&endpoints);
        for(UINT index=0;index<endpoints;++index){
            ComPtr<IMMDevice> output;
            ComPtr<IAudioSessionManager2> manager;
            ComPtr<IAudioSessionEnumerator> sessions;
            if(FAILED(outputs->Item(index,&output)) ||
               FAILED(output->Activate(__uuidof(IAudioSessionManager2),CLSCTX_ALL,nullptr,&manager)) ||
               FAILED(manager->GetSessionEnumerator(&sessions)))continue;
            int count=0;if(FAILED(sessions->GetCount(&count)))continue;
            for(int i=0;i<count;++i){
                ComPtr<IAudioSessionControl> control;
                ComPtr<IAudioSessionControl2> identity;
                ComPtr<IAudioMeterInformation> meter;
                AudioSessionState state;
                DWORD id=0;float level=0;
                if(FAILED(sessions->GetSession(i,&control)) || FAILED(control->GetState(&state)) ||
                   state!=AudioSessionStateActive || FAILED(control.As(&identity)) || identity->IsSystemSoundsSession()==S_OK ||
                   identity->GetProcessId(&id)!=S_OK || !id || id==GetCurrentProcessId() ||
                   FAILED(control.As(&meter)) || FAILED(meter->GetPeakValue(&level)) || level<.0005f)continue;
                ComPtr<ISimpleAudioVolume> sessionVolume;
                if(SUCCEEDED(control.As(&sessionVolume))){
                    BOOL muted=FALSE;float gain=1.f;
                    if((SUCCEEDED(sessionVolume->GetMute(&muted)) && muted) ||
                       (SUCCEEDED(sessionVolume->GetMasterVolume(&gain)) && gain<=0))continue;
                }
                playing.insert(id);
            }
        }
        if(!playing.isEmpty()){
            QHash<DWORD,DWORD> parents;
            auto snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
            if(snapshot!=INVALID_HANDLE_VALUE){
                PROCESSENTRY32W entry{sizeof(PROCESSENTRY32W)};
                if(Process32FirstW(snapshot,&entry))do{parents.insert(entry.th32ProcessID,entry.th32ParentProcessID);}while(Process32NextW(snapshot,&entry));
                CloseHandle(snapshot);
            }
            for(auto id:playing){
                const auto path=executablePath(id);
                const auto key=path.toCaseFolded();
                const auto exe=QFileInfo(key).fileName();
                if(path.isEmpty() || exe=="audiodg.exe" || exe=="svchost.exe" || exe=="explorer.exe" ||
                   exe=="applicationframehost.exe" || exe=="systemsettings.exe")continue;
                // Chromium audio utility processes use the browser executable.
                // Walk only same-executable parents and verify paths to avoid
                // including a shell, launcher or unrelated application's tree.
                for(int depth=0;depth<16;++depth){
                    const auto parent=parents.value(id);
                    if(!parent || parent==id || executablePath(parent).compare(path,Qt::CaseInsensitive)!=0)break;
                    id=parent;
                }
                auto& known=recent[key];
                if(known.source.program.isEmpty())known.source={applicationName(path),path,nullptr,nullptr,{},id};
                if(known.source.pid!=id && !playing.contains(known.source.pid))known.source.pid=id;
                known.heard=age.elapsed();
            }
        }
        QList<Source> active;
        for(auto it=recent.begin();it!=recent.end();){
            if(age.elapsed()-it->heard>1900){it=recent.erase(it);continue;}
            active.append(it->source);++it;
        }
        std::sort(active.begin(),active.end(),[](const Source& a,const Source& b){
            const auto order=a.title.localeAwareCompare(b.title);
            return order?order<0:a.program<b.program;
        });
        return active;
    }
private:
    struct Recent {Source source;qint64 heard=0;};
    HRESULT apartment=E_FAIL;
    EndpointEnumerator devices;
    QHash<QString,Recent> recent;
    QElapsedTimer age;
};

class MusicHeading final : public QLabel {
public:
    explicit MusicHeading(const QString& text):QLabel(text){
        setStyleSheet("font-size:24px;font-weight:500");
    }
protected:
    void paintEvent(QPaintEvent*) override{
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath glyphs;
        glyphs.addText(0,fontMetrics().ascent(),font(),text());
        painter.fillPath(glyphs,palette().color(QPalette::WindowText));
    }
};

class Picker final : public QDialog {
public:
    explicit Picker(QWidget* parent,MusicApplication playing={},std::function<bool(MusicApplication)> changeMusic={}):
        QDialog(parent,Qt::Dialog|Qt::FramelessWindowHint),music(bool(changeMusic)),musicSource(std::move(playing)),apply(std::move(changeMusic)){
        const auto heading=music?UiText::MusicChooseSource():UiText::ScreenSharing();
        setObjectName("sharePicker");setWindowTitle(heading);setWindowModality(Qt::WindowModal);
        if(music){
            auto dialogFont=font();
            dialogFont.setStyleStrategy(QFont::StyleStrategy(dialogFont.styleStrategy()|QFont::NoSubpixelAntialias));
            setFont(dialogFont);
        }
        setStyleSheet("QDialog#sharePicker{background:#171717} QScrollArea,QWidget#grid{background:transparent;border:0}"
                      "QPushButton{background:#242424;border:0;border-radius:10px;padding:8px 14px;font-size:12px}"
                      "QPushButton:hover,QPushButton:focus{background:#303030} QPushButton:checked{background:#353535}"
                      "QPushButton#source{padding:0;border:2px solid transparent} QPushButton#source:checked{border-color:#dcdcdc}"
                      "QPushButton#confirm{background:#e4e4e4;color:#111} QPushButton#confirm:disabled{background:#383838;color:#999}");
        if(music)setStyleSheet(styleSheet()+" QPushButton#source,QPushButton#stopMusicSource{border:0;padding:0 10px;text-align:left}"
                                 " QPushButton#source:checked{background:#3a3a3a}");
        resize(qMin(700,parent->width()-32),qMin(music?320:500,parent->height()-32));
        auto* body=new QVBoxLayout(this);body->setContentsMargins(32,28,32,24);body->setSpacing(16);
        body->addWidget(music?new MusicHeading(heading):Ui::text(heading,"font-size:24px;font-weight:600"));
        if(music){
            auto* hint=Ui::text(UiText::MusicBrowserScope(),"font-size:12px;color:#a0a0a0");
            hint->setWordWrap(true);body->addWidget(hint);
        }else{
        auto* tabs=new QHBoxLayout;auto* group=new QButtonGroup(this);
        for(const QString tab:{UiText::Monitors(),UiText::Applications()}){
            auto* b=new QPushButton(tab);b->setCheckable(true);b->setChecked(tab==UiText::Monitors());b->setAutoDefault(false);
            group->addButton(b);tabs->addWidget(b);
            connect(b,&QPushButton::clicked,this,[this,tab]{populate(tab==UiText::Monitors());});
        }
        tabs->addStretch();body->addLayout(tabs);
        }
        scroll=new QScrollArea;scroll->setWidgetResizable(true);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);body->addWidget(scroll,1);
        auto* actions=new QHBoxLayout;actions->addStretch();auto* cancel=new QPushButton(music?UiText::Close():UiText::Cancel());cancel->setAutoDefault(false);
        confirm=new QPushButton(UiText::Share());confirm->setObjectName("confirm");
        actions->addWidget(cancel);actions->addWidget(confirm);body->addLayout(actions);
        connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
        connect(confirm,&QPushButton::clicked,this,[this]{
            if(current<0)return;
            auto& src=sources[current];
            if(music){
                if(executablePath(src.pid).compare(src.program,Qt::CaseInsensitive)==0 && apply({src.pid,src.program}))
                    accept();
                return;
            }
            if(src.monitor){selection=ShareSource{ShareSource::Kind::Monitor,src.monitor->name(),{}, {}};accept();}
            else if(src.handle){
                if(src.identity && src.identity->valid() && programPath(src.handle)==src.program){
                    // Load Qt's capture backend only when the user starts sharing.
                    for(const auto& window:QWindowCapture::capturableWindows()){
                        const auto* native=QCapturableWindowPrivate::handle(window);
                        if(native && reinterpret_cast<HWND>(native->id)==src.handle && window.isValid() && src.identity->valid()){
                            selection=ShareSource{ShareSource::Kind::Window,{},window,src.identity};accept();return;
                        }
                    }
                }
                populate(false);
                qWarning("SHARE_SOURCE_LOST: selected picker window identity could not be verified");
                QToolTip::showText(confirm->mapToGlobal(QPoint(0,confirm->height())),UiText::ShareSourceLost(),confirm);
            }else populate(true);
        });
        connect(scroll->verticalScrollBar(),&QScrollBar::valueChanged,this,[this]{positionPreviews();});
        // Take monitor snapshots before the modal or its dimmed backdrop is visible.
        if(!music)for(auto* screen:QGuiApplication::screens()){
            const QString name=QString(UiText::Monitor12()).arg(monitors.size()+1).arg(screen->name());
            monitors.append({name,{},screen,nullptr,monitorPreview(screen)});
        }
        if(music){
            audible=std::make_unique<AudibleApplications>();
            auto* audioPoll=new QTimer(this);audioPoll->setInterval(260);
            connect(audioPoll,&QTimer::timeout,this,[this]{populate(false);});
            audioPoll->start();
        }
        populate(!music);
    }
    ~Picker(){clearPreviews();}
    bool stopSingleMusicSource(){
        return musicSource.pid && std::none_of(sources.cbegin(),sources.cend(),[this](const Source& source){
            return source.pid!=musicSource.pid && source.program.compare(musicSource.executable,Qt::CaseInsensitive)!=0;
        }) && apply({});
    }
    std::optional<ShareSource> selection;
protected:
    void resizeEvent(QResizeEvent* event) override{
        QDialog::resizeEvent(event);
        QPainterPath corners;corners.addRoundedRect(rect(),20,20);setMask(QRegion(corners.toFillPolygon().toPolygon()));
        QTimer::singleShot(0,this,[this]{positionPreviews();});
    }
private:
    void addMusicTiles(QGridLayout* grid,DWORD selectedPid){
        int tile=0;
        auto* choices=new QButtonGroup(grid);
        const auto addTile=[&](const QString& name,const QIcon& icon){
            auto* button=new QPushButton(icon,QString{});
            button->setAccessibleName(name);button->setToolTip(name);
            button->setAutoDefault(false);button->setIconSize({24,24});button->setFixedHeight(44);
            button->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
            button->setText(button->fontMetrics().elidedText(name,Qt::ElideRight,(width()-104)/3-36));
            grid->addWidget(button,tile/3,tile%3);++tile;
            return button;
        };
        if(musicSource.pid){
            auto* stop=addTile(UiText::MusicStopSource(),Ui::icon("close"));
            stop->setObjectName("stopMusicSource");
            connect(stop,&QPushButton::clicked,this,[this]{if(apply({}))accept();});
        }else if(sources.isEmpty()){
            grid->addWidget(Ui::text(UiText::MusicNothingPlaying(),"color:#aaa"),0,0,1,3);
        }
        for(int i=0;i<sources.size();++i){
            const auto& source=sources[i];
            auto* button=addTile(source.title,QFileIconProvider().icon(QFileInfo(source.program)));
            button->setObjectName("source");button->setCheckable(true);choices->addButton(button);
            if(source.pid==(selectedPid?selectedPid:musicSource.pid)){
                current=i;button->setChecked(true);confirm->setEnabled(true);
            }
            connect(button,&QPushButton::toggled,this,[this,i](bool checked){
                if(checked){current=i;confirm->setEnabled(true);}
            });
        }
    }
    struct Thumbnail{QLabel* area;int source;HTHUMBNAIL handle=nullptr;SIZE original{};bool unavailable=false;};
    void clearPreviews(){for(auto& t:thumbnails)if(t.handle)DwmUnregisterThumbnail(t.handle);thumbnails.clear();}
    void positionPreviews(){
        const QRect viewport(scroll->viewport()->mapTo(this,QPoint()),scroll->viewport()->size());
        for(auto& t:thumbnails){
            const QRect area(t.area->mapTo(this,QPoint()),t.area->size());
            if(!area.intersects(viewport)){
                if(t.handle){DwmUnregisterThumbnail(t.handle);t.handle=nullptr;}
                continue;
            }
            if(t.unavailable)continue;
            if(!t.handle){
                const auto& src=sources[t.source];
                if(FAILED(DwmRegisterThumbnail(reinterpret_cast<HWND>(winId()),src.handle,&t.handle)) ||
                   FAILED(DwmQueryThumbnailSourceSize(t.handle,&t.original)) || t.original.cx<=0 || t.original.cy<=0){
                    if(t.handle){DwmUnregisterThumbnail(t.handle);t.handle=nullptr;}
                    t.unavailable=true;
                    t.area->setPixmap(QFileIconProvider().icon(QFileInfo(src.program)).pixmap(32,32));
                    continue;
                }
            }
            QSize fitted=QSize(t.original.cx,t.original.cy).scaled(area.size(),Qt::KeepAspectRatio);
            QRect target(QPoint(),fitted);target.moveCenter(area.center());
            const QRect shown=target.intersected(viewport);
            DWM_THUMBNAIL_PROPERTIES prop={};prop.dwFlags=DWM_TNP_VISIBLE;prop.fVisible=!shown.isEmpty();
            if(prop.fVisible){
                const qreal scale=devicePixelRatioF();
                prop.dwFlags|=DWM_TNP_RECTDESTINATION|DWM_TNP_RECTSOURCE;
                prop.rcDestination={qRound(shown.x()*scale),qRound(shown.y()*scale),qRound((shown.right()+1)*scale),qRound((shown.bottom()+1)*scale)};
                const qreal sx=qreal(t.original.cx)/target.width(),sy=qreal(t.original.cy)/target.height();
                prop.rcSource={qRound((shown.x()-target.x())*sx),qRound((shown.y()-target.y())*sy),
                               qRound((shown.right()+1-target.x())*sx),qRound((shown.bottom()+1-target.y())*sy)};
            }
            DwmUpdateThumbnailProperties(t.handle,&prop);
        }
    }
    void populate(bool screens){
        const DWORD selectedPid=music && current>=0?sources[current].pid:0;
        auto next=music?audible->sample():screens?monitors:programs();
        if(music && scroll->widget() && next.size()==sources.size() &&
           std::equal(next.cbegin(),next.cend(),sources.cbegin(),[](const Source& a,const Source& b){return a.pid==b.pid && a.program==b.program;}))return;
        clearPreviews();current=-1;confirm->setEnabled(false);
        sources=std::move(next);
        auto* gridHost=new QWidget;gridHost->setObjectName("grid");auto* grid=new QGridLayout(gridHost);
        grid->setSizeConstraint(QLayout::SetMinimumSize);grid->setContentsMargins(0,0,4,0);grid->setSpacing(8);grid->setAlignment(Qt::AlignTop);
        for(int i=0;i<3;++i)grid->setColumnStretch(i,1);
        if(music){
            addMusicTiles(grid,selectedPid);
            scroll->setWidget(gridHost);
            return;
        }
        auto* choices=new QButtonGroup(gridHost);
        if(sources.isEmpty())grid->addWidget(Ui::text(UiText::NoSourcesAvailable(),"color:#aaa"),0,0);
        for(int i=0;i<sources.size();++i){
            const auto& src=sources[i];auto* card=new QPushButton;card->setAutoDefault(false);card->setObjectName("source");
            card->setCheckable(true);card->setAccessibleName(src.title);card->setToolTip(src.title);choices->addButton(card);
            auto* inner=new QVBoxLayout(card);inner->setSpacing(5);inner->setContentsMargins(8,8,8,8);
            auto* area=Ui::text("","background:#101010;border-radius:6px");area->setFixedHeight(94);area->setAlignment(Qt::AlignCenter);
            area->setAttribute(Qt::WA_TransparentForMouseEvents);inner->addWidget(area);
            auto* description=Ui::text("","font-size:12px");description->setAttribute(Qt::WA_TransparentForMouseEvents);
            description->setText(description->fontMetrics().elidedText(src.title,Qt::ElideRight,(width()-104)/3));inner->addWidget(description);
            card->ensurePolished();card->setFixedHeight(inner->sizeHint().height());
            card->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);grid->addWidget(card,i/3,i%3);
            if(!src.handle)area->setPixmap(src.image.scaled((width()-104)/3,94,Qt::KeepAspectRatio,Qt::SmoothTransformation));
            else thumbnails.append({area,i});
            connect(card,&QPushButton::toggled,this,[this,i](bool checked){
                if(checked){current=i;confirm->setEnabled(true);}
            });
        }
        scroll->setWidget(gridHost);
        QTimer::singleShot(0,this,[this]{positionPreviews();});
    }
    QList<Source> monitors,sources;QList<Thumbnail> thumbnails;
    int current=-1;QScrollArea* scroll=nullptr;QPushButton* confirm=nullptr;
    bool music=false;
    MusicApplication musicSource;
    std::function<bool(MusicApplication)> apply;
    std::unique_ptr<AudibleApplications> audible;
};
}

std::optional<ShareSource> chooseShareSource(QWidget* parent){
    Picker picker(parent);
    QWidget backdrop(parent);backdrop.setGeometry(parent->rect());backdrop.setStyleSheet("background:rgba(0,0,0,185)");
    backdrop.show();backdrop.raise();
    picker.move(parent->mapToGlobal(parent->rect().center()-picker.rect().center()));
    picker.exec();return picker.selection;
}

void chooseMusicApplication(QWidget* parent,const MusicApplication& current,std::function<bool(MusicApplication)> apply){
    Picker picker(parent,current,std::move(apply));
    if(picker.stopSingleMusicSource())return;
    QWidget backdrop(parent);backdrop.setGeometry(parent->rect());backdrop.setStyleSheet("background:rgba(0,0,0,185)");
    backdrop.show();backdrop.raise();
    picker.move(parent->mapToGlobal(parent->rect().center()-picker.rect().center()));
    picker.exec();
}
