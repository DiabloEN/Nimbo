#pragma once
#include "interface_text.h"
#include "ui.h"
#include "wrap_layout.h"

// The popup owns the tags and their menus. Its caller owns the server request.
class ParticipantRoles final : public QScrollArea {
public:
    using Save=std::function<void(QJsonArray)>;
    ParticipantRoles(QJsonObject person,QJsonArray definitions,Save save):
        definitions(std::move(definitions)),save(std::move(save)){
        setObjectName("participantRoles");
        setAccessibleName(UiText::Roles());
        setFrameShape(QFrame::NoFrame);setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setWidgetResizable(true);
        setStyleSheet("QScrollArea#participantRoles,QScrollArea#participantRoles>QWidget,"
                      "QWidget#participantRolesBody,QWidget#participantRoleTags{background:transparent;border:0}");
        viewport()->setAutoFillBackground(false);
        auto ids=person["roleIds"].toArray();
        if(person["role"]=="owner")ids={"owner"};
        else if(ids.isEmpty()&&person["role"]=="admin")ids={"admin"};
        showRoles(ids);
    }
    void showRoles(const QJsonArray& ids){
        if(auto* previous=takeWidget()){previous->hide();previous->deleteLater();}
        auto* body=new QWidget;body->setObjectName("participantRolesBody");body->setAutoFillBackground(false);
        auto* column=new QVBoxLayout(body);column->setContentsMargins(0,0,0,0);column->setSpacing(4);
        auto* tags=new QWidget;tags->setObjectName("participantRoleTags");tags->setAutoFillBackground(false);column->addWidget(tags);
        auto* line=new WrapLayout(tags);line->setSpacing(4);
        auto* choices=new QFrame(body);column->addWidget(choices);
        choices->setObjectName("participantRoleChoices");
        choices->setStyleSheet("QFrame#participantRoleChoices{background:#303030;color:#eee;border:0;border-radius:6px}"
            "QPushButton{background:transparent;color:#eee;border:0;border-radius:6px;min-height:28px;padding:0 8px;text-align:left}"
            "QPushButton:hover,QPushButton:focus{background:#454545}");
        auto* options=new QVBoxLayout(choices);options->setContentsMargins(5,5,5,5);options->setSpacing(2);
        choices->hide();
        const auto fit=[this,body,tags,line,column,choices]{
            const int tagHeight=line->heightForWidth(208);
            tags->setFixedHeight(tagHeight);
            const int height=tagHeight+(choices->isHidden()?0:column->spacing()+choices->sizeHint().height());
            body->setMinimumHeight(height);
            setFixedHeight(qMin(height,choices->isHidden()?100:220));
        };
        for(const auto value:definitions){
            const auto role=value.toObject();
            const auto key=role["id"].toString(),name=role["name"].toString();
            const bool canEdit=save&&key!="owner"&&key!="member";
            if(!ids.contains(key)&&!(ids.isEmpty()&&key=="member")){
                if(canEdit){
                    auto* option=new QPushButton(name);option->setProperty("roleId",key);options->addWidget(option);
                    option->setAccessibleName(name);
                    connect(option,&QPushButton::clicked,tags,[this,ids,key,choices,fit]{
                        choices->hide();fit();
                        auto next=ids;next.append(key);save(next);
                    });
                }
                continue;
            }
            auto* tag=new QWidget;tag->setObjectName("participantRole");
            tag->setProperty("roleId",key);tag->setAttribute(Qt::WA_StyledBackground);
            tag->setStyleSheet("QWidget#participantRole{background:#323232;border-radius:6px}");
            auto* contents=new QHBoxLayout(tag);contents->setContentsMargins(7,0,canEdit?3:7,0);contents->setSpacing(2);
            const auto color=Ui::roleColor(role["color"]);
            auto* label=Ui::text({},"background:transparent;font-size:12px;color:"+(color.isEmpty()?QString("#dddddd"):color));
            label->setTextFormat(Qt::PlainText);
            label->setText(label->fontMetrics().elidedText(name,Qt::ElideRight,canEdit?160:176));
            label->setToolTip(name);contents->addWidget(label);
            if(canEdit){
                auto* remove=Ui::action("close",QString(UiText::UnassignRole())+" · "+name,16);
                remove->setObjectName("removeMemberRole");remove->setIconSize({12,12});
                remove->setHoverIcons(Ui::tintedIcon("close",QColor("#999")),Ui::tintedIcon("close",QColor("#ededed")));
                remove->setStyleSheet("QPushButton{min-height:16px;max-height:16px;padding:0;text-align:center;background:transparent;border-radius:4px} QPushButton:hover,QPushButton:focus{background:#494949}");
                contents->addWidget(remove);
                connect(remove,&QPushButton::clicked,tags,[this,ids,key]{
                    QJsonArray next;for(auto v:ids)if(v!=key)next.append(v);save(next);
                });
            }
            tag->setFixedHeight(22);line->addWidget(tag);
        }
        if(options->count()>0){
            auto* add=Ui::action("plus",UiText::AssignRole(),22);add->setIconSize({14,14});
            add->setHoverIcons(Ui::tintedIcon("plus",QColor("#aaa")),Ui::tintedIcon("plus",QColor("#ededed")));
            add->setObjectName("addMemberRole");
            add->setStyleSheet("QPushButton{min-height:22px;max-height:22px;padding:0;text-align:center;background:#323232;border-radius:6px} QPushButton:hover,QPushButton:focus{background:#484848}");
            auto* holder=new QWidget;holder->setStyleSheet("background:transparent");
            auto* slot=new QHBoxLayout(holder);slot->setContentsMargins(0,0,0,0);
            slot->addWidget(add);line->addWidget(holder);
            connect(add,&QPushButton::clicked,tags,[choices,fit]{
                choices->setVisible(choices->isHidden());fit();
            });
        }
        fit();setWidget(body);body->setAutoFillBackground(false);
        setVisible(line->count()>0);
    }
private:
    QJsonArray definitions;
    Save save;
};
