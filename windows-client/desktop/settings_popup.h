#pragma once
#include "ui.h"

class SettingsPopup final : public QFrame {
public:
    explicit SettingsPopup(QPushButton* trigger,QString label,Qt::Alignment edge=Qt::AlignLeft):QFrame(trigger->window()),trigger(trigger),edge(edge){
        hide();setAccessibleName(label);
        connect(trigger,&QObject::destroyed,this,&QObject::deleteLater);
    }
    void toggle(){
        if(isVisible()){hide();return;}
        adjustSize();
        auto p=trigger->mapTo(parentWidget(),QPoint(edge==Qt::AlignRight?trigger->width()-width():0,trigger->height()+(edge==Qt::AlignRight?6:8)));
        if(p.y()+height()>parentWidget()->height())p.setY(trigger->mapTo(parentWidget(),QPoint()).y()-height()-8);
        move(qBound(0,p.x(),qMax(0,parentWidget()->width()-width())),qMax(0,p.y()));
        show();raise();qApp->installEventFilter(this);
        for(auto* tile:findChildren<QPushButton*>())if(tile->isChecked()){tile->setFocus();break;}
    }
    std::function<void()> dismissed;
protected:
    void hideEvent(QHideEvent* e) override{qApp->removeEventFilter(this);QFrame::hideEvent(e);if(dismissed)dismissed();}
    bool eventFilter(QObject* object,QEvent* e) override{
        if(!trigger){hide();return false;}
        auto* target=qobject_cast<QWidget*>(object);
        if(!target || target->window()!=trigger->window())return false;
        if(e->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(e)->key()==Qt::Key_Escape){
            hide();trigger->setFocus();return true;
        }
        if(e->type()==QEvent::MouseButtonPress){
            auto point=static_cast<QMouseEvent*>(e)->globalPosition().toPoint();
            if(!rect().contains(mapFromGlobal(point))&&!trigger->rect().contains(trigger->mapFromGlobal(point)))hide();
        }
        if((object==trigger&&e->type()==QEvent::Hide)||(object==parentWidget()&&e->type()==QEvent::Resize))hide();
        return false;
    }
private:
    QPointer<QPushButton> trigger;
    Qt::Alignment edge;
};
