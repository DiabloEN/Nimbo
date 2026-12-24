#include "interface_text.h"
#include "window.h"
#include "ui.h"
#include "audio_attachment.h"
#include "video_attachment.h"
#include "chat_attachment.h"
#include "call_chat_splitter.h"
#include "message_row.h"
#include <QMovie>
#include <QMediaPlayer>
#include <QAudioOutput>
#include <QVideoSink>
#include <QVideoFrame>

namespace {
class AttachmentPage final : public QWidget {
public:
    using QWidget::QWidget;
    std::function<void()> dismiss;
protected:
    void keyPressEvent(QKeyEvent* event) override {
        if(event->key()==Qt::Key_Escape){dismiss();event->accept();return;}
        QWidget::keyPressEvent(event);
    }
};
class GalleryImage final : public QLabel {
public:
    void animate(const QString& path,QSize size,std::shared_ptr<QFile> file){
        source=std::move(file);
        movie=std::make_unique<QMovie>(path);
        movie->setCacheMode(QMovie::CacheNone);
        movie->setScaledSize(size);
        connect(movie.get(),&QMovie::frameChanged,this,[this]{setPixmap(movie->currentPixmap());});
        movie->start();
    }
protected:
    void paintEvent(QPaintEvent* event) override {
        const auto image=pixmap();
        if(image.isNull()){QLabel::paintEvent(event);return;}
        QRect target(QPoint(),image.size().scaled(size(),Qt::KeepAspectRatio));
        target.moveCenter(rect().center());
        QPainter painter(this);painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(target,image);
    }
private:
    std::shared_ptr<QFile> source;
    std::unique_ptr<QMovie> movie;
};
class PreviewButton final : public QPushButton {
public:
    std::function<void()> loadOnPaint;QPixmap preview;QPointer<QPushButton> tool;
    std::function<void()> loadWebp;
    bool canAnimate() const {return loadWebp && !knownStill && !preview.isNull();}
    void setAnimationVisible(bool visible){
        if(animationVisible==visible)return;
        animationVisible=visible;
        if(visible){if(canAnimate())loadWebp();return;}
        if(!movie)return;
        movie.reset();
        animationSource.reset();
        update();
    }
    void animateWebp(const std::shared_ptr<QFile>& file){
        webpLoading=false;
        if(!animationVisible || !file || movie)return;
        QImageReader reader(file->fileName(),"webp");
        const auto size=reader.size();
        // The WebP decoder needs the original canvas even for a scaled frame.
        if(!size.isValid() || qint64(size.width())*size.height()>1920LL*1080 ||
           !reader.supportsAnimation() || reader.imageCount()<=1){
            knownStill=true;
            return;
        }
        animationSource=file;
        movie=std::make_unique<QMovie>(file->fileName(),"webp",this);
        movie->setObjectName("chatWebpMovie");
        movie->setCacheMode(QMovie::CacheNone);
        movie->setScaledSize(size.scaled(preview.size().boundedTo(size),Qt::KeepAspectRatio));
        connect(movie.get(),&QMovie::frameChanged,this,[this]{update();});
        movie->start();
    }
    bool webpLoading=false;
    QSize bounds{480,280};
    void fitBounds(QSize limit){
        bounds=limit;
        const auto wanted=preview.isNull()?QSize(limit.width(),qMin(limit.height(),qMax(42,qRound(limit.width()*9./16)))):
            preview.size().scaled(limit,Qt::KeepAspectRatio).expandedTo(QSize(1,1));
        if(minimumSize()!=wanted || maximumSize()!=wanted)setFixedSize(wanted);
    }
    void positionTool(){if(tool)tool->move(width()-tool->width()-8,8);}
    void resizeEvent(QResizeEvent* e) override{QPushButton::resizeEvent(e);positionTool();}
    void enterEvent(QEnterEvent* e) override{QPushButton::enterEvent(e);if(tool)tool->show();}
    void leaveEvent(QEvent* e) override{QPushButton::leaveEvent(e);if(tool&&!hasFocus()&&!tool->hasFocus())tool->hide();}
    void focusInEvent(QFocusEvent* e) override{QPushButton::focusInEvent(e);if(tool)tool->show();}
    void focusOutEvent(QFocusEvent* e) override{QPushButton::focusOutEvent(e);if(tool&&!underMouse()&&!tool->hasFocus())tool->hide();}
protected:
    void paintEvent(QPaintEvent* event)override{
        if(preview.isNull())QPushButton::paintEvent(event);
        else{
            const auto frame=movie?movie->currentPixmap():QPixmap{};
            QPainter p(this);p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
            QPainterPath clip;clip.addRoundedRect(rect(),12,12);p.setClipPath(clip);
            p.drawPixmap(rect(),frame.isNull()?preview:frame);
        }

        if(loadOnPaint){auto load=std::move(loadOnPaint);loadOnPaint={};QTimer::singleShot(0,this,std::move(load));}
    }
private:
    bool animationVisible=false,knownStill=false;
    std::shared_ptr<QFile> animationSource;
    std::unique_ptr<QMovie> movie;
};
bool boundedImage(QSize size){
    return size.isValid() && qint64(size.width())*size.height()<=24000000;
}

void readImage(QObject* owner,const QString& ext,const std::shared_ptr<QFile>& file,QSize limit,
               std::function<void(QImage)> result){
    if(!file){result({});return;}
    QImageReader reader(file->fileName());
    reader.setAutoTransform(true);
    const auto size=reader.size();
    if(boundedImage(size)){
        if(size.width()>limit.width() || size.height()>limit.height())reader.setScaledSize(size.scaled(limit,Qt::KeepAspectRatio));
        result(reader.read());
        return;
    }
    if(size.isValid() || ext!="avif"){result({});return;}
    QFile source(file->fileName());
    if(!source.open(QIODevice::ReadOnly)){result({});return;}
    const auto header=source.read(128);
    if(header.mid(4,4)!="ftyp" || (header.mid(8,4)!="avif" && header.mid(8,4)!="avis")){result({});return;}
    MediaPreviewQueue::request(owner,file->fileName(),limit,[file,result=std::move(result)](qint64,QImage image){
        result(std::move(image));
    },24000000);
}
}
void DesktopWindow::scheduleChatAnimations(){
    if(chatAnimationUpdatePending)return;
    chatAnimationUpdatePending=true;
    QTimer::singleShot(0,this,[this]{
        chatAnimationUpdatePending=false;
        QList<QPointer<QWidget>> visible;
        if(messages->isVisible() && !isMinimized()){
            auto* viewport=messages->viewport();
            const auto bounds=viewport->rect();
            for(int i=0;i<messages->count();++i){
                auto* item=messages->item(i);
                const auto rowRect=messages->visualItemRect(item);
                if(rowRect.top()>=bounds.bottom()+1)break;
                if(!rowRect.intersects(bounds))continue;
                auto* row=messages->itemWidget(item);
                if(!row)continue;
                for(auto* child:row->findChildren<QPushButton*>("attachmentImage")){
                    auto* preview=static_cast<PreviewButton*>(child);
                    const auto imageRect=QRect(viewport->mapFromGlobal(preview->mapToGlobal(QPoint())),preview->size());
                    if(preview->canAnimate() && preview->isVisibleTo(viewport) && imageRect.intersects(bounds))visible.append(preview);
                }
            }
        }
        for(const auto& previous:animatedChatImages)
            if(previous && !visible.contains(previous))static_cast<PreviewButton*>(previous.data())->setAnimationVisible(false);
        for(const auto& current:visible)
            static_cast<PreviewButton*>(current.data())->setAnimationVisible(true);
        animatedChatImages=std::move(visible);
    });
}
void DesktopWindow::configureMediaSync(){
    api.visibleMedia=[this]{
        QStringList ids;
        for(const auto& item:lastMessages){
            const auto row=item.toObject();auto files=row["attachments"].toArray();
            if(row["attachment"].isObject())files.append(row["attachment"]);
            for(const auto& file:files)ids.append(file.toObject()["id"].toString());
        }
        return ids;
    };
    api.mediaInvalidated=[this](const QStringList& ids){
        for(const auto& id:ids){
            const auto key=api.server.toString()+"/"+selfId+"/api/files/"+id;
            thumbnails.remove(key);imageFiles.remove(key);imageRequests.remove(key);
            if(attachmentViewer && attachmentViewer->property("fileIds").toStringList().contains(id))
                static_cast<AttachmentPage*>(attachmentViewer.data())->dismiss();
        }
        ++messageRevision;loadMessages();
    };
}
void DesktopWindow::loadImage(const QString& route,ImageReady ready){
    const auto key=api.server.toString()+"/"+selfId+route;
    if(auto* existing=imageFiles.object(key)){
        auto file=*existing;
        if(QFileInfo::exists(file->fileName())){if(ready)ready(file);return;}
        imageFiles.remove(key);
    }
    const bool loading=imageRequests.contains(key);
    auto& waiters=imageRequests[key];if(ready)waiters.append(std::move(ready));
    if(loading)return;
    std::shared_ptr<CachedImageFile> file;
    {
        QTemporaryFile temp;
        if(!temp.open()){
            const auto pending=imageRequests.take(key);
            for(const auto& done:pending)done({});
            return;
        }
        file=std::make_shared<CachedImageFile>(temp.fileName());
        temp.setAutoRemove(false);
    }
    api.download(route,file->fileName(),[this,key,file,gen=channelGeneration](QString error){
        if(!imageRequests.contains(key))return;
        auto pending=imageRequests.take(key);
        const auto path=error.isEmpty()?file->fileName():QString();
        if(!path.isEmpty() && gen==channelGeneration)
            imageFiles.insert(key,new std::shared_ptr<CachedImageFile>(file),qMax<qint64>(64,(QFileInfo(path).size()+1023)/1024));
        for(auto& done:pending)done(path.isEmpty()?nullptr:file);
    },20LL*1048576);
}

void DesktopWindow::downloadVideo(const QString& route,const QString& name){
    QString leaf=QFileInfo(QDir::fromNativeSeparators(name)).fileName();
    leaf.replace(QRegularExpression(R"([<>:"/\\|?*\x00-\x1f])"),"_");
    leaf.remove(QRegularExpression("[. ]+$"));
    if(leaf.isEmpty())leaf="video";
    static const QRegularExpression reserved(R"(^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\.|$))",QRegularExpression::CaseInsensitiveOption);
    if(leaf.contains(reserved))leaf.prepend('_');
    QDir dir(downloadDirectory);
    if(downloadDirectory.isEmpty() || !dir.mkpath(".")){note(UiText::CouldNotOpenTheDownloadsFolder());return;}
    auto temp=std::make_shared<QTemporaryDir>(dir.filePath(".nimbo-XXXXXX"));
    if(!temp->isValid()){note(UiText::CouldNotCreateAFileInDownloads());return;}
    const QString source=temp->filePath("video");
    api.download(route,source,[this,temp,dir,leaf,source](QString error){
        if(!error.isEmpty()){note(error);return;}
        const QFileInfo file(leaf);
        const QString suffix=file.suffix().isEmpty()?QString():"."+file.suffix();
        for(int number=0;number<10000;++number){
            const QString candidate=number?file.completeBaseName()+QString(" (%1)").arg(number)+suffix:leaf;
            const QString destination=dir.filePath(candidate);
            if(QFile::exists(destination))continue;
            if(QFile::rename(source,destination)){note(UiText::SavedToDownloads()+candidate);return;}
            if(!QFile::exists(destination))break;
        }
        note(UiText::CouldNotSaveTheVideoToDownloads());
    });
}

void DesktopWindow::attachmentActions(MessageRow& row,QLayout* list,const QJsonObject& file,const QJsonArray& gallery){
    const bool compact=gallery.size()>1;
    const auto boundsFor=[this,compact](int width){
        return ChatAttachment::previewBounds(width,messages->viewport()->height(),chatSplitter->isVisible(),compact);
    };
    const auto name=file.value("name").toString(),ext=QFileInfo(name).suffix().toLower(),route="/api/files/"+QString::fromLatin1(QUrl::toPercentEncoding(file.value("id").toString()));
    auto add=[list](QWidget* card){
        list->addWidget(card);
        list->setAlignment(card,Qt::AlignTop|Qt::AlignLeft);
    };
    auto save=[this,name,route]{auto dest=QFileDialog::getSaveFileName(this,UiText::DownloadAttachment(),QFileInfo(name).fileName());if(!dest.isEmpty())api.download(route,dest,[this](QString e){note(e.isEmpty()?UiText::FileSaved():e);});};
    if(QStringList{"mp3","wav","ogg","oga","flac","m4a"}.contains(ext)){
        const QString key=api.server.toString()+"/"+selfId+route;
        AudioAttachment* audio=nullptr;
        for(auto* existing:messages->findChildren<QWidget*>("audioAttachment",Qt::FindDirectChildrenOnly)){
            auto* candidate=static_cast<AudioAttachment*>(existing);
            if(candidate->key==key){audio=candidate;break;}
        }
        if(!audio){audio=new AudioAttachment(api,name,route,save);audio->key=key;audio->largeOriginal=file["size"].toInteger()>20LL*1048576;}
        row.actionAnchor=audio;
        add(audio);audio->show();return;
    }
    int index=0;while(index<gallery.size()&&gallery[index].toObject()["id"]!=file["id"])++index;
    auto enlarge=[this,gallery,index]{viewAttachments(gallery,index);};
    if(ChatAttachment::isVideo(ext)){
        const QString key=api.server.toString()+"/"+selfId+route;
        VideoAttachment* video=nullptr;
        for(auto* child:messages->findChildren<QWidget*>("videoAttachment",Qt::FindDirectChildrenOnly)){
            auto* candidate=static_cast<VideoAttachment*>(child);
            if(candidate->key==key){video=candidate;break;}
        }
        if(!video){video=new VideoAttachment(api,route,name,compact);video->key=key;video->largeOriginal=file["size"].toInteger()>20LL*1048576;}
        video->download=[this,route,name]{downloadVideo(route,name);};video->enlarge=enlarge;
        row.actionAnchor=video;
        video->geometryChanged=[this]{relayoutChat();};
        row.fitAttachments.append([video=QPointer<VideoAttachment>(video),boundsFor](int width){if(video)video->fitBounds(boundsFor(width));});
        add(video);video->show();return;
    }
    auto* open=new PreviewButton;open->setAccessibleName(UiText::Open()+name);open->setText(name+"    "+QLocale().formattedDataSize(file.value("size").toInteger()));
    row.actionAnchor=open;
    open->setIcon(Ui::icon("paperclip"));open->setCursor(Qt::PointingHandCursor);open->setMinimumHeight(42);open->setMaximumWidth(480);
    open->setObjectName("attachmentFile");
    open->setStyleSheet("QPushButton#attachmentFile{background:#191919;border:0;border-radius:10px;text-align:left;padding:8px 12px;font-size:12px} QPushButton#attachmentFile:hover{background:#242424}");
    add(open);
    if(ChatAttachment::isImage(ext)){
        open->setObjectName("attachmentImage");
        if(ext=="webp" && file["size"].toInteger()<=20LL*1048576){
            open->loadWebp=[this,open,route]{
                if(open->webpLoading)return;
                open->webpLoading=true;
                loadImage(route,[guard=QPointer<PreviewButton>(open)](const auto& file){if(guard)guard->animateWebp(file);});
            };
        }
        open->setStyleSheet("QPushButton#attachmentImage{background:#191919;border:0;border-radius:10px;text-align:left;padding:8px 12px;font-size:12px}");
        row.fitAttachments.append([open,boundsFor](int width){open->fitBounds(boundsFor(width));});
        open->fitBounds(boundsFor(messages->viewport()->width()-58));
        const auto key=api.server.toString()+"/"+selfId+route;
        auto show=[this,open](QPixmap pix){
            const auto old=open->size();
            open->setText({});open->preview=std::move(pix);open->fitBounds(open->bounds);open->update();
            open->setProperty("posterReady",true);
            if(old!=open->size() && open->isVisible())relayoutChat();
            if(open->canAnimate())scheduleChatAnimations();
        };
        if(const auto* cached=thumbnails.object(key))show(*cached);
        else open->loadOnPaint=[this,key,open,show,route,ext,large=file["size"].toInteger()>20LL*1048576]{
            if(const auto* cached=thumbnails.object(key)){show(*cached);return;}
            const auto thumbPath=api.posterPath(route);
            if(!thumbPath.isEmpty()){
                QImageReader saved(thumbPath,"PNG");auto size=saved.size();
                if(size.isValid() && size.width()<=1440 && size.height()<=840){
                    const auto pix=QPixmap::fromImage(saved.read());
                    if(!pix.isNull()){thumbnails.insert(key,new QPixmap(pix),qMax(1,pix.width()*pix.height()*4/1024));show(pix);return;}
                }
            }
            if(large)return;
            loadImage(route,[this,key,guard=QPointer<PreviewButton>(open),show,route,ext,gen=channelGeneration](const auto& file){
                if(!guard || !file || gen!=channelGeneration)return;
                const auto pixels=chatSplitter->isVisible()?QSize(1280,800):QSize(480,280)*qBound(1.,guard->devicePixelRatioF(),3.);
                readImage(guard,ext,file,pixels,[this,key,show,route,gen](QImage image){
                    if(image.isNull() || gen!=channelGeneration)return;
                    const auto target=api.posterPath(route);
                    if(!target.isEmpty()){
                        QSaveFile out(target);
                        if(out.open(QIODevice::WriteOnly) && image.save(&out,"PNG") && out.commit())api.trimMedia();
                    }
                    auto pix=QPixmap::fromImage(std::move(image));
                    thumbnails.insert(key,new QPixmap(pix),qMax(1,pix.width()*pix.height()*4/1024));show(pix);
                });
            });
        };
    }else{
        open->setText({});open->setIcon({});open->setAccessibleName(UiText::Download()+name);
        auto fit=[open](int width){const int target=qBound(1,width,480);if(open->minimumWidth()!=target)open->setFixedSize(target,58);};
        fit(messages->viewport()->width()-58);row.fitAttachments.append(fit);
        open->setStyleSheet("QPushButton#attachmentFile{background:#242424;border:0;border-radius:12px;padding:0} QPushButton#attachmentFile:hover{background:#303030}");
        auto* content=new QHBoxLayout(open);content->setContentsMargins(12,8,12,8);content->setSpacing(12);
        auto* mark=Ui::text("");mark->setPixmap(Ui::icon("download").pixmap(18,18));content->addWidget(mark);
        auto* meta=new QVBoxLayout;meta->setSpacing(3);meta->setAlignment(Qt::AlignVCenter);content->addLayout(meta,1);
        meta->addWidget(Ui::text(name,"font-weight:500;font-size:13px"));meta->addWidget(Ui::text(QString::number(file["size"].toDouble()/1024.,'f',1)+' '+QString::fromUtf8(UiText::Kb()),"font-size:10px;color:#999"));
        content->addWidget(Ui::text(UiText::Download2(),"font-size:10px;color:#8fc4f5"));connect(open,&QPushButton::clicked,open,save);return;
    }
    auto* dl=Ui::action("download",UiText::DownloadAttachment());
    dl->setParent(open);open->tool=dl;open->positionTool();
    dl->setObjectName("attachmentImageDownload");
    dl->setStyleSheet("QPushButton#attachmentImageDownload{background:#171717;border:0;border-radius:9px;padding:0;text-align:center}"
                      "QPushButton#attachmentImageDownload:hover,QPushButton#attachmentImageDownload:focus{background:#303030}");
    dl->hide();connect(dl,&QPushButton::clicked,dl,save);
    connect(open,&QPushButton::clicked,open,enlarge);
}

void DesktopWindow::viewAttachments(QJsonArray files,int index){
    if(index<0||index>=files.size())return;
    if(attachmentViewer)return;
    auto* viewer=new AttachmentPage(pages);
    attachmentViewer=viewer;
    QStringList ids;for(auto f:files)ids.append(f.toObject()["id"].toString());viewer->setProperty("fileIds",ids);
    viewer->setObjectName("attachmentViewer");
    auto* origin=pages->currentWidget();
    const QPointer<QWidget> focus=QApplication::focusWidget();
    pages->addWidget(viewer);
    pages->setCurrentWidget(viewer);
    auto dismiss=[this,viewer,origin,focus]{
        if(attachmentViewer!=viewer)return;
        attachmentViewer=nullptr;
        pages->setCurrentWidget(origin);
        pages->removeWidget(viewer);
        viewer->deleteLater();
        if(focus && focus->isVisible())focus->setFocus();
    };
    auto selection=std::make_shared<int>(index);
    viewer->dismiss=dismiss;
    viewer->setStyleSheet("QWidget#attachmentViewer{background:#080808} QPushButton{background:#202020;border:0;border-radius:10px}");
    auto* layout=new QVBoxLayout(viewer);layout->setContentsMargins(12,12,12,12);
    auto* header=new QHBoxLayout;auto* name=Ui::text("");auto* count=Ui::text("","color:#aaa");
    header->addWidget(name);header->addWidget(count);header->addStretch();
    auto* close=Ui::action("close",UiText::CloseViewer());header->addWidget(close);layout->addLayout(header);
    connect(close,&QPushButton::clicked,viewer,dismiss);
    auto* content=new QHBoxLayout;layout->addLayout(content,1);
    auto* previous=Ui::action("back",UiText::PreviousAttachment());content->addWidget(previous);
    auto* center=new QVBoxLayout;content->addLayout(center,1);
    auto* next=Ui::action("arrow",UiText::NextAttachment());content->addWidget(next);
    auto* download=Ui::action("download",UiText::DownloadFile());layout->addWidget(download,0,Qt::AlignRight);
    auto save=[this,files,selection]{
        const auto file=files[*selection].toObject();
        auto destination=QFileDialog::getSaveFileName(this,UiText::DownloadAttachment(),QFileInfo(file["name"].toString()).fileName());
        if(!destination.isEmpty())api.download("/api/files/"+QString::fromLatin1(QUrl::toPercentEncoding(file["id"].toString())),destination,[this](QString err){note(err);});
    };
    connect(download,&QPushButton::clicked,viewer,save);
    auto render=[=,this](bool playSelected=false){
        const int index=*selection;
        while(auto* item=center->takeAt(0)){delete item->widget();delete item;}
        auto file=files[index].toObject();
        const QString filename=file["name"].toString(),ext=QFileInfo(filename).suffix().toLower();
        const QString path="/api/files/"+QString::fromLatin1(QUrl::toPercentEncoding(file["id"].toString()));
        const bool video=ChatAttachment::isVideo(ext);
        name->setText(filename);count->setText(files.size()>1?QString("%1 / %2").arg(index+1).arg(files.size()):QString());
        previous->setVisible(index>0);next->setVisible(index+1<files.size());download->setVisible(!video);
        if(video){
            auto* card=new VideoAttachment(api,path,filename,false,true);card->largeOriginal=file["size"].toInteger()>20LL*1048576;card->download=[this,path,filename]{downloadVideo(path,filename);};center->addWidget(card,1);
            if(playSelected)card->requestPlay();
            return;
        }
        auto* preview=new GalleryImage;preview->setText(UiText::Loading());preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Ignored);preview->setAlignment(Qt::AlignCenter);center->addWidget(preview,1);
        const QSize displayLimit=(viewer->size()-QSize(110,110)).expandedTo(QSize(1,1));
        if(const auto* thumbnail=thumbnails.object(api.server.toString()+"/"+selfId+path))preview->setPixmap(*thumbnail);
        auto display=[guard=QPointer<GalleryImage>(preview),displayLimit,ext](const std::shared_ptr<QFile>& file){
            if(!guard)return;
            if(file && (ext=="webp" || ext=="gif")){
                QImageReader reader(file->fileName());
                const auto size=reader.size();
                if(boundedImage(size) && reader.supportsAnimation() && reader.imageCount()!=1){
                    guard->animate(file->fileName(),size.scaled(displayLimit,Qt::KeepAspectRatio),file);
                    return;
                }
            }
            readImage(guard,ext,file,displayLimit,[guard](QImage image){
                if(!guard)return;
                if(image.isNull()){if(guard->pixmap().isNull())guard->setText(UiText::CouldNotOpenTheImage());return;}
                guard->setPixmap(QPixmap::fromImage(image));
            });
        };
        if(file["size"].toInteger()>20LL*1048576){
            auto temp=std::make_shared<QTemporaryDir>();
            if(temp->isValid()){const auto original=std::shared_ptr<QFile>(new QFile(temp->filePath("original")),[temp](QFile* file){delete file;});
                api.download(path,original->fileName(),[display,original](QString err){display(err.isEmpty()?original:nullptr);},1536LL*1048576,preview);}
            else display({});
        }else loadImage(path,display);
        for(int neighbor:{index-1,index+1}){
            if(neighbor<0 || neighbor>=files.size())continue;
            const auto adjacent=files[neighbor].toObject();
            if(adjacent["size"].toInteger()<=20LL*1048576 && ChatAttachment::isImage(QFileInfo(adjacent["name"].toString()).suffix().toLower()))
                loadImage("/api/files/"+QString::fromLatin1(QUrl::toPercentEncoding(adjacent["id"].toString())));
        }
    };
    auto step=[files,selection,render](int delta){const int to=*selection+delta;if(to>=0&&to<files.size()){*selection=to;render();}};
    connect(previous,&QPushButton::clicked,viewer,[step]{step(-1);});
    connect(next,&QPushButton::clicked,viewer,[step]{step(1);});
    for(int delta:{-1,1}){
        auto* shortcut=new QShortcut(delta<0?Qt::Key_Left:Qt::Key_Right,viewer);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut,&QShortcut::activated,viewer,[step,delta]{step(delta);});
    }
    render(files.size()>1);close->setFocus();
}
