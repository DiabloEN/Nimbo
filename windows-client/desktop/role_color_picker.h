#pragma once
#include "settings_popup.h"
#include "interface_text.h"
#include <QSettings>

namespace RoleColors {
inline QString normalize(QString text){
    if(text.size()==6)text.prepend('#');
    return Ui::roleColor(text).toLower();
}
inline QStringList recent(const QString& path){
    if(path.isEmpty())return {};
    QStringList colors;
    for(const auto& value:QSettings(path,QSettings::IniFormat).value("roles/recentColors").toStringList()){
        const auto hex=normalize(value);
        if(!hex.isEmpty()&&Ui::validRoleColor(hex)&&!colors.contains(hex))colors.append(hex);
        if(colors.size()==10)break;
    }
    return colors;
}
inline QStringList palette(const QString& path){
    auto colors=recent(path);
    const QStringList defaults{"#ff9999","#ffb680","#ffda76","#b6ea86","#72dfb5",
                               "#70d9ee","#84baff","#a6a5ff","#d5a0ff","#fa9dcb"};
    for(const auto& color:defaults){
        if(colors.size()==10)break;
        if(!colors.contains(color))colors.append(color);
    }
    return colors;
}
inline void remember(const QString& path,const QString& color){
    const auto hex=normalize(color);
    if(path.isEmpty()||hex.isEmpty()||!Ui::validRoleColor(hex))return;
    auto colors=recent(path);colors.removeAll(hex);colors.prepend(hex);
    QSettings(path,QSettings::IniFormat).setValue("roles/recentColors",colors.mid(0,10));
}

class Spectrum final : public QWidget {
public:
    Spectrum(){
        setFixedSize(220,174);setObjectName("roleSpectrum");
        setStyleSheet("background:transparent");
        setCursor(Qt::CrossCursor);setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(UiText::RoleNicknameColor());
    }
    void setColor(QColor color){
        if(color.hsvHue()>=0)h=color.hsvHue();
        s=color.hsvSaturation();v=color.value();update();
    }
    std::function<void(QString)> changed;
protected:
    void paintEvent(QPaintEvent*) override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient saturation(0,0,219,0);
        saturation.setColorAt(0,Qt::white);saturation.setColorAt(1,QColor::fromHsv(h,255,255));
        QLinearGradient value(0,0,0,149);value.setColorAt(0,Qt::transparent);value.setColorAt(1,Qt::black);
        p.setPen(Qt::NoPen);p.setBrush(saturation);p.drawRoundedRect(0,0,220,150,5,5);
        p.setBrush(value);p.drawRoundedRect(0,0,220,150,5,5);
        QLinearGradient hue(0,0,219,0);
        for(int i=0;i<=6;++i)hue.setColorAt(i/6.,QColor::fromHsv((60*i)%360,255,255));
        p.setBrush(hue);p.drawRoundedRect(0,161,220,8,4,4);
        p.setBrush(Qt::white);p.drawRoundedRect(QRectF(qBound(0.,h*219./359.-3,214.),157,6,16),3,3);
        const QPointF point(qBound(4.,s*219./255.,216.),qBound(4.,149-v*149./255.,146.));
        p.setBrush(v>185&&s<100?Qt::black:Qt::white);p.drawEllipse(point,4,4);
        p.setBrush(QColor::fromHsv(h,s,v));p.drawEllipse(point,2.5,2.5);
    }
    void mousePressEvent(QMouseEvent* event) override{
        if(event->button()!=Qt::LeftButton)return;
        hueDrag=event->position().y()>=154;pick(event->pos());
    }
    void mouseMoveEvent(QMouseEvent* event) override{
        if(event->buttons()&Qt::LeftButton)pick(event->pos());
    }
    void keyPressEvent(QKeyEvent* e) override{
        const int step=e->modifiers()&Qt::ShiftModifier?10:1;
        switch(e->key()){
            case Qt::Key_Left:s-=step;break;
            case Qt::Key_Right:s+=step;break;
            case Qt::Key_Up:v+=step;break;
            case Qt::Key_Down:v-=step;break;
            case Qt::Key_PageUp:h=(h+step)%360;break;
            case Qt::Key_PageDown:h=(h+360-step)%360;break;
            default:QWidget::keyPressEvent(e);return;
        }
        commit();
    }
private:
    void pick(QPoint pt){
        if(hueDrag)h=qRound(qBound(0,pt.x(),219)*359./219.);
        else{s=qRound(qBound(0,pt.x(),219)*255./219.);v=qRound((149-qBound(0,pt.y(),149))*255./149.);}
        commit();
    }
    void commit(){
        s=qBound(0,s,255);v=qBound(0,v,255);update();
        changed(QColor::fromHsv(h,s,v).name());
    }
    int h=205,s=0,v=255;
    bool hueDrag=false;
};

inline void attach(QPushButton* trigger,QLineEdit* field,const QString& path,std::function<void(QString)> preview){
    auto* popup=new SettingsPopup(trigger,UiText::RoleNicknameColor());
    popup->dismissed=[field=QPointer<QLineEdit>(field),preview]{if(field)preview(field->text());};
    popup->setObjectName("rolePicker");popup->setFixedWidth(244);
    popup->setStyleSheet("QFrame#rolePicker{background:#262626;border-radius:12px}"
        "QPushButton{background:#3b3b3b;border:0;border-radius:8px;font-size:12px;padding:0 8px}"
        "QPushButton:focus,QPushButton:hover{background:#505050} QPushButton:disabled{color:#999}"
        "QLineEdit{background:#171717;border:0;border-radius:8px;padding:0 8px;font-size:13px}");
    auto* box=new QVBoxLayout(popup);box->setContentsMargins(12,12,12,12);box->setSpacing(10);
    auto* spectrum=new Spectrum;box->addWidget(spectrum);
    auto* paletteRow=new QHBoxLayout;paletteRow->setSpacing(2);box->addLayout(paletteRow);
    QList<QPushButton*> chips;
    for(int i=0;i<10;++i){
        auto* chip=new QPushButton;chip->setObjectName("roleColorChip");chip->setFixedSize(18,18);
        chip->setCursor(Qt::PointingHandCursor);paletteRow->addWidget(chip);chips.append(chip);
    }
    auto* reset=new QPushButton(QStringLiteral("×"));reset->setObjectName("roleDefaultColor");
    reset->setFixedSize(20,18);reset->setToolTip(UiText::RoleDefaultColor());reset->setAccessibleName(UiText::RoleDefaultColor());
    reset->setStyleSheet("QPushButton{padding:0;border-radius:6px;background:#3b3b3b;color:#aaa;font-size:14px}"
                         "QPushButton:hover,QPushButton:focus{background:#505050;color:#eee}");
    reset->setCursor(Qt::PointingHandCursor);paletteRow->addWidget(reset);
    auto* row=new QHBoxLayout;box->addLayout(row);
    auto* hex=new QLineEdit;hex->setFixedHeight(34);hex->setMaxLength(7);hex->setAccessibleName("HEX");
    hex->setPlaceholderText("#RRGGBB");row->addWidget(hex,1);
    auto* apply=new QPushButton(UiText::Apply());apply->setFixedHeight(34);row->addWidget(apply);
    for(auto* chip:chips){
        QObject::connect(chip,&QPushButton::clicked,hex,[chip,hex,spectrum]{
            const auto value=chip->property("color").toString();
            hex->setText(value);spectrum->setColor(QColor(value));
        });
    }
    spectrum->changed=[hex](QString value){hex->setText(value);};
    QObject::connect(hex,&QLineEdit::textChanged,popup,[=](const QString& value){
        const auto code=normalize(value);
        const bool valid=!code.isEmpty()&&Ui::validRoleColor(code);
        apply->setEnabled(valid);hex->setStyleSheet(valid?"color:#eee":"color:#efaaaa");
        hex->setToolTip(valid?QString():QString(UiText::RoleColorContrast()));
        if(valid)preview(code);
    });
    QObject::connect(hex,&QLineEdit::textEdited,spectrum,[spectrum](QString value){
        const auto code=normalize(value);
        if(!code.isEmpty())spectrum->setColor(QColor(code));
    });
    QObject::connect(trigger,&QPushButton::clicked,popup,[=]{
        const auto colors=palette(path);
        for(int i=0;i<chips.size();++i){
            auto* chip=chips[i];const auto value=colors[i];
            chip->setProperty("color",value);chip->setToolTip(value);chip->setAccessibleName(value);
            chip->setStyleSheet("QPushButton{padding:0;border-radius:6px;background:"+value+"} QPushButton:hover,QPushButton:focus{background:"+QColor(value).darker(130).name()+"}");
        }
        const auto selected=Ui::roleColor(field->text());
        hex->setText(selected.isEmpty()?"#ededed":selected);
        spectrum->setColor(QColor(hex->text()));popup->toggle();
        if(popup->isVisible())hex->setFocus();
    });
    QObject::connect(hex,&QLineEdit::returnPressed,apply,&QPushButton::click);
    QObject::connect(apply,&QPushButton::clicked,field,[=]{
        const auto color=normalize(hex->text());
        if(color.isEmpty()||!Ui::validRoleColor(color))return;
        field->setText(color);remember(path,color);popup->hide();trigger->setFocus();
    });
    QObject::connect(reset,&QPushButton::clicked,field,[=]{
        field->clear();popup->hide();trigger->setFocus();
    });
}
}
