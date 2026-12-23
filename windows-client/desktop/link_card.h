#pragma once
#include "interface_text.h"
#include "api.h"
#include "message_text.h"
#include "server_links.h"
#include "youtube_surface.h"
#include <QHostAddress>
#include <QTextLayout>
#include <QtWidgets>

class LinkCard final : public QPushButton {
public:
    enum class Kind {None,Local,External};
    static QList<QPair<QString,QUrl>> allLinks(const QString& text){
        QList<QPair<QString,QUrl>> result;QSet<QByteArray> seen;
        for(const auto& link:MessageText::findLinks(text)){
            const auto key=link.url.toEncoded();if(seen.contains(key))continue;
            seen.insert(key);result.append({link.source,link.url});
        }
        return result;
    }
    static QPair<QString,QUrl> firstLink(const QString& text){
        const auto links=allLinks(text);return links.isEmpty()?QPair<QString,QUrl>{}:links.first();
    }
    static Kind kind(const QPair<QString,QUrl>& link,const QUrl& server){
        const auto& url=link.second;
        if(!url.isValid()||!url.userInfo().isEmpty()||url.host().isEmpty())return Kind::None;
        if(const auto local=ServerLinks::read(link.first))
            return local->shortPath&&local->origin!=server?Kind::None:Kind::Local;
        if(ServerLinks::possibleShortInvitation(url))return Kind::None;
        const auto fragment=url.fragment(QUrl::FullyDecoded);
        if(fragment.startsWith("/i/",Qt::CaseInsensitive)||fragment.contains('=')||fragment.size()>80)return Kind::None;
        static const QSet<QString> protectedParts{"api","invite","invitation","invitations","connect","enroll","auth","login","signin",
            "oauth","oauth2","authorize","callback","session","sessions","reset","reset-password","magic-link","token","tokens","password","verify","verification","recovery"};
        for(const auto& part:{url.path(QUrl::FullyDecoded),fragment}){
            for(const auto& segment:part.toLower().split('/',Qt::SkipEmptyParts))
                if(protectedParts.contains(segment.section('?',0,0)))return Kind::None;
        }
        static const QStringList secretParts{"token","password","secret","session","credential","signature","apikey","authorization","passwd","jwt"};
        static const QSet<QString> secretKeys{"auth","key","code","sig","ticket","sso","state","nonce","invite"};
        for(const auto& item:QUrlQuery(url).queryItems(QUrl::FullyDecoded)){
            auto key=item.first.toLower();key.remove('-').remove('_').remove('.');
            if(secretKeys.contains(key)||key.startsWith("xamz")||key.startsWith("xgoog"))return Kind::None;
            for(const auto& secret:secretParts)if(key.contains(secret))return Kind::None;
        }
        const auto localOrigin=DesktopProfile::origin(url.adjusted(QUrl::RemovePath|QUrl::RemoveQuery|QUrl::RemoveFragment).toString());
        if(!server.isEmpty()&&localOrigin==server)
            return !url.hasQuery()&&!url.hasFragment()&&(url.path().isEmpty()||url.path()=="/")?Kind::Local:Kind::None;
        auto host=url.host().toLower();if(host.endsWith('.'))host.chop(1);QHostAddress address;
        if(address.setAddress(host)){
            if(!address.isGlobal()||address.isPrivateUse()||address.isLoopback()||address.isLinkLocal()||address.isMulticast())return Kind::None;
        }else if(!host.contains('.')||host.endsWith(".local")||host.endsWith(".localhost")||host.endsWith(".internal")||host.endsWith(".lan"))return Kind::None;
        return Kind::External;
    }
    static QString fallbackTitle(const QUrl& url){
        const auto parts=url.path(QUrl::FullyDecoded).split('/',Qt::SkipEmptyParts);
        static const QRegularExpression suffix(QStringLiteral("\\.[a-zA-Z]{2,5}$"));
        static const QRegularExpression trailingId(QStringLiteral("[_-][0-9]{6,}$"));
        static const QRegularExpression opaque(QStringLiteral("^[A-Za-z0-9_-]{24,}$"));
        static const QRegularExpression hex(QStringLiteral("^[a-fA-F0-9-]{24,}$"));
        static const QRegularExpression letter(QStringLiteral("[\\p{L}]"));
        static const QRegularExpression controls(QStringLiteral("[\\p{Cc}\\p{Cf}]"));
        for(int i=parts.size()-1;i>=0;--i){
            auto title=parts[i];title.remove(controls).remove(suffix).remove(trailingId);
            if(hex.match(title).hasMatch()||(opaque.match(title).hasMatch()&&title.count('-')+title.count('_')<=1)||title.size()>180)continue;
            title.replace('_',' ');title.replace('-',' ');title=title.simplified();
            if(letter.match(title).hasMatch()){title[0]=title.at(0).toUpper();return title.left(140);}
        }
        return url.host();
    }
    static QString videoId(const QUrl& url){
        auto parts=url.path().split('/',Qt::SkipEmptyParts);
        QString id;
        if(url.host()=="youtu.be")id=parts.value(0);
        else if(QStringList{"youtube.com","www.youtube.com","m.youtube.com"}.contains(url.host())){
            if(url.path()=="/watch")id=QUrlQuery(url).queryItemValue("v");
            else if(QStringList{"embed","live","shorts"}.contains(parts.value(0)))id=parts.value(1);
        }
        static const QRegularExpression valid("^[a-zA-Z0-9_-]{11}$");
        return valid.match(id).hasMatch()?id:QString();
    }
    LinkCard(ServerApi& api,QString channel,QString message,const QPair<QString,QUrl>& link,std::function<void()> relayout):
        url(link.second),source(link.first),id(videoId(url)){
        setObjectName("linkPreview");setMaximumWidth(420);setMinimumWidth(0);setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        setFlat(true);setCursor(Qt::PointingHandCursor);setAccessibleName(id.isEmpty()?url.host():UiText::PlayYoutubeVideo());
        const auto type=kind(link,api.server);
        setFixedHeight(id.isEmpty()?68:236);
        if(type==Kind::None){unavailable=true;hide();return;}
        auto* copy=new QAction(UiText::CopyLink(),this);copy->setObjectName("copyOriginalLink");
        copy->setShortcut(QKeySequence::Copy);copy->setShortcutContext(Qt::WidgetShortcut);addAction(copy);
        connect(copy,&QAction::triggered,this,[this]{QApplication::clipboard()->setText(source);});
        setContextMenuPolicy(Qt::ActionsContextMenu);
        if(type==Kind::Local){
            localCard=true;id.clear();
            const auto local=ServerLinks::read(link.first);
            title=local&& !local->code.isEmpty()?UiText::NimboInvitePreview():UiText::NimboServerPreview();
            picture=QIcon(QCoreApplication::applicationDirPath()+"/assets/nimbo.ico").pixmap(72,72);
            setFixedHeight(96);setAccessibleName(title);
            connect(this,&QPushButton::clicked,this,[this]{QDesktopServices::openUrl(url);});
            return;
        }
        title=id.isEmpty()?fallbackTitle(url):QString();site=url.host();
        setProperty("previewTitleFallback",true);
        if(id.isEmpty())refreshAccessibleName();
        const auto encode=[](const QString& value){return QString::fromLatin1(QUrl::toPercentEncoding(value));};
        const auto path="/api/link-preview?url="+encode(link.first)+"&channel="+encode(channel)+"&message="+encode(message);
        auto display=[self=QPointer<LinkCard>(this),relayout](QJsonObject result,bool notify){
                if(!self)return;
                const auto receivedTitle=result["title"].toString().simplified().left(140);
                if(!receivedTitle.isEmpty())self->title=receivedTitle;
                self->setProperty("previewTitleFallback",result["fallback"].toBool()||receivedTitle.isEmpty());
                self->description=result["description"].toString().simplified().left(200);
                self->price=result["price"].toString().simplified().left(40);
                static const QRegularExpression currency(QStringLiteral("[₽$€£¥₴₹₩₺₸]|\\b[A-Z]{3}\\b"));
                if(!currency.match(self->price).hasMatch())self->price.clear();
                const auto siteName=result["siteName"].toString().simplified().left(64);
                if(!siteName.isEmpty()&&siteName.compare(self->url.host(),Qt::CaseInsensitive)!=0)
                    self->site=self->url.host()+" · "+siteName;
                const QString image=result["image"].toString();
                if(image.size()<260000 && (image.startsWith("data:image/jpeg;base64,")||image.startsWith("data:image/png;base64,"))){
                    QByteArray bytes=QByteArray::fromBase64(image.section(',',1).toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
                    QBuffer buffer(&bytes);buffer.open(QIODevice::ReadOnly);
                    QImageReader reader(&buffer);reader.setDecideFormatFromContent(true);reader.setAutoTransform(true);
                    const auto size=reader.size();
                    if(size.isValid() && size.width()<=4096 && size.height()<=4096){
                        reader.setScaledSize(size.scaled(self->id.isEmpty()?QSize(112,80):QSize(420,420),Qt::KeepAspectRatio));
                        const auto decoded=reader.read();if(!decoded.isNull())self->picture=QPixmap::fromImage(decoded);
                    }
                }
                QString imageReason;
                if(self->picture.isNull()){
                    if(!image.isEmpty())imageReason="WIN_PREVIEW_IMAGE_DECODE_FAILED";
                    else{
                        imageReason=result["imageReason"].toString();
                        if(imageReason.isEmpty())imageReason=result["reason"].toString();
                        if(imageReason.isEmpty())imageReason="WIN_PREVIEW_IMAGE_MISSING";
                    }
                }
                self->setProperty("previewImageReason",imageReason);
                if(self->id.isEmpty()){
                    const int height=self->picture.isNull()&&self->description.isEmpty()&&self->price.isEmpty()?68:96;
                    if(self->height()!=height){self->setFixedHeight(height);if(notify&&relayout)relayout();}
                }
                self->refreshAccessibleName();
                self->update();
        };
        const auto cached=api.cachedPreview(path);
        if(!cached.isEmpty())display(cached,false);
        else if(!api.server.isEmpty()&&link.first.size()<=8192&&(url.port(-1)==-1||url.port()==(url.scheme()=="http"?80:443)))
            load=[this,&api,path,display]{api.requestPreview(path,this,[display](QJsonObject result,QString){display(result,true);});};
        connect(this,&QPushButton::clicked,this,[this]{
            if(id.isEmpty()||failed){QDesktopServices::openUrl(url);return;}
            if(player)return;
            player=new YoutubeSurface(this,id,position);
            player->started=[this]{update();};
            player->finished=[this](int time,QString error,QImage still){
                if(!still.isNull())pausedPicture=QPixmap::fromImage(still);
                else if(time==0 && error.isEmpty())pausedPicture={};
                position=time;failed=!error.isEmpty();
                if(failed)setAccessibleName(error);
                stop();update();
            };
            player->setGeometry(rect());
            update();
        });
    }
    void stop(){if(player){delete player;player=nullptr;}}
    void detach(QWidget* parent){moving=true;setParent(parent);}
    void attach(QVBoxLayout* layout){layout->addWidget(this);moving=false;setVisible(!unavailable);if(player)player->trackCard();}
protected:
    void hideEvent(QHideEvent* e) override{if(!moving)stop();QPushButton::hideEvent(e);}
    void resizeEvent(QResizeEvent* e)override{
        QPushButton::resizeEvent(e);
        if(!id.isEmpty())setFixedHeight(qMax(1,qRound(width()*9./16)));
        if(player)player->setGeometry(rect());
    }
    void paintEvent(QPaintEvent*)override{
        if(load){auto request=std::move(load);load={};QTimer::singleShot(0,this,std::move(request));}
        if(id.isEmpty() && title.isEmpty())return;
        QPainter p(this);p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
        QPainterPath clip;clip.addRoundedRect(rect(),13,13);p.setClipPath(clip);
        p.fillRect(rect(),QColor(underMouse()||hasFocus()?"#242424":"#1d1d1d"));p.setPen(Qt::white);
        if(!id.isEmpty()){
            if(!pausedPicture.isNull()){
                p.drawPixmap(rect(),pausedPicture);
            }else if(!picture.isNull()){
                QSize crop=size().scaled(picture.size(),Qt::KeepAspectRatio);
                QRect source(QPoint(),crop);source.moveCenter(picture.rect().center());
                p.drawPixmap(rect(),picture,source);
            }
            if(pausedPicture.isNull()){
                QFont heading=font();heading.setWeight(QFont::DemiBold);p.setFont(heading);
                QLinearGradient shade(0,0,0,34+p.fontMetrics().height());shade.setColorAt(0,QColor(0,0,0,209));shade.setColorAt(1,Qt::transparent);p.fillRect(rect(),shade);
                p.drawText(rect().adjusted(14,12,-14,-12),Qt::AlignTop,p.fontMetrics().elidedText(title.isEmpty()?UiText::YoutubeVideo():title,Qt::ElideRight,qMax(0,width()-28)));
            }
            QRect play(0,0,54,39);play.moveCenter(rect().center());
            p.setBrush(underMouse()||hasFocus()?QColor("#111"):QColor(0,0,0,194));p.setPen(Qt::NoPen);p.drawRoundedRect(play,12,12);
            if(player && player->isHidden()){
                p.setPen(Qt::white);p.drawText(play,Qt::AlignCenter,"…");
            }else{
                QPolygonF triangle;const QPointF c=play.center();triangle<<c+QPointF(-5,-8)<<c+QPointF(8,0)<<c+QPointF(-5,8);
                p.setBrush(Qt::white);p.drawPolygon(triangle);
            }
            p.setPen(Qt::white);
            if(failed)p.drawText(rect().adjusted(8,8,-8,-8),Qt::AlignBottom|Qt::AlignHCenter,UiText::OpenInBrowser());
        }else if(localCard){
            int x=12;if(!picture.isNull()){p.drawPixmap(12,(height()-picture.height())/2,picture);x+=picture.width()+12;}
            p.setPen(QColor("#aaa"));p.drawText(x,23,url.host());p.setPen(Qt::white);
            p.drawText(x,44,fontMetrics().elidedText(title,Qt::ElideRight,qMax(0,width()-x-12)));
        }else paintPreview(p);
    }
private:
    void refreshAccessibleName(){
        if(!id.isEmpty()){setAccessibleName(UiText::PlayVideo()+title);return;}
        QStringList parts{site,title};if(!price.isEmpty())parts.append(price);if(!description.isEmpty())parts.append(description);
        setAccessibleName(parts.join(" · "));
    }
    static int paintLines(QPainter& p,const QString& text,int x,int y,int width,int lines){
        if(text.isEmpty()||width<=0||lines<=0)return y;
        QTextLayout layout(text,p.font());QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);layout.setTextOption(option);layout.beginLayout();
        const auto metrics=p.fontMetrics();
        for(int row=0;row<lines;++row){
            auto line=layout.createLine();if(!line.isValid())break;
            line.setLineWidth(width);
            const auto rest=text.mid(line.textStart());const auto segment=rest.left(line.textLength());
            p.drawText(x,y+metrics.ascent(),row==lines-1?metrics.elidedText(rest,Qt::ElideRight,width):segment);
            y+=metrics.height();
        }
        layout.endLayout();return y;
    }
    void paintPreview(QPainter& p){
        const int padding=10;int textWidth=width()-2*padding;
        if(!picture.isNull()&&textWidth>0){
            const int imageWidth=qMin(qBound(36,width()/3,112),textWidth);
            const QRect photo(width()-padding-imageWidth,padding,imageWidth,height()-2*padding);
            const QSize target=picture.size().scaled(photo.size(),Qt::KeepAspectRatio);
            QRect targetRect(QPoint(),target);targetRect.moveCenter(photo.center());
            p.save();QPainterPath rounded;rounded.addRoundedRect(targetRect,7,7);p.setClipPath(rounded);
            p.drawPixmap(targetRect,picture);p.restore();textWidth-=imageWidth+padding;
        }
        QFont metaFont=font();metaFont.setPixelSize(11);p.setFont(metaFont);p.setPen(QColor("#a4a4a4"));
        int y=padding;
        if(site!=title)y=paintLines(p,site,padding,y,textWidth,1)+2;
        QFont heading=font();heading.setPixelSize(13);heading.setWeight(QFont::DemiBold);p.setFont(heading);p.setPen(QColor("#ededed"));
        y=paintLines(p,title,padding,y,textWidth,2);
        if(!price.isEmpty()){
            QFont cost=heading;cost.setPixelSize(12);p.setFont(cost);p.setPen(QColor("#ededed"));
            y=paintLines(p,price,padding,y+1,textWidth,1);
        }
        p.setFont(metaFont);p.setPen(QColor("#a4a4a4"));
        const int remaining=(height()-padding-y)/qMax(1,p.fontMetrics().height());
        paintLines(p,description,padding,y,textWidth,qMin(2,remaining));
    }
    QUrl url;QString source,id,title,description,price,site;QPixmap picture,pausedPicture;YoutubeSurface* player=nullptr;
    std::function<void()> load;int position=0;bool failed=false,moving=false,unavailable=false,localCard=false;
};
