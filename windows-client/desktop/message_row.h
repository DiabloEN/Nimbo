#pragma once
#include "ui.h"
#include "message_body.h"
#include <QPointer>

class MessageRow final : public QWidget {
public:
    static constexpr int avatarSize=34;
    static constexpr int minimumHeight=47;
    MessageBody* messageBody=nullptr;
    QPointer<QWidget> actionAnchor;
    bool actionsUnderContent=false;
    QList<std::function<void(int)>> fitAttachments;
    void fitMessage(int rowWidth){
        const auto margins=layout()->contentsMargins();
        const int available=qMax(1,rowWidth-margins.left()-margins.right()-avatarSize-layout()->spacing());
        if(messageBody)messageBody->fitWidth(available);
        for(const auto& fit:fitAttachments)fit(available);
        const int end=actionAnchor?actionAnchor->width():messageBody?messageBody->inlineEnd():-1;
        const bool below=actionSlot && (actionsUnderContent || end<0 || end+actionGap+actionWidth>available);
        if(actionSlot && below!=actionsBelow){
            actionsBelow=below;
            actionSlot->changeSize(0,below?26:0,QSizePolicy::Ignored,QSizePolicy::Fixed);
            body->invalidate();
        }
    }
    MessageRow() {
        setFocusPolicy(Qt::TabFocus);
        setObjectName("chatMessage");
        setAttribute(Qt::WA_StyledBackground);
        setStyleSheet("QWidget#chatMessage{background:transparent}");
        auto* line=new QHBoxLayout(this);
        line->setContentsMargins(6,6,6,7);line->setSpacing(12);
        portrait=Ui::text("");portrait->setObjectName("messageAvatar");portrait->setFixedSize(avatarSize,avatarSize);
        line->addWidget(portrait,0,Qt::AlignTop);
        body=new QVBoxLayout;body->setContentsMargins(0,0,0,0);body->setSpacing(1);body->setAlignment(Qt::AlignTop);
        line->addLayout(body,1);
        heading=new QHBoxLayout;heading->setContentsMargins(0,0,0,0);heading->setSpacing(12);
        heading->addItem(new QSpacerItem(0,16,QSizePolicy::Fixed,QSizePolicy::Minimum));
        body->addLayout(heading);
    }
    void setKeyboardFocused(bool active){
        if(active==focused)return;
        focused=active;
        positionActions();
        update();
    }

    std::function<void()> createActions;
    QLabel* portrait;
    QVBoxLayout* body;
    QHBoxLayout* heading;
    void setLast(bool last) {
        layout()->setContentsMargins(6,6,6,last?12:7);
    }
    void reserveActions(int count){
        if(!count)return;
        actionWidth=4+24*count;
        actionSlot=new QSpacerItem(0,0,QSizePolicy::Ignored,QSizePolicy::Fixed);
        body->addItem(actionSlot);
    }
    Ui::IconButton* actionButton(QString glyph,QString name,QString tip) {
        if(!bar) {
            bar=new QWidget(this);
            bar->setObjectName("messageActions");
            bar->setAttribute(Qt::WA_StyledBackground);
            bar->setStyleSheet("QWidget#messageActions{background:#262626;border-radius:10px}"
                "QPushButton{border:0;background:transparent;border-radius:8px;padding:0}"
                "QPushButton:hover,QPushButton:focus{background:#3b3b3b}");
            bar->setFixedSize(actionWidth,22);
            buttons=new QHBoxLayout(bar);
            buttons->setContentsMargins(3,0,3,0);buttons->setSpacing(2);
        }
        auto* button=Ui::action(glyph,name,22);button->setIconSize({16,16});
        button->setFocusPolicy(Qt::TabFocus);button->setToolTip(tip);
        button->setHoverIcons(Ui::tintedIcon(glyph,QColor("#b8b8b8")),Ui::tintedIcon(glyph,Qt::white));
        buttons->addWidget(button);
        return button;
    }
protected:
    void enterEvent(QEnterEvent* e) override { QWidget::enterEvent(e);hover=true;positionActions();update(); }
    void leaveEvent(QEvent* e) override { QWidget::leaveEvent(e);hover=false;positionActions();update(); }
    void resizeEvent(QResizeEvent* e) override { QWidget::resizeEvent(e);positionActions(); }
    void paintEvent(QPaintEvent*) override {
        if(!hover && !focused)return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#111"));
        painter.drawRoundedRect(rect(),12,12);
    }
private:
    void positionActions() {
        if((hover || focused) && createActions){
            auto create=std::exchange(createActions,{});
            create();
        }
        if(!bar) return;
        const int left=body->geometry().left();
        const int right=qMax(left,body->geometry().right()+1-bar->width());
        QPoint at(left,actionSlot?actionSlot->geometry().top()+4:0);
        if(actionAnchor){
            const auto content=QRect(actionAnchor->mapTo(this,QPoint()),actionAnchor->size());
            if(actionsBelow)at.setX(content.right()+1-bar->width());
            else at=QPoint(content.right()+1+actionGap,content.bottom()+1-bar->height());
        }else if(messageBody && !actionsBelow){
            at=QPoint(messageBody->x()+messageBody->inlineEnd()+actionGap,
                      messageBody->y()+(messageBody->height()-bar->height())/2);
        }
        bar->move(qBound(left,at.x(),right),qBound(0,at.y(),qMax(0,height()-bar->height())));
        bar->setVisible(hover || focused);
        bar->raise();
    }
    QWidget* bar=nullptr;
    QHBoxLayout* buttons=nullptr;
    QSpacerItem* actionSlot=nullptr;
    static constexpr int actionGap=8;
    int actionWidth=0;
    bool actionsBelow=false;
    bool hover=false,focused=false;
};
