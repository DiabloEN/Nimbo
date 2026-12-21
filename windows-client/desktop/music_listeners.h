#pragma once

#include "interface_text.h"
#include "ui.h"
#include <QPointer>
#include <algorithm>

class MusicListenersStrip final : public QWidget {
public:
    struct Listener {
        QString id, name;
        QPixmap photo;
    };

    explicit MusicListenersStrip(QWidget* parent=nullptr,bool viewers=false):QWidget(parent),viewers_(viewers){
        setObjectName(viewers?"screenViewersStrip":"musicListenersStrip");
        icon_=new QLabel(this);
        if(viewers){
            QPixmap eye(32,32);eye.fill(Qt::transparent);
            QPainter p(&eye);p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(QColor("#ededed"),2.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            QPainterPath lens;lens.moveTo(2,16);lens.cubicTo(8,3,24,3,30,16);
            lens.cubicTo(24,29,8,29,2,16);p.drawPath(lens);p.drawEllipse(QPoint(16,16),4,4);
            p.end();eye.setDevicePixelRatio(2);icon_->setPixmap(eye);
        }else icon_->setPixmap(Ui::icon("headphones").pixmap(16,16));
        icon_->setAlignment(Qt::AlignCenter);
        icon_->setFixedSize(20,24);
        overflow_=new QPushButton(this);
        overflow_->setObjectName("musicListenersOverflow");
        overflow_->setFocusPolicy(Qt::StrongFocus);
        overflow_->setFixedSize(overflowWidth,avatarSize);
        overflow_->setStyleSheet("QPushButton{border:0;border-radius:12px;background:#282828;color:#eee;"
                                 "font-size:11px;padding:0}"
                                 "QPushButton:hover,QPushButton:focus{background:#393939}"
                                 "QPushButton:pressed{background:#454545}");
        overflow_->setCursor(Qt::PointingHandCursor);
        overflow_->installEventFilter(this);
        connect(overflow_,&QPushButton::clicked,this,[this]{showOverflow();});
        dismiss_.setSingleShot(true);
        dismiss_.setInterval(160);
        connect(&dismiss_,&QTimer::timeout,this,[this]{hideOverflow();});
        syncLayout();
    }

    void setListeners(QList<Listener> listeners){
        if(std::equal(listeners_.cbegin(),listeners_.cend(),listeners.cbegin(),listeners.cend(),[](const auto& a,const auto& b){
            return a.id==b.id && a.name==b.name && a.photo.cacheKey()==b.photo.cacheKey();
        }))return;
        listeners_=std::move(listeners);
        syncLayout();
    }

protected:
    void resizeEvent(QResizeEvent*) override{syncLayout();}
    void hideEvent(QHideEvent*) override{hideOverflow();hideNickname();}
    bool eventFilter(QObject* object,QEvent* event) override{
        if(object==overflow_ || object==popup_){
            switch(event->type()){
            case QEvent::Enter: case QEvent::FocusIn:
                dismiss_.stop();
                if(object==overflow_){hideNickname();showOverflow();}
                break;
            case QEvent::Leave:
                if(!overflow_->hasFocus())dismiss_.start();
                break;
            case QEvent::FocusOut:
                if(!overflow_->underMouse() && (!popup_ || !popup_->underMouse()))dismiss_.start();
                break;
            case QEvent::KeyPress:{
                const auto key=static_cast<QKeyEvent*>(event)->key();
                if(key==Qt::Key_Escape && popup_){hideOverflow();return true;}
                if(scroll_ && (key==Qt::Key_Up || key==Qt::Key_Down)){
                    auto* bar=scroll_->verticalScrollBar();
                    bar->setValue(bar->value()+(key==Qt::Key_Down?24:-24));return true;
                }
                break;
            }
            default: break;
            }
        }else{
            auto* button=static_cast<QWidget*>(object);
            switch(event->type()){
            case QEvent::Enter: case QEvent::FocusIn:
                hideOverflow();showNickname(button);break;
            case QEvent::Leave: case QEvent::FocusOut: case QEvent::Hide:
                if(nicknameAnchor_==button)hideNickname();
                break;
            case QEvent::KeyPress:
                if(nicknameAnchor_==button && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape){
                    hideNickname();return true;
                }
                break;
            default: break;
            }
        }
        return QWidget::eventFilter(object,event);
    }

private:
    static constexpr int avatarSize=24,avatarStep=18,overflowWidth=36,gap=5;
    class AvatarButton final : public QPushButton {
    public:
        AvatarButton(const QString& id,QWidget* parent):QPushButton(parent),id(id){
            setObjectName("musicListenerAvatar");
            setProperty("listenerId",id);
            setFocusPolicy(Qt::StrongFocus);
            setFixedSize(avatarSize,avatarSize);
            setMask(QRegion(rect(),QRegion::Ellipse));
            setCursor(Qt::PointingHandCursor);
        }
        void setListener(const Listener& listener){
            if(name_==listener.name && photoKey_==listener.photo.cacheKey() && !photo_.isNull())return;
            name_=listener.name;photoKey_=listener.photo.cacheKey();
            setAccessibleName(name_);
            photo_=Ui::avatar(name_,listener.photo,avatarSize);
            update();
        }
        const QString id;
    protected:
        void paintEvent(QPaintEvent*) override{
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.drawPixmap(rect(),photo_);
            if(hasFocus()){
                painter.setPen(Qt::NoPen);painter.setBrush(QColor(255,255,255,42));
                painter.drawEllipse(rect());
            }
        }
    private:
        QString name_;
        qint64 photoKey_=0;
        QPixmap photo_;
    };

    static int avatarSpan(int count){return count?avatarSize+(count-1)*avatarStep:0;}

    void syncLayout(){
        const bool showingPopup=popup_;
        hideOverflow();
        icon_->move(0,(height()-icon_->height())/2);
        const QString group=viewers_?UiText::ScreenViewers():UiText::MusicListeners();
        setAccessibleName(group+QStringLiteral(" · ")+QString::number(listeners_.size()));
        icon_->setToolTip(!viewers_ && listeners_.isEmpty()?QString(UiText::MusicNobodyListening()):group);
        const int left=icon_->width()+gap;
        const int room=qMax(0,width()-left);
        const int count=listeners_.size();
        visibleCount_=count;
        if(avatarSpan(count)>room){
            const int available=room-overflowWidth-gap;
            visibleCount_=available<avatarSize?0:qMin(count-1,1+(available-avatarSize)/avatarStep);
        }
        const int hidden=count-visibleCount_;
        const int span=avatarSpan(visibleCount_);
        const int y=(height()-avatarSize)/2;
        QList<AvatarButton*> shown;
        for(int i=0;i<visibleCount_;++i){
            const auto& listener=listeners_[i];
            auto it=std::find_if(avatars_.begin(),avatars_.end(),[&](const auto* button){return button->id==listener.id;});
            AvatarButton* button=nullptr;
            if(it==avatars_.end()){
                button=new AvatarButton(listener.id,this);
                button->installEventFilter(this);
            }else{
                button=*it;avatars_.erase(it);
            }
            button->setListener(listener);
            button->move(left+i*avatarStep,y);
            button->show();button->raise();shown.append(button);
        }
        const bool lostFocus=std::any_of(avatars_.cbegin(),avatars_.cend(),[](const auto* avatar){return avatar->hasFocus();});
        for(auto* avatar:avatars_){avatar->hide();avatar->deleteLater();}
        avatars_=std::move(shown);
        overflow_->setVisible(hidden>0);
        if(hidden){
            overflow_->setText(QStringLiteral("+")+QString::number(hidden));
            overflow_->setAccessibleName(group+QStringLiteral(" ")+overflow_->text());
            overflow_->move(left+span+(span?gap:0),y);
            overflow_->raise();
        }
        for(int i=1;i<avatars_.size();++i)QWidget::setTabOrder(avatars_[i-1],avatars_[i]);
        if(hidden && !avatars_.isEmpty())QWidget::setTabOrder(avatars_.last(),overflow_);
        if(lostFocus && hidden)overflow_->setFocus();
        else if(showingPopup && hidden && (overflow_->hasFocus() || overflow_->underMouse()))showOverflow();
        if(nicknameAnchor_ && nicknameAnchor_->isVisible())showNickname(nicknameAnchor_);
    }

    void showNickname(QWidget* avatar){
        if(!nickname_){
            nickname_=new QLabel(this,Qt::ToolTip|Qt::FramelessWindowHint|Qt::WindowTransparentForInput);
            nickname_->setObjectName("musicListenerNickname");
            nickname_->setAttribute(Qt::WA_ShowWithoutActivating);
            nickname_->setTextFormat(Qt::PlainText);
            nickname_->setWordWrap(true);
            nickname_->setContentsMargins(8,4,8,4);
            nickname_->setStyleSheet("QLabel{background:#222;border:0;border-radius:8px;color:#ededed;font-size:12px}");
        }
        nicknameAnchor_=avatar;
        nickname_->setText(avatar->accessibleName());
        nickname_->ensurePolished();
        const auto anchor=avatar->mapToGlobal(QPoint(0,avatar->height()+4));
        const auto* screen=avatar->screen();
        const QRect bounds=screen?screen->availableGeometry():QRect(anchor,QSize(240,240));
        const int width=qMin(qMin(240,bounds.width()),nickname_->fontMetrics().horizontalAdvance(nickname_->text())+16);
        nickname_->resize(width,qMin(bounds.height(),qMax(nickname_->fontMetrics().height()+8,nickname_->heightForWidth(width))));
        QPainterPath outline;outline.addRoundedRect(nickname_->rect(),8,8);
        nickname_->setMask(QRegion(outline.toFillPolygon().toPolygon()));
        const int bottom=anchor.y()+nickname_->height()-1;
        const int top=bottom>bounds.bottom()?anchor.y()-avatar->height()-8-nickname_->height():anchor.y();
        nickname_->move(qBound(bounds.left(),anchor.x(),bounds.right()-width+1),
                        qBound(bounds.top(),top,bounds.bottom()-nickname_->height()+1));
        nickname_->show();
    }

    void hideNickname(){
        nicknameAnchor_.clear();
        if(nickname_)nickname_->hide();
    }

    void showOverflow(){
        if(popup_ || visibleCount_>=listeners_.size() || !overflow_->isVisible())return;
        auto* panel=new QFrame(this,Qt::ToolTip|Qt::FramelessWindowHint);
        panel->setObjectName("musicListenersPopup");
        panel->setAttribute(Qt::WA_ShowWithoutActivating);
        panel->setStyleSheet("QFrame#musicListenersPopup{background:#222;border:0;border-radius:10px}"
                             "QScrollArea{background:transparent;border:0} QLabel{background:transparent;color:#ededed;font-size:12px}");
        panel->installEventFilter(this);
        auto* layout=new QVBoxLayout(panel);layout->setContentsMargins(10,6,10,6);
        auto* list=new QWidget;
        list->setStyleSheet("background:transparent");
        auto* rows=new QVBoxLayout(list);rows->setContentsMargins(0,0,0,0);rows->setSpacing(2);
        int contentWidth=100;
        for(int i=visibleCount_;i<listeners_.size();++i){
            auto* label=Ui::text(listeners_[i].name);
            label->setTextFormat(Qt::PlainText);label->setWordWrap(true);
            rows->addWidget(label);
            contentWidth=qMax(contentWidth,qMin(220,label->fontMetrics().horizontalAdvance(label->text())+2));
        }
        scroll_=new QScrollArea(panel);
        scroll_->setWidgetResizable(true);scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll_->viewport()->setStyleSheet("background:transparent");
        scroll_->setWidget(list);
        layout->addWidget(scroll_);
        const auto anchor=overflow_->mapToGlobal(QPoint(overflow_->width(),overflow_->height()+5));
        const auto* screen=overflow_->screen();
        const QRect bounds=screen?screen->availableGeometry():QRect(anchor-QPoint(250,0),QSize(250,250));
        const int wide=qMin(bounds.width(),contentWidth+34);
        const int below=qMax(0,bounds.bottom()-anchor.y()+1);
        const int above=qMax(0,anchor.y()-overflow_->height()-10-bounds.top());
        const bool upwards=below<80 && above>below;
        const int room=upwards?above:below;
        const int tall=qMin(qMax(24,room),qMin(170,rows->sizeHint().height()+12));
        panel->resize(wide,tall);
        QPainterPath outline;outline.addRoundedRect(panel->rect(),10,10);
        panel->setMask(QRegion(outline.toFillPolygon().toPolygon()));
        panel->move(qBound(bounds.left(),anchor.x()-wide,bounds.right()-wide+1),
                    upwards?anchor.y()-overflow_->height()-10-tall:anchor.y());
        popup_=panel;panel->show();
    }

    void hideOverflow(){
        dismiss_.stop();
        if(!popup_)return;
        auto* panel=popup_.data();
        popup_.clear();scroll_.clear();
        panel->hide();panel->deleteLater();
    }

    const bool viewers_;
    QList<Listener> listeners_;
    QList<AvatarButton*> avatars_;
    QLabel* icon_;
    QPushButton* overflow_;
    QLabel* nickname_=nullptr;
    QPointer<QWidget> nicknameAnchor_;
    QPointer<QFrame> popup_;
    QPointer<QScrollArea> scroll_;
    QTimer dismiss_;
    int visibleCount_=0;
};
