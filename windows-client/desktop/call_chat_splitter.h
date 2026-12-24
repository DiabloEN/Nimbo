#pragma once

#include "call_gallery.h"
#include "interface_text.h"
#include <QBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QWidget>

// The handle occupies the existing gallery gutter. Only a user gesture commits
// a preference; temporary constraints from the roster and dock are reversible.
class CallChatSplitter final : public QWidget {
public:
    static constexpr int minChat=280;
    CallChatSplitter(QWidget* room,QBoxLayout* columns,QWidget* stage,QWidget* chat,const QString& directory)
        :QWidget(room),columns(columns),stage(stage),chat(chat),settingsFile(directory+"/desktop.ini"){
        setObjectName("callChatSplitter");
        setFixedWidth(CallGallery::gutter);
        setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Expanding);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::SplitHCursor);
        setAccessibleName(UiText::RoomChatWidth());
        setToolTip(UiText::RoomChatWidthHint());
        setAccessibleDescription(toolTip());
        setAttribute(Qt::WA_Hover);
        setStyleSheet("QWidget#callChatSplitter{background:transparent}");
        preferred=QSettings(settingsFile,QSettings::IniFormat).value(setting,0).toInt();
        room->installEventFilter(this);
        hide();
    }
    void configure(bool enabled){
        split=enabled;
        applyWidth();
    }
    void applyWidth(){
        const int width=parentWidget()->width();
        const int floor=qMax(360,stage->minimumSizeHint().width());
        const int available=width-CallGallery::gutter-floor;
        const bool stacked=split && (window()->width()<=800 || available<minChat);
        const bool horizontal=split && !stacked;
        const auto next=stacked?Stacked:horizontal?SideBySide:Single;
        if(mode!=next){
            mode=next;
            columns->setDirection(stacked?QBoxLayout::TopToBottom:QBoxLayout::LeftToRight);
            columns->setSpacing(stacked?CallGallery::gutter:0);
            columns->setStretch(0,stacked?3:1);
            columns->setStretch(2,stacked?2:1);
            setVisible(horizontal);
            if(!horizontal){
                chat->setMinimumWidth(0);
                chat->setMaximumWidth(QWIDGETSIZE_MAX);
            }
        }
        if(!horizontal)return;
        maxChat=available;
        const int normal=qMax(304,qMin(410,qRound(window()->width()*.24))-CallGallery::gutter);
        const auto value=qBound(minChat,preferred>0?preferred:normal,maxChat);
        if(chat->minimumWidth()!=value || chat->maximumWidth()!=value)chat->setFixedWidth(value);
    }
protected:
    bool eventFilter(QObject* watched,QEvent* e) override {
        if(watched==parentWidget() && (e->type()==QEvent::Resize || e->type()==QEvent::LayoutRequest))applyWidth();
        return false;
    }
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(dragging?QColor("#bdbdbd"):hasFocus()||underMouse()?QColor("#929292"):QColor("#484848"));
        painter.drawRoundedRect(QRectF((width()-3)/2.,(height()-44)/2.,3,44),1.5,1.5);
    }
    void mousePressEvent(QMouseEvent* e) override {
        if(e->button()!=Qt::LeftButton){e->ignore();return;}
        startX=e->globalPosition().x();startWidth=chat->width();previous=preferred;
        dragging=true;
        update();
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if(!dragging)return;
        preferred=qBound(minChat,startWidth+qRound(startX-e->globalPosition().x()),maxChat);
        applyWidth();
        e->accept();
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if(!dragging || e->button()!=Qt::LeftButton)return;
        mouseMoveEvent(e);
        dragging=false;
        if(preferred!=startWidth)save();
        else preferred=previous;
        update();
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if(e->button()==Qt::LeftButton){reset();e->accept();}
    }
    void keyPressEvent(QKeyEvent* e) override {
        if(e->key()==Qt::Key_Left || e->key()==Qt::Key_Right){
            preferred=qBound(minChat,chat->width()+(e->key()==Qt::Key_Left?16:-16),maxChat);
            applyWidth();save();e->accept();
        }else if(e->key()==Qt::Key_Return || e->key()==Qt::Key_Enter){
            reset();e->accept();
        }else QWidget::keyPressEvent(e);
    }
    void hideEvent(QHideEvent* e) override {
        if(dragging){dragging=false;preferred=previous;}
        QWidget::hideEvent(e);
    }
private:
    void save(){
        QSettings settings(settingsFile,QSettings::IniFormat);
        if(preferred>0)settings.setValue(setting,preferred);
        else settings.remove(setting);
    }
    void reset(){
        dragging=false;preferred=0;
        applyWidth();save();update();
    }
    static constexpr auto setting="voiceChatWidth";
    enum Mode { Single,Stacked,SideBySide } mode=Single;
    QBoxLayout* columns;
    QWidget *stage,*chat;
    QString settingsFile;
    int preferred=0,maxChat=minChat,startWidth=0,previous=0;
    qreal startX=0;
    bool dragging=false,split=false;
};
