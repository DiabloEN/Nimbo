#pragma once
#include "interface_text.h"
#include "ui.h"

// The media surface and avatar are painted within the card's rounded clip.
// Child controls overlay them without contributing to the card's size hint.
class VoiceCard final : public QWidget {
public:
    VoiceCard(QSize size,QString name,bool local,bool speaking,bool micOff,QPixmap photo,bool visual,bool screen=false):
        name(std::move(name)),mine(local),speaks(speaking),quiet(micOff),visual(visual),screen(screen){
        setAutoFillBackground(false);setStyleSheet("QWidget#screenCard,QWidget#cameraCard,QWidget#voiceCard{background:transparent}");
        setObjectName(screen?"screenCard":visual?"cameraCard":"voiceCard");
        setFixedSize(size);setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
        if(!visual){originalPortrait=std::move(photo);updatePortrait();}
        setAccessibleName(this->name+(mine?UiText::You():""));setMouseTracking(true);
        state=new QLabel(this);state->setAttribute(Qt::WA_TransparentForMouseEvents);state->setStyleSheet("background:transparent");
        if(quiet)state->setPixmap(Ui::icon("mic-off").pixmap(indicatorSize(),indicatorSize()));
        positionIndicator();state->setVisible(!speaks&&quiet);
        connect(qApp,&QApplication::focusChanged,this,[this]{updateOverlays();});
    }
    void setMicrophone(bool speaking,bool micOff) {
        if(speaks==speaking && quiet==micOff)return;
        speaks=speaking;quiet=micOff;
        if(quiet)state->setPixmap(Ui::icon("mic-off").pixmap(indicatorSize(),indicatorSize()));
        state->setVisible(!speaks&&quiet);
        update();
    }
    void setFrame(const QImage& img){frame=img;update();}
    QRect videoRect() const{return QRect(0,0,width(),screen?qMax(0,height()-screenCaptionHeight()):height());}
    int controlSize() const{return scale()<114?qBound(13,qRound(scale()*.23),26):32;}
    void addOverlay(QPushButton* button,bool always=false){
        button->setParent(this);
        if(screen){
            const int size=qMin(26,screenCaptionHeight());button->setFixedSize(size,size);
            button->setIconSize({qMin(18,size),qMin(18,size)});
            button->move(qMax(0,width()-button->width()-captionMargin()),height()-(screenCaptionHeight()+button->height())/2);
            screenSound=button;
        }else{
            audioButton=button;
            scaleControl(button);button->move(inset(),inset());
        }
        if(always)button->show();else addHover(button,140);
    }
    void addExpand(QPushButton* button){
        expandButton=button;
        button->setParent(this);scaleControl(button);const int margin=screen?inset():qMin(10,inset());
        button->move(qMax(0,width()-button->width()-margin),margin);button->show();
        if(!screen){
            indicatorOffset=button->width()+5;
            positionIndicator();
        }
    }
    void addMusicControls(QWidget* controls){
        controls->setParent(this);
        controls->setStyleSheet(visual?"QWidget#participantMusic,QWidget#musicListenersStrip{background:#151515;border-radius:8px}":"QWidget#participantMusic,QWidget#musicListenersStrip{background:transparent}");
        musicControls=controls;
        positionMusicControls();
        controls->show();
    }
    void addModeration(QPushButton* button) {
        if(!tools){
            tools=new QWidget(this);tools->setAttribute(Qt::WA_StyledBackground);tools->setObjectName("mediaAdminActions");
            tools->setStyleSheet("QWidget#mediaAdminActions{background:rgba(32,32,32,232);border-radius:10px} "
                                 "QPushButton{background:transparent;border:0;border-radius:8px;padding:0} QPushButton:hover{background:#393939}");
            auto* row=new QHBoxLayout(tools);row->setContentsMargins(4,4,4,4);row->setSpacing(4);
            addHover(tools,100);
        }
        scaleControl(button);button->setStyleSheet("QPushButton{padding:0;background:transparent;border:0;border-radius:8px} QPushButton:hover{background:#393939}");
        tools->layout()->addWidget(button);tools->adjustSize();
        tools->move(screen?inset():qMax(0,width()-inset()-tools->width()),qMax(0,height()-tools->height()-(screen?screenCaptionHeight():labelHeight()+musicHeight())));
    }
protected:
    void resizeEvent(QResizeEvent*)override{
        if(!visual)updatePortrait();
        if(quiet && state->width()!=indicatorSize())
            state->setPixmap(Ui::icon("mic-off").pixmap(indicatorSize(),indicatorSize()));
        if(audioButton){scaleControl(audioButton);audioButton->move(inset(),inset());}
        if(expandButton){
            scaleControl(expandButton);
            const int margin=screen?inset():qMin(10,inset());
            expandButton->move(qMax(0,width()-expandButton->width()-margin),margin);
            if(!screen)indicatorOffset=expandButton->width()+5;
        }
        if(screenSound)screenSound->move(qMax(0,width()-screenSound->width()-captionMargin()),
                                        height()-(screenCaptionHeight()+screenSound->height())/2);
        positionIndicator();
        positionMusicControls();
        if(tools){
            for(auto* button:tools->findChildren<QPushButton*>())scaleControl(button);
            tools->adjustSize();
            tools->move(screen?inset():qMax(0,width()-inset()-tools->width()),
                        qMax(0,height()-tools->height()-(screen?screenCaptionHeight():labelHeight()+musicHeight())));
        }
    }
    void enterEvent(QEnterEvent* e)override{QWidget::enterEvent(e);updateOverlays();}
    void leaveEvent(QEvent* e)override{QWidget::leaveEvent(e);updateOverlays();}
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);QPainterPath shape;
        const int radius=qBound(5,qRound(width()*.06),18);shape.addRoundedRect(rect(),radius,radius);
        p.setClipPath(shape);p.fillRect(rect(),QColor(speaks?"#242424":"#151515"));
        if(visual){
            const auto slot=videoRect();p.fillRect(slot,QColor("#050505"));
            if(!frame.isNull()){
                const auto size=frame.size().scaled(slot.size(),Qt::KeepAspectRatio);
                QRect target(QPoint(),size);target.moveCenter(slot.center());
                p.save();if(!screen){p.translate(slot.width(),0);p.scale(-1,1);}p.drawImage(target,frame);p.restore();
            }
        }
        const int gap=scale()<68?1:qBound(2,qRound(scale()*.035),14);
        const int avatarY=qMax(0,(height()-musicHeight()-avatarSize()-gap-labelHeight())/2);
        if(!visual)p.drawPixmap((width()-avatarSize())/2,avatarY,portrait);
        const int labelY=screen?height()-screenCaptionHeight():visual?height()-musicHeight()-labelHeight()-captionPadding():avatarY+avatarSize()+gap;
        if(visual && !screen){
            const QRect gradient(0,qMax(0,labelY-captionPadding()),width(),height()-musicHeight()-qMax(0,labelY-captionPadding()));
            QLinearGradient fade(gradient.topLeft(),gradient.bottomLeft());fade.setColorAt(0,Qt::transparent);fade.setColorAt(1,QColor(17,17,17,221));p.fillRect(gradient,fade);
        }
        QFont f("Roboto");f.setPixelSize(screen?qBound(9,qRound(width()*.05),12):labelFontSize());f.setWeight(QFont::Medium);p.setFont(f);p.setPen(QColor("#ededed"));
        const QString label=screen?name+UiText::Screen():name;
        const QString mineMark=mine&&!screen&&width()>=68?QString::fromUtf8(UiText::You()):QString();
        const int margin=captionMargin();
        QFont markFont=f;markFont.setPixelSize(qMax(7,qRound(f.pixelSize()*.85)));
        const int markWidth=QFontMetrics(markFont).horizontalAdvance(mineMark);
        const int captionHeight=screen?screenCaptionHeight():labelHeight();
        const int iconWidth=screen?16:0;
        if(screen)p.drawPixmap(margin,labelY+(captionHeight-14)/2,Ui::icon("screen").pixmap(14,14));
        const int right=screenSound?screenSound->width()+4:0;
        const QString elided=p.fontMetrics().elidedText(label,Qt::ElideRight,qMax(1,width()-margin*2-markWidth-iconWidth-right));
        const int tw=p.fontMetrics().horizontalAdvance(elided),x=visual?margin+iconWidth:(width()-tw-markWidth)/2;
        p.drawText(QRect(x,labelY,tw+1,captionHeight),Qt::AlignVCenter|Qt::AlignLeft,elided);
        if(!mineMark.isEmpty()){p.setFont(markFont);p.setPen(QColor("#a0a0a0"));p.drawText(QRect(x+tw,labelY,markWidth+1,captionHeight),Qt::AlignVCenter|Qt::AlignLeft,mineMark);}
        if(speaks && !screen){
            const int padding=visual?3:0;
            const qreal scale=indicatorSize()/14.;
            const QRectF badge(qMax(0,width()-inset()-indicatorSize()-2*padding-indicatorOffset),inset(),indicatorSize()+2*padding,16*scale+2*padding);
            p.setPen(Qt::NoPen);
            if(visual){p.setBrush(QColor(17,17,17,204));p.drawRoundedRect(badge,6,6);}
            p.setBrush(QColor("#ccc"));
            constexpr int bars[]={7,14,10,7};
            for(int i=0;i<4;++i){
                const qreal x=badge.left()+padding+i*4*scale, y=badge.center().y()-bars[i]*scale/2.;
                p.drawRoundedRect(QRectF(x,y,2*scale,bars[i]*scale),1,1);
            }
        }
    }
private:
    int scale() const{return screen?width():qMin(width(),height());}
    int inset() const{return qRound(width()*.05);}
    int indicatorSize() const{return qBound(8,qRound(scale()*.09),14);}
    int avatarSize() const{return qMax(1,qMin(height()/2,qBound(12,qRound(scale()*.22),80)));}
    int labelFontSize() const{return scale()<68?8:qBound(9,qRound(scale()*.055),15);}
    int labelHeight() const{return qCeil(labelFontSize()*1.25);}
    int captionMargin() const{return screen?qBound(4,qRound(width()*.035),17):inset();}
    int captionPadding() const{return qBound(3,qRound(scale()*.025),12);}
    int screenCaptionHeight() const{return qMin(height(),qBound(30,qRound(width()*.1),48));}
    int musicHeight() const{return musicControls?qMin(height()/2,44):0;}
    void updatePortrait(){
        if(portraitSize==avatarSize())return;
        portraitSize=avatarSize();
        portrait=Ui::avatar(name,originalPortrait,portraitSize,false,true);
    }
    void positionIndicator(){state->setGeometry(qMax(0,width()-inset()-indicatorSize()-indicatorOffset),inset(),indicatorSize(),indicatorSize());}
    void scaleControl(QPushButton* button){
        const int size=controlSize();
        if(button->width()==size && button->height()==size)return;
        button->setFixedSize(size,size);
        const int image=size==32?(button==audioButton?15:18):qRound(size*.7);
        button->setIconSize({image,image});
    }
    void positionMusicControls(){
        if(musicControls)musicControls->setGeometry(captionMargin(),height()-musicHeight(),qMax(0,width()-captionMargin()*2),qMax(0,musicHeight()-4));
    }
    QString name;QPixmap portrait;QImage frame;bool mine,speaks,quiet,visual,screen;QLabel* state;QWidget* tools=nullptr;
    QPixmap originalPortrait;
    int portraitSize=0;
    QPushButton *screenSound=nullptr,*audioButton=nullptr,*expandButton=nullptr;
    QWidget* musicControls=nullptr;
    int indicatorOffset=0;
    QList<QPropertyAnimation*> fades;
    void addHover(QWidget* widget,int milliseconds){
        auto* opacity=new QGraphicsOpacityEffect(widget);widget->setGraphicsEffect(opacity);
        const bool visible=underMouse();opacity->setOpacity(visible?1.:0.);
        widget->setAttribute(Qt::WA_TransparentForMouseEvents,!visible);
        auto* fade=new QPropertyAnimation(opacity,"opacity",widget);fade->setDuration(Ui::animationsEnabled()?milliseconds:0);fades.append(fade);widget->show();
    }
    void updateOverlays(){
        const bool on=underMouse() || isAncestorOf(QApplication::focusWidget());
        for(auto* fade:fades){
            auto* effect=static_cast<QGraphicsOpacityEffect*>(fade->targetObject());
            static_cast<QWidget*>(fade->parent())->setAttribute(Qt::WA_TransparentForMouseEvents,!on);
            const qreal target=on?1.:0.;
            if(fade->state()==QAbstractAnimation::Running && fade->endValue().toReal()==target)continue;
            fade->stop();
            if(qFuzzyCompare(effect->opacity()+1,target+1))continue;
            fade->setStartValue(effect->opacity());fade->setEndValue(target);fade->start();
        }
    }
};
