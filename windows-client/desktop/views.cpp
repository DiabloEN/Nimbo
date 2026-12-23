#include "interface_text.h"
#include "window.h"
#include "ui.h"
#include "message_text.h"
#include "message_row.h"
#include "message_body.h"
#include "message_input.h"
#include "storage_settings.h"
#include "desktop_updates.h"
#include "link_card.h"
#include "server_updates_panel.h"
#include "effect_card.h"
#include "workspace_identity.h"
#include "invitation_settings.h"
#include "wrap_layout.h"
#include "participant_roles.h"
#include "avatar_editor.h"
#include "audio_check.h"
#include <QMediaDevices>
#include <QAudioDevice>
#include <QCameraDevice>
#include <QImageReader>

using namespace Ui;
namespace {
class RoleColumns final : public QWidget {
public:
    QVBoxLayout* definitions;
    QVBoxLayout* people;
    RoleColumns(){
        setObjectName("roleColumns");
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Minimum);
        row=new QBoxLayout(QBoxLayout::TopToBottom,this);
        row->setContentsMargins(0,0,0,0);row->setSpacing(36);
        auto column=[this](QString name){
            auto* group=new QWidget;group->setObjectName(name);group->setMaximumWidth(680);
            group->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Minimum);
            row->addWidget(group,0,Qt::AlignTop);
            auto* box=new QVBoxLayout(group);
            box->setContentsMargins(0,0,0,0);box->setSpacing(10);
            return box;
        };
        definitions=column("roleDefinitions");
        people=column("roleMembers");
    }
protected:
    void resizeEvent(QResizeEvent* e) override{
        QWidget::resizeEvent(e);
        const bool wide=width()>=1200;
        row->setDirection(wide?QBoxLayout::LeftToRight:QBoxLayout::TopToBottom);
        row->setStretch(0,wide?1:0);row->setStretch(1,wide?1:0);
        row->setSpacing(wide?40:36);
    }
private:
    QBoxLayout* row;
};

class ElidedQuote final : public QLabel {
public:
    explicit ElidedQuote(QString value):value(std::move(value)){
        this->value.replace(QRegularExpression("\\s+")," ");
        setTextFormat(Qt::PlainText);setStyleSheet("background:transparent;color:#aaa;font-size:11px");
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);setFixedHeight(13);setAccessibleName(this->value);
    }
protected:
    void resizeEvent(QResizeEvent* e) override {
        QLabel::resizeEvent(e);setText(fontMetrics().elidedText(value,Qt::ElideRight,e->size().width()));
    }
private:
    QString value;
};
QString enc(QString s){return QString::fromLatin1(QUrl::toPercentEncoding(s));}
QPushButton* linkButton(QVBoxLayout* body,QString name,std::function<void()> fn){
    auto* b=new QPushButton(name);b->setCursor(Qt::PointingHandCursor);body->addWidget(b);
    QObject::connect(b,&QPushButton::clicked,b,std::move(fn));return b;
}
}
QString DesktopWindow::selectAvatar(QWidget* parent,bool square){
    auto path=QFileDialog::getOpenFileName(parent,UiText::ChooseAvatar(),{},UiText::ImagesJpgJpegPngWebp());
    if(path.isEmpty())return {};if(QFileInfo(path).size()>8*1024*1024){QMessageBox::information(parent,UiText::Avatar(),UiText::ChooseAPngJpegOrWebpImage());return {};}QImageReader reader(path);reader.setAutoTransform(true);auto size=reader.size();
    if(!size.isValid()||qint64(size.width())*size.height()>80000000)return {};
    reader.setScaledSize(size.scaled(768,768,Qt::KeepAspectRatio));auto image=reader.read();if(image.isNull())return {};
    QDialog dialog(parent);dialog.setWindowTitle(UiText::CropAvatar());QVBoxLayout layout(&dialog);layout.setContentsMargins(24,24,24,24);layout.setSpacing(12);
    layout.addWidget(text(UiText::CropAvatar(),"font-size:20px;font-weight:500"));layout.addWidget(text(UiText::MoveTheImageAndAdjustTheZoom(),"font-size:12px;color:#aaa"));
    AvatarCrop crop(image,square);layout.addWidget(&crop,0,Qt::AlignHCenter);QLabel amount(UiText::Zoom100());layout.addWidget(&amount);
    QSlider zoom(Qt::Horizontal);zoom.setRange(100,400);zoom.setAccessibleName(UiText::Zoom());layout.addWidget(&zoom);
    connect(&zoom,&QSlider::valueChanged,&crop,[&](int v){crop.setZoom(v);amount.setText(QString(UiText::Zoom1()).arg(v));});
    QDialogButtonBox actions;actions.addButton(UiText::Apply(),QDialogButtonBox::AcceptRole);actions.addButton(UiText::Cancel(),QDialogButtonBox::RejectRole);layout.addWidget(&actions);
    connect(&actions,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);connect(&actions,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted)return {};image=crop.result();
    QByteArray bytes;QBuffer b(&bytes);b.open(QIODevice::WriteOnly);if(!image.save(&b,"JPEG",85))return {};
    return "data:image/jpeg;base64,"+QString::fromLatin1(bytes.toBase64());
}

void DesktopWindow::updateSettingsTitle(QString sectionName){
    QStringList labels={UiText::Settings(),"·",sectionName};
    if(view=="roles")labels<<"·"<<QString::number(workspace["members"].toArray().size());
    title->setAccessibleName(labels.join(' '));
    QString markup="<table cellspacing='0' cellpadding='0'><tr>";
    for(int i=0;i<labels.size();++i){
        if(i)markup+="<td width='12'></td>";
        const bool quiet=i==1 || i>=3;
        markup+="<td style='color:"+QString(quiet?"#737373":"#ededed")+"'>"+labels[i].toHtmlEscaped()+"</td>";
    }
    title->setTextFormat(Qt::RichText);title->setText(markup+"</tr></table>");
}
void DesktopWindow::openView(const QString& next){
    closeParticipantMenu();
    if(previewingOverlay && next!="overlay"){previewingOverlay=false;syncGameOverlay();}
    if(next=="profile"&&view!=next){draftProfileName=self.value("name").toString(nickname->text());draftProfileAvatar=profile.value("avatar").toString();}
    view=next;bool room=view=="room";content->setCurrentWidget(room?roomPage:detailPage);
    backButton->setVisible(!room);
    if(room || view=="profile"){title->setTextFormat(Qt::PlainText);title->setAccessibleName({});}
    title->setStyleSheet(room?"background:transparent;font-size:19px;font-weight:500":"background:transparent;font-size:22px;font-weight:500");
    titleIcon->setVisible(room);roomCount->setVisible(room&&kind=="voice");notifyButton->setVisible(room&&conversationAvailable()&&kind!="voice");
    if(room){clear(detailLayout);if(workspaceLanguageDirty && !workspace.isEmpty()){workspaceLanguageDirty=false;renderWorkspace(workspace,WorkspaceRefresh::All);}else selectChannel();}else{refreshStage();updateMentionIndicators();renderView();}layoutForWidth();refreshDock();
}

void DesktopWindow::addEffectCards(QHBoxLayout* row,QWidget* section){
    QSettings prefs(dataPath+"/desktop.ini",QSettings::IniFormat);
    // Loading a QPixmap by filename also keeps the full image in Qt's global pixmap cache.
    QImageReader reader(QCoreApplication::applicationDirPath()+"/assets/room-preview.png");
    const auto side=qMin(reader.size().height(),qCeil(220*section->devicePixelRatioF()));
    if(side>0)reader.setScaledSize({side*2,side});
    const auto photo=QPixmap::fromImage(reader.read());
    auto* choices=new QButtonGroup(section);
    for(bool blurred:{false,true}){
        auto* choice=new EffectCard(photo,blurred,prefs.value("blurRadius",12).toInt());
        choices->addButton(choice);row->addWidget(choice,1);
        choice->setChecked(prefs.value("blur",false).toBool()==blurred);
        connect(choice,&QPushButton::clicked,choice,[this,blurred]{
            QSettings prefs(dataPath+"/desktop.ini",QSettings::IniFormat);
            updateCameraEffect(blurred,prefs.value("blurRadius",12).toInt());
        });
        if(choice->slider)connect(choice->slider,&QSlider::valueChanged,choice,[this](int value){updateCameraEffect(true,value);});
    }
}

void DesktopWindow::showCameraEffects(){
    auto* panel=new QFrame(this,Qt::Popup);panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setObjectName("quickEffectsPanel");panel->setAccessibleName(UiText::CameraEffects());panel->setFixedWidth(qMin(380,width()-40));
    panel->setStyleSheet("#quickEffectsPanel{background:#202020;border-radius:16px}");
    auto* layout=new QVBoxLayout(panel);layout->setContentsMargins(16,16,16,16);layout->setSpacing(12);
    auto* head=new QHBoxLayout;head->addWidget(text(UiText::CameraEffects(),"font-size:14px;font-weight:500"));head->addStretch();
    auto* close=action("close",UiText::CloseEffects());head->addWidget(close);connect(close,&QPushButton::clicked,panel,&QWidget::close);
    layout->addLayout(head);auto* row=new QHBoxLayout;row->setSpacing(12);layout->addLayout(row);addEffectCards(row,panel);
    const int preferredHeight=layout->totalHeightForWidth(panel->width());
    panel->setFixedHeight(preferredHeight>0?preferredHeight:layout->sizeHint().height());panel->adjustSize();QPainterPath outline;outline.addRoundedRect(panel->rect(),16,16);
    panel->setMask(QRegion(outline.toFillPolygon().toPolygon()));
    const bool inHeader=dock->parentWidget()==header;
    const int dx=inHeader || width()<=1050?quickEffects->width()-panel->width():0;
    auto target=quickEffects->mapToGlobal(QPoint(dx,inHeader?quickEffects->height()+12:-panel->height()-12));
    target.setX(qBound(mapToGlobal(QPoint(8,0)).x(),target.x(),mapToGlobal(QPoint(width()-panel->width()-8,0)).x()));
    panel->move(target);panel->show();close->setFocus();
}

void DesktopWindow::renderView(){
    if(localHome && pages->currentWidget()==localHome){openLocalHome();return;}
    int oldScroll=0;
    if(detailLayout->count()){
        auto* previous=detailLayout->itemAt(0)->widget()->findChild<QScrollArea*>("settingsScroll");
        if(previous)oldScroll=previous->verticalScrollBar()->value();
    }
    clear(detailLayout);
    if(view=="profile"){renderProfile();return;}
    auto* host=new QWidget;detailLayout->addWidget(host);
    auto* frame=new QHBoxLayout(host);frame->setSpacing(40);
    auto* nav=new QWidget;nav->setObjectName("settingsNavPanel");frame->addWidget(nav,0,Qt::AlignTop);
    auto* scroll=new QScrollArea;scroll->setObjectName("settingsScroll");scroll->setWidgetResizable(true);frame->addWidget(scroll,1);
    auto* page=new QWidget;scroll->setWidget(page);page->setObjectName("settingsPage");auto* columns=new QVBoxLayout(page);
    auto* tabs=new WrapLayout(nav);tabs->setSpacing(7);
    struct Tab{QString id,label,icon;};
    for(const auto& tab:QList<Tab>{{"general",UiText::General(),"settings"},{"audio",UiText::Sound(),"headphones"},{"video",UiText::Video(),"camera"},{"overlay",UiText::GameOverlay(),"screen"},{"channels",UiText::Channels(),"hash"},{"roles",UiText::MembersAndRoles(),"users"},{"keys",UiText::KeyboardShortcuts(),"keyboard"}}){
        if(tab.id=="channels" && !allowed("manage_server") && !allowed("manage_channels"))continue;
        auto* b=new QPushButton(icon(tab.icon),tab.label);b->setFixedHeight(45);b->setIconSize({19,19});
        b->setStyleSheet(QString("QPushButton{text-align:left;padding:0 13px;border:0;border-radius:10px;background:%1;color:%2;font-size:12px} QPushButton:hover{background:#202020} QPushButton:focus{border:1px solid #ddd}").arg(tab.id==view?"#242424":"transparent",tab.id==view?"#eee":"#a0a0a0"));
        tabs->addWidget(b);connect(b,&QPushButton::clicked,b,[this,tab]{openView(tab.id);});if(tab.id==view)updateSettingsTitle(tab.label);
    }
    auto* section=new QWidget;section->setObjectName("settingsSection");section->setMaximumWidth(680);section->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    columns->addWidget(section);columns->addStretch();auto* body=new QVBoxLayout(section);body->setContentsMargins(0,0,0,0);body->setSpacing(10);
    auto button=[body](QString s,std::function<void()> fn){return linkButton(body,s,std::move(fn));};
    auto heading=[body](QString s){body->addWidget(text(s,"font-weight:500;font-size:17px"));};
    {
        if(view=="general"){
            body->addWidget(text(UiText::Language(),"font-size:12px"));auto* language=Ui::select(UiText::Language());language->setFixedHeight(38);language->setObjectName("profileLanguage");
            language->addItem(UiText::SystemLanguage(),"system");
            language->addItem(UiText::Russian(),"ru");
            language->addItem(UiText::English(),"en");
            language->setCurrentIndex(qMax(0,language->findData(profile["language"].toString())));
            body->addWidget(language);
            if(self["role"]=="owner"){body->addSpacing(22);body->addWidget(new StorageSettings(api));}
            body->addSpacing(14);auto* panel=new ServerUpdatesPanel(api,*updates,self["role"]=="owner",scroll->viewport(),serverOffer,
                [this](const QJsonObject& data){recordServerOffer(data);return serverOffer;},
                [this](const QString& desktop,const QString& server){markOffersRead(desktop,server);});
            body->addWidget(panel);
            // Bind only authored settings copy, before any asynchronous server values arrive.
            const auto labels=authoredChrome(host);
            connect(language,&QComboBox::currentIndexChanged,language,[this,language,panel,section,labels]{
                profile["language"]=language->currentData().toString();
                saveLocal();
                applyProfileLanguage();
                translateChrome(labels);
                language->setItemText(0,UiText::SystemLanguage());
                updateSettingsTitle(UiText::General());
                if(auto* storage=section->findChild<QWidget*>("storageSettings"))
                    static_cast<StorageSettings*>(storage)->languageChanged();
                panel->languageChanged();
                refreshDock();
                layoutForWidth();
            });
        }
        if(view=="audio"||view=="video"){
            auto device=[this,body](QString label,const auto& list,QByteArray* target,QString key){body->addWidget(text(label,"font-size:12px;color:#b9b9b9"));auto* c=Ui::select(label);c->setFixedHeight(38);c->setObjectName("device-"+key);c->setEnabled(!joining);
                QString defaultName=key=="camera"?UiText::DefaultCamera():UiText::SystemDefault();
                if(key!="camera"){
                    auto device=key=="input"?QMediaDevices::defaultAudioInput():QMediaDevices::defaultAudioOutput();
                    if(!device.description().isEmpty())defaultName+=" ("+device.description()+")";
                }
                c->addItem(defaultName,QByteArray());for(const auto& d:list)c->addItem(d.description(),d.id());
                if(key=="input" && !target->isEmpty() && c->findData(*target)<0)c->addItem(UiText::SelectedMicrophoneUnavailable(),*target);
                c->setCurrentIndex(qMax(0,c->findData(*target)));body->addWidget(c);
                connect(c,&QComboBox::currentIndexChanged,c,[this,c,target,key,label]{
                    if(inCall && key!="camera"){
                        c->setEnabled(false);media->selectAudioDevice(key=="input",c->currentData().toByteArray());
                        return;
                    }
                    *target=c->currentData().toByteArray();QSettings(dataPath+"/desktop.ini",QSettings::IniFormat).setValue(key,*target);});};
            if(view=="audio"){device(UiText::Microphone(),QMediaDevices::audioInputs(),&inputDevice,"input");body->addSpacing(8);device(UiText::HeadphonesSpeakers(),QMediaDevices::audioOutputs(),&outputDevice,"output");
                auto* refresh=new QPushButton(UiText::RefreshDeviceList());Ui::compactButton(refresh);
                body->addWidget(refresh,0,Qt::AlignLeft);
                auto reload=[this,section,refresh]{
                    refresh->setEnabled(false);refresh->setText(UiText::CheckingDevices());
                    QTimer::singleShot(0,section,[this,section,refresh]{
                        for(bool input:{true,false}){
                            const auto key=input?QStringLiteral("input"):QStringLiteral("output");
                            auto* combo=section->findChild<QComboBox*>("device-"+key);if(!combo)continue;
                            auto& saved=input?inputDevice:outputDevice;
                            const auto list=input?QMediaDevices::audioInputs():QMediaDevices::audioOutputs();
                            const auto def=input?QMediaDevices::defaultAudioInput():QMediaDevices::defaultAudioOutput();
                            {QSignalBlocker block(combo);combo->clear();combo->addItem(def.isNull()?UiText::SystemDefault():UiText::SystemDefault2()+def.description()+")",QByteArray());
                             for(const auto& d:list)combo->addItem(d.description(),d.id());
                             if(input && !saved.isEmpty() && combo->findData(saved)<0)combo->addItem(UiText::SelectedMicrophoneUnavailable(),saved);
                             combo->setCurrentIndex(qMax(0,combo->findData(saved)));}
                        }
                        if(auto* w=section->findChild<QWidget*>("audioCheck"))static_cast<AudioCheck*>(w)->devices(inputDevice,outputDevice);
                        refresh->setText(UiText::RefreshDeviceList());refresh->setEnabled(true);
                    });
                };
                auto* devices=new QMediaDevices(section);
                connect(refresh,&QPushButton::clicked,section,reload);
                connect(devices,&QMediaDevices::audioInputsChanged,section,reload);
                connect(devices,&QMediaDevices::audioOutputsChanged,section,reload);
            }
            else device(UiText::Camera(),QMediaDevices::videoInputs(),&cameraDevice,"camera");
            QSettings prefs(dataPath+"/desktop.ini",QSettings::IniFormat);
            if(view=="video"){
                body->addSpacing(21);heading(UiText::Effects());body->addSpacing(3);auto* row=new QHBoxLayout;row->setSpacing(12);body->addLayout(row);
                addEffectCards(row,section);
                row->addStretch();
            }else{
                body->addSpacing(12);body->addWidget(text(UiText::MicrophoneProcessing(),"font-weight:500;font-size:15px"));body->addSpacing(6);body->addWidget(text(UiText::NoiseSuppression(),"font-size:12px;color:#b9b9b9"));
                auto* engines=Ui::select(UiText::NoiseSuppression());engines->setFixedHeight(38);
                engines->addItem("GTCRN","gtcrn");engines->addItem("RNNoise","rnnoise");engines->addItem("WebRTC","browser");engines->addItem(UiText::Off(),"off");
                engines->setCurrentIndex(qMax(0,engines->findData(prefs.value("noise",true).toBool()?prefs.value("engine","gtcrn"):QVariant("off"))));
                body->addWidget(engines);body->addSpacing(6);
                auto* check=new AudioCheck(inputDevice,outputDevice,inCall,[engines]{return engines->currentData().toString();});check->setObjectName("audioCheck");body->addWidget(check);
                for(auto* c:section->findChildren<QComboBox*>())connect(c,&QComboBox::currentIndexChanged,check,[this,check]{check->devices(inputDevice,outputDevice);});
                connect(engines,&QComboBox::currentIndexChanged,engines,[this,engines]{QSettings p(dataPath+"/desktop.ini",QSettings::IniFormat);QString engine=engines->currentData().toString();p.setValue("noise",engine!="off");if(engine!="off")p.setValue("engine",engine);if(media)media->setProcessing(engine!="off",p.value("echo",true).toBool(),p.value("agc",false).toBool(),engine);});
            }
        }else if(view=="keys"){renderKeys(body);}
        else if(view=="overlay"){renderOverlaySettings(body);}
        else if(view=="channels"){
            if(allowed("manage_server")){
                auto* identity=new WorkspaceIdentity(api,workspace,[this]{return selectAvatar(this,true);},[this]{refresh();});
                identity->setFeedback([this](QString issue){note(issue);});
                body->addWidget(identity);body->addSpacing(18);
            }
            if(!allowed("manage_server")&&!allowed("manage_channels"))body->addWidget(text(UiText::ChannelsAreManagedByTheOwnerAnd()));
            if(allowed("manage_channels"))renderAdmin(body,"channels");
            if(self["role"]=="owner"){body->addSpacing(14);renderAdmin(body,"files");}
        }else if(view=="roles"){
            auto* split=new RoleColumns;body->addWidget(split);
            const auto blockTitle=[](QVBoxLayout* box,const QString& caption){
                box->addWidget(text(caption,"font-size:14px;font-weight:500"));box->addSpacing(6);
            };
            auto* roles=split->definitions;
            blockTitle(roles,UiText::ManageRoles());renderAdmin(roles,"roles");
            if(allowed("manage_server")){
                roles->addSpacing(26);blockTitle(roles,UiText::Invitations());
                roles->addWidget(new InvitationSettings(api,workspace["invitations"].toArray(),[this]{refresh();}));
            }
            blockTitle(split->people,UiText::ManageMembers());renderAdmin(split->people,"members");
        }
    }
    body->addStretch();layoutForWidth();fade(page);
    if(oldScroll>0)QTimer::singleShot(0,scroll,[scroll,oldScroll]{scroll->verticalScrollBar()->setValue(oldScroll);});
}

namespace {
class MemberCardPanel final : public QFrame {
public:
    explicit MemberCardPanel(QWidget* parent):QFrame(parent){}
    void openAt(QPoint global){
        anchor=parentWidget()->mapFromGlobal(global);
        previousFocus=QApplication::focusWidget();
        fit();
        show();raise();setFocus(Qt::OtherFocusReason);
        qApp->installEventFilter(this);
    }
    void fit(){
        adjustSize();
        const auto bounds=parentWidget()->rect();
        move(qBound(0,anchor.x(),qMax(0,bounds.width()-width()-8)),
             qBound(0,anchor.y(),qMax(0,bounds.height()-height()-8)));
        if(isVisible())raise();
    }
protected:
    void paintEvent(QPaintEvent*) override{
        QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);painter.setBrush(QColor("#252525"));painter.drawRoundedRect(rect(),14,14);
    }
    void hideEvent(QHideEvent* event) override{
        qApp->removeEventFilter(this);QFrame::hideEvent(event);
    }
    bool eventFilter(QObject* object,QEvent* event) override{
        if(!isVisible())return false;
        if(object==parentWidget() && event->type()==QEvent::Resize){fit();return false;}
        auto* target=qobject_cast<QWidget*>(object);
        if(!target || target->window()!=window())return false;
        if(event->type()==QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape){
            close();
            if(previousFocus&&previousFocus->isVisible()&&previousFocus->isEnabled())previousFocus->setFocus(Qt::OtherFocusReason);
            return true;
        }
        if(event->type()==QEvent::MouseButtonPress && target!=this && !isAncestorOf(target) &&
           !rect().contains(mapFromGlobal(static_cast<QMouseEvent*>(event)->globalPosition().toPoint()))){
            close();
        }
        return false;
    }
    bool event(QEvent* event) override{
        const auto handled=QFrame::event(event);
        if(event->type()==QEvent::LayoutRequest && isVisible())fit();
        return handled;
    }
private:
    QPoint anchor;
    QPointer<QWidget> previousFocus;
};
}

void DesktopWindow::closeParticipantMenu(){
    if(participantCard)participantCard->close();
    participantCard.clear();
}

void DesktopWindow::memberMenu(QString id,QPoint pos,bool allowSelf){
    const bool own=id==selfId;
    if((own&&!allowSelf) || id.isEmpty())return;
    auto m=byId(workspace.value("members").toArray(),id);if(m.isEmpty())return;
    closeParticipantMenu();
    auto* panel=new MemberCardPanel(this);participantCard=panel;
    panel->setObjectName("participantMenu");panel->setProperty("memberId",id);
    panel->setAttribute(Qt::WA_DeleteOnClose);panel->setFixedWidth(252);panel->setFocusPolicy(Qt::StrongFocus);
    panel->setAccessibleName(UiText::Member()+m["name"].toString());
    panel->setStyleSheet("QPushButton{background:transparent;border:0;border-radius:8px;min-height:36px;padding:0 8px;text-align:left;font-size:12px}"
                         "QPushButton:hover,QPushButton:focus{background:#353535}"
                         "QSlider{background:transparent;border:0;padding:0} QSlider::groove:horizontal{height:4px;background:#444;border-radius:2px}"
                         "QSlider::sub-page:horizontal{background:#66aaf0;border-radius:2px}"
                         "QSlider::handle:horizontal{margin:-6px 0;width:12px;background:#66aaf0;border-radius:8px;border:2px solid #252525}");
    auto* layout=new QVBoxLayout(panel);layout->setContentsMargins(12,12,12,12);layout->setSpacing(0);
    auto* identity=new QHBoxLayout;identity->setContentsMargins(0,0,0,10);identity->setSpacing(8);
    auto* portrait=new QLabel;portrait->setFixedSize(42,42);
    portrait->setPixmap(avatar(m["name"].toString(),avatars.value(id),42));identity->addWidget(portrait);
    auto* caption=new QVBoxLayout;caption->setSpacing(2);caption->setAlignment(Qt::AlignVCenter);
    identity->addLayout(caption,1);layout->addLayout(identity);
    const auto name=m["name"].toString();
    auto* nick=text({},"font-size:14px;font-weight:500;background:transparent");
    nick->setTextFormat(Qt::PlainText);nick->setToolTip(name);
    nick->setText(nick->fontMetrics().elidedText(name,Qt::ElideRight,176));caption->addWidget(nick);
    auto* online=text(UiText::MemberOnline(),"color:#83d1a5;font-size:11px;background:transparent");
    online->setObjectName("participantOnline");caption->addWidget(online);
    online->setVisible(workspace["onlineMembers"].toArray().contains(id));
    ParticipantRoles::Save assign;
    if(!own&&self["role"]=="owner"&&m["role"]!="owner"&&allowed("manage_roles")){
        assign=[this,panel,id,origin=api.server](QJsonArray ids){
            if(origin!=api.server){panel->close();return;}
            auto* tags=panel->findChild<QScrollArea*>("participantRoles");
            if(!tags||!tags->isEnabled())return;
            tags->setEnabled(false);
            api.request("PUT","/api/members/"+enc(id)+"/roles",{{"roleIds",ids}},
                [this,guard=QPointer<QFrame>(panel),tags,ids,origin](QJsonObject,QString issue){
                    if(api.server!=origin)return;
                    if(guard){
                        tags->setEnabled(true);
                        if(issue.isEmpty()){
                            static_cast<ParticipantRoles*>(tags)->showRoles(ids);
                            static_cast<MemberCardPanel*>(guard.data())->fit();
                        }
                    }
                    if(issue.isEmpty())refresh();else note(issue);
                });
        };
    }
    auto* tags=new ParticipantRoles(m,workspace["roles"].toArray(),assign);
    layout->addWidget(tags);
    const bool editable=!own && m["role"]!="owner" && (self["role"]=="owner" || m["blocked"].toBool() || !m["permissions"].toArray().contains("manage_roles"));
    bool voice=false;
    for(auto room:workspace["presence"].toObject())
        for(auto p:room.toObject()["people"].toArray())if(p.toObject()["identity"].toString().section('.',0,0)==id)voice=true;
    if(inCall && callOrigin==api.server.toString())
        for(auto p:liveRoster)if(p.toObject()["identity"].toString().section('.',0,0)==id)voice=true;
    if((voice&&!own)||(editable&&allowed("manage_chat")))layout->addSpacing(14);
    if(voice&&!own && (!inCall || callOrigin==api.server.toString())){
        const QString key="volume/"+api.server.toString()+"/"+id;
        auto* label=text("","font-size:11px;padding:8px");layout->addWidget(label);
        auto* slider=new QSlider(Qt::Horizontal);slider->setFixedHeight(24);slider->setCursor(Qt::PointingHandCursor);slider->setAccessibleName(UiText::VoiceVolume());slider->setRange(0,40);slider->setPageStep(2);
        slider->setValue(qRound(QSettings(dataPath+"/desktop.ini",QSettings::IniFormat).value(key,100).toInt()/5.));
        const auto changeLabel=[label](int step){label->setText(QString(UiText::VoiceVolume1()).arg(step*5));};
        changeLabel(slider->value());auto* range=new QHBoxLayout;range->setContentsMargins(8,0,8,8);range->addWidget(slider);layout->addLayout(range);
        connect(slider,&QSlider::valueChanged,panel,[this,id,key,changeLabel](int value){
            changeLabel(value);if(media && inCall && callOrigin==api.server.toString())media->setVolume(id,value*5);
            QSettings(dataPath+"/desktop.ini",QSettings::IniFormat).setValue(key,value*5);
        });
    }
    auto* error=text("","color:#efaaaa;font-size:12px");error->setWordWrap(true);error->hide();
    auto menuButton=[](QString caption,QString glyph,bool danger=false){
        auto* button=new QPushButton;
        button->setAccessibleName(caption);button->setCursor(Qt::PointingHandCursor);
        auto* row=new QHBoxLayout(button);row->setContentsMargins(8,0,8,0);row->setSpacing(10);
        auto color=QColor(danger?"#e3a5a5":"#eeeeee");
        auto* icon=new QLabel;icon->setPixmap(tintedIcon(glyph,color).pixmap(16,16));row->addWidget(icon);
        auto* label=new QLabel(caption);label->setStyleSheet("background:transparent;font-size:12px;color:"+color.name());
        row->addWidget(label,1);
        for(auto* child:{label,icon})child->setAttribute(Qt::WA_TransparentForMouseEvents);
        return button;
    };
    auto action=[this,panel,error,id,menuButton](QLayout* dest,QString caption,QString op,int seconds=0){
        static const QHash<QString,QString> icons={{"mute_mic","mic-off"},{"mute_camera","camera-off"},{"mute_screen","screen"},{"kick","exit"}};
        auto* button=seconds?new QPushButton(caption):menuButton(caption,icons.value(op,"chat"),op=="kick");dest->addWidget(button);
        connect(button,&QPushButton::clicked,panel,[this,panel,error,id,op,seconds]{
            for(auto* b:panel->findChildren<QPushButton*>())b->setEnabled(false);
            api.request("POST","/api/members/"+enc(id)+"/moderate",{{"action",op},{"seconds",seconds}},
                [this,ptr=QPointer<QFrame>(panel),error](QJsonObject,QString issue){
                    if(issue.isEmpty()){if(ptr)ptr->close();refresh();return;}
                    if(!ptr)return;
                    error->setText(issue);error->show();
                    for(auto* b:ptr->findChildren<QPushButton*>())b->setEnabled(true);
                    static_cast<MemberCardPanel*>(ptr.data())->fit();
                });
        });
    };
    const bool chat=editable&&allowed("manage_chat");
    if(chat){
        if(m["chatMutedUntil"].toInteger()>QDateTime::currentMSecsSinceEpoch())action(layout,UiText::AllowPosting(),"unmute");
        else{
            auto* select=menuButton(UiText::RestrictPosting(),"chat");select->setCheckable(true);layout->addWidget(select);
            auto* durations=new QWidget;auto* options=new QGridLayout(durations);options->setDefaultPositioning(2,Qt::Horizontal);
            options->setContentsMargins(8,5,8,5);options->setSpacing(5);
            action(options,UiText::Value15Minutes(),"mute",900);action(options,UiText::Value1Hour(),"mute",3600);
            action(options,UiText::Value24Hours(),"mute",86400);action(options,UiText::Value1Week(),"mute",604800);
            layout->addWidget(durations);durations->hide();
            connect(select,&QPushButton::toggled,panel,[panel,durations](bool on){durations->setVisible(on);panel->fit();});
        }
    }
    if(voice&&editable&&allowed("kick_members")){
        action(layout,UiText::MuteMicrophone(),"mute_mic");
        action(layout,UiText::TurnOffCamera(),"mute_camera");
        action(layout,UiText::StopScreenSharing2(),"mute_screen");
        action(layout,UiText::DisconnectFromVoice(),"kick");
    }
    layout->addWidget(error);
    panel->openAt(pos);
}

void DesktopWindow::updateMessageRows(){
    QPointer<QPlainTextEdit> oldEditor=qobject_cast<QPlainTextEdit*>(QApplication::focusWidget());
    const bool editing=oldEditor && oldEditor->objectName()=="editMessageText" && messages->isAncestorOf(oldEditor);
    const int cursor=editing?oldEditor->textCursor().position():0;
    const int anchor=editing?oldEditor->textCursor().anchor():0;
    auto* sb=messages->verticalScrollBar();
    const int old=sb->value();
    const bool bottom=messages->count()==0 || old==sb->maximum();
    auto* firstVisible=messages->itemAt(1,0);
    const QString firstId=firstVisible?firstVisible->data(Qt::UserRole).toJsonObject()["id"].toString():QString();
    const int firstY=firstVisible?messages->visualItemRect(firstVisible).top():0;
    QSet<QString> wanted;
    for(const auto entry:lastMessages)wanted.insert(entry.toObject()["id"].toString());
    for(int i=messages->count()-1;i>=0;--i){
        if(!wanted.contains(messages->item(i)->data(Qt::UserRole).toJsonObject()["id"].toString()))
            delete messages->takeItem(i);
    }
    QHash<QString,LinkCard*> previews;
    int index=0;
    QHash<QString,QPixmap> messageAvatars;
    const bool restricted=self["chatMutedUntil"].toDouble()>QDateTime::currentMSecsSinceEpoch();
    for(auto v:lastMessages){
        auto m=v.toObject();auto id=m.value("id").toString(),name=m.value("name").toString(),author=m.value("authorId").toString();
        auto* item=messages->item(index);
        if(!item || item->data(Qt::UserRole).toJsonObject()["id"]!=id){
            item=new QListWidgetItem;
            messages->insertItem(index,item);
        }
        ++index;
        auto reply=m["replyTo"].toString().isEmpty()?QJsonObject{}:Ui::byId(lastMessages,m["replyTo"].toString());
        if(reply.isEmpty())reply=m["reply"].toObject();
        const QJsonObject context{{"language",profile["language"]},{"reply",reply},{"blocked",self["blocked"]},{"roles",self["roleIds"]},{"role",self["role"]},
            {"self",selfId},{"write",compose->isEnabled()},{"restricted",restricted},{"manage",allowed("manage_chat")}};
        const bool editingRow=!id.isEmpty() && editOriginal["id"]==id;
        int selection=-1,length=0;bool restoreFocus=false,selectedAll=false;
        if(auto* row=messages->itemWidget(item)){
            if(item->data(Qt::UserRole).toJsonObject()==m && item->data(Qt::UserRole+1).toJsonObject()==context
               && !editingRow && !row->findChild<QWidget*>("editMessageText")){
                auto* pic=row->findChild<QLabel*>("messageAvatar");
                if(pic && pic->property("sourceKey").toLongLong()!=avatars.value(author).cacheKey()){
                    pic->setPixmap(avatar(name,avatars.value(author),MessageRow::avatarSize));
                    pic->setProperty("sourceKey",avatars.value(author).cacheKey());
                }
                continue;
            }
            if(auto* label=row->findChild<QTextBrowser*>("messageBody");label && label->textCursor().hasSelection() && item->data(Qt::UserRole).toJsonObject()["text"]==m["text"]){
                const auto cursor=label->textCursor();selection=cursor.anchor();length=cursor.position()-cursor.anchor();restoreFocus=label->hasFocus();
                selectedAll=cursor.selectionStart()==0&&cursor.selectionEnd()==label->document()->characterCount()-1;
            }
            for(auto* widget:row->findChildren<QWidget*>("linkPreview")){
                auto* card=static_cast<LinkCard*>(widget);
                previews.insert(card->property("messageLink").toString(),card);
                card->detach(messages);
            }
            for(const auto& type:{QStringLiteral("audioAttachment"),QStringLiteral("videoAttachment")})
                for(auto* card:row->findChildren<QWidget*>(type)){card->hide();card->setParent(messages);}
        }
        item->setText(m.value("text").toString());item->setForeground(Qt::transparent);item->setData(Qt::UserRole,m);
        item->setData(Qt::UserRole+1,context);
        auto* row=new MessageRow;row->setAccessibleName(UiText::MessageFrom()+name);
        const auto avatarKey=author+QChar::Null+name;
        auto picture=messageAvatars.constFind(avatarKey);
        if(picture==messageAvatars.cend())picture=messageAvatars.insert(avatarKey,avatar(name,avatars.value(author),MessageRow::avatarSize));
        auto* pic=row->portrait;pic->setProperty("sourceKey",avatars.value(author).cacheKey());pic->setPixmap(picture.value());
        auto* b=row->body;auto* meta=row->heading;
        const auto nickname=[this](const QString& name,const QString& author,const QString& style){
            auto* label=text(name,Ui::nicknameStyle(Ui::byId(workspace["members"].toArray(),author),style));
            label->setProperty("nicknameAuthor",author);label->setProperty("nicknameStyle",style);return label;
        };
        meta->addWidget(nickname(name,author,"font-size:13px;font-weight:500"));meta->addWidget(text(UiText::locale().toString(QDateTime::fromMSecsSinceEpoch(m.value("createdAt").toInteger()),"d MMM, HH:mm")+(m.contains("editedAt")?UiText::Edited():""),"font-size:10px;color:#737373"));meta->addStretch();
        if(!m["deleted"].toBool() && !m["replyTo"].toString().isEmpty()){
            auto* quote=new QWidget;
            quote->setAttribute(Qt::WA_StyledBackground);
            quote->setObjectName("quotedMessage");
            quote->setStyleSheet("QWidget#quotedMessage{background:transparent;border-left:2px solid #657b74}");
            auto* lines=new QVBoxLayout(quote);
            lines->setContentsMargins(12,5,10,5);lines->setSpacing(0);
            const QString snippet=reply["deleted"].toBool()?QString::fromUtf8(UiText::MessageDeleted()):reply["text"].toString();
            lines->addWidget(nickname(reply["name"].toString(),reply["authorId"].toString(),"font-size:11px;font-weight:500;color:#aaa"));
            auto* preview=new ElidedQuote(snippet);
            lines->addWidget(preview);
            b->addWidget(quote);
        }
        const bool deleted=m.value("deleted").toBool();
        const QString body=deleted?QString::fromUtf8(UiText::MessageDeleted()):m["text"].toString();
        if(!deleted && editOriginal["id"]==id)renderMessageEdit(b);
        else if(!body.isEmpty()){
            QList<QPair<QString,QUrl>> previewLinks;
            if(!deleted)for(const auto& link:LinkCard::allLinks(body)){
                if(LinkCard::kind(link,api.server)==LinkCard::Kind::None)continue;
                previewLinks.append(link);if(previewLinks.size()==4)break;
            }
            auto* message=new MessageBody(body);row->messageBody=message;
            message->setHtml(MessageText::body(body,deleted?QJsonArray():m["mentions"].toArray(),self,m["format"].toString()));
            if(previewLinks.size()==1&&previewLinks.first().first==body&&m["mentions"].toArray().isEmpty())
                message->setStandaloneLink(body,previewLinks.first().second,m["format"].toString());
            if(selection>=0){
                auto cursor=message->textCursor();const int end=message->document()->characterCount()-1;
                cursor.setPosition(selectedAll?(length<0?end:0):qBound(0,selection,end));
                cursor.setPosition(selectedAll?(length<0?0:end):qBound(0,selection+length,end),QTextCursor::KeepAnchor);
                message->setTextCursor(cursor);
            }
            connect(message,&QTextBrowser::anchorClicked,message,[](const QUrl& url){
                if((url.scheme()=="http"||url.scheme()=="https") && !url.host().isEmpty() && url.userInfo().isEmpty())
                    QDesktopServices::openUrl(url);
            });
            b->addWidget(message);
            for(const auto& link:previewLinks){
                const QString key=id+QChar::Null+link.first;
                auto* card=previews.take(key);
                if(!card)card=new LinkCard(api,selected,id,link,[this]{relayoutChat();});
                card->setProperty("messageLink",key);
                b->addSpacing(7);card->attach(b);
            }
        }
        auto files=m.value("attachments").toArray();if(files.isEmpty()&&m.value("attachment").isObject())files.append(m.value("attachment"));
        if(deleted)files={};
        QJsonArray visuals,others;
        for(auto file:files){
            const QString ext=QFileInfo(file.toObject()["name"].toString()).suffix().toLower();
            if(QStringList{"jpg","jpeg","png","gif","webp","mp4","webm","ogv"}.contains(ext))visuals.append(file);
            else others.append(file);
        }
        if(!visuals.isEmpty()){
            auto* gallery=new QWidget;auto* wrap=new WrapLayout(gallery);wrap->setSpacing(8);
            for(auto file:visuals){
                auto* cell=new QWidget;cell->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);
                auto* inner=new QVBoxLayout(cell);inner->setContentsMargins(0,0,0,0);
                attachmentActions(inner,file.toObject(),visuals);wrap->addWidget(cell);
            }
            b->addSpacing(4);b->addWidget(gallery);
        }
        for(auto file:others){b->addSpacing(4);attachmentActions(b,file.toObject());}
        if(!files.isEmpty())b->addSpacing(8);
        if(!deleted){
            const auto reacts=m["reactions"].toObject();
            if(!reacts.isEmpty()){
                auto* chips=new QHBoxLayout;chips->setSpacing(6);
                for(auto it=reacts.begin();it!=reacts.end();++it){
                    const auto ids=it.value().toArray();
                    if(ids.isEmpty())continue;
                    auto* chip=new QPushButton(it.key()+"  "+QString::number(ids.size()));
                    const bool mine=ids.contains(selfId);
                    chip->setAccessibleName(it.key()+": "+QString::number(ids.size())+". "+(mine?UiText::Remove2():UiText::Add())+UiText::Reaction());
                    QStringList people;
                    for(auto user:ids)people<<byId(workspace["members"].toArray(),user.toString())["name"].toString(UiText::Member2());
                    chip->setToolTip(people.join("\n"));chip->setEnabled(!restricted);
                    chip->setStyleSheet(QString("QPushButton{background:%1;color:%2;border:0;border-radius:10px;padding:5px 9px;font-size:12px} QPushButton:hover{background:#343434;color:white}")
                        .arg(mine?"#344746":"#242424",mine?"#d1f5ed":"#aaa"));
                    chips->addWidget(chip);
                    connect(chip,&QPushButton::clicked,this,[this,id,emoji=it.key()]{toggleReaction(id,emoji);});
                }
                chips->addStretch();b->addLayout(chips);
            }
            const bool writable=compose->isEnabled(), own=author==selfId, removable=own||allowed("manage_chat");
            row->createActions=[this,row,restricted,writable,own,removable,id,m,name]{
                if(!restricted){
                    auto* react=row->actionButton("reaction-solid",UiText::AddReaction(),UiText::AddReaction());
                    connect(react,&QPushButton::clicked,react,[this,id,react]{
                        showEmojiPicker(react,[this,id,gen=channelGeneration](QString emoji){if(gen==channelGeneration)toggleReaction(id,emoji);});
                    });
                    if(writable){
                        auto* reply=row->actionButton("reply-solid",UiText::ReplyToMessage(),UiText::Reply2());
                        connect(reply,&QPushButton::clicked,reply,[this,m]{showReply(m);compose->setFocus();});
                        if(own){
                            auto* edit=row->actionButton("pencil",UiText::EditMessage(),UiText::Edit3());
                            connect(edit,&QPushButton::clicked,edit,[this,m]{beginMessageEdit(m);});
                        }
                    }
                }
                if(removable){
                    auto* remove=row->actionButton("trash-solid",UiText::DeleteMessageFrom()+name,UiText::Delete3());
                    connect(remove,&QPushButton::clicked,remove,[this,id,remove]{
                        if(deleteBusy)return;
                        deleteTarget=id;confirmDelete->setEnabled(true);cancelDelete->setEnabled(true);
                        deleteBanner->adjustSize();
                        QPoint at=remove->mapTo(roomPage,QPoint(remove->width()-deleteBanner->width(),remove->height()+3));
                        at.setX(qBound(0,at.x(),qMax(0,roomPage->width()-deleteBanner->width())));
                        if(at.y()+deleteBanner->height()>roomPage->height())at.setY(at.y()-remove->height()-deleteBanner->height()-6);
                        deleteBanner->move(at);deleteBanner->show();deleteBanner->raise();confirmDelete->setFocus();
                    });
                }
            };
        }
        row->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(row,&QWidget::customContextMenuRequested,row,[this,row,author](QPoint p){memberMenu(author,row->mapToGlobal(p));});
        messages->setItemWidget(item,row);
        if(restoreFocus)if(auto* bodyLabel=row->findChild<QTextBrowser*>("messageBody"))bodyLabel->setFocus();
        if(editing && editOriginal["id"]==id){
            if(auto* editor=row->findChild<QPlainTextEdit*>("editMessageText")){
                auto caret=editor->textCursor();caret.setPosition(qMin(anchor,int(editDraft.size())));
                caret.setPosition(qMin(cursor,int(editDraft.size())),QTextCursor::KeepAnchor);
                editor->setTextCursor(caret);editor->setFocus();
            }
        }
    }
    while(messages->count()>index)delete messages->takeItem(messages->count()-1);
    appendPendingRows();
    qDeleteAll(previews);
    for(const auto& type:{QStringLiteral("audioAttachment"),QStringLiteral("videoAttachment")})
        for(auto* unused:messages->findChildren<QWidget*>(type,Qt::FindDirectChildrenOnly))delete unused;
    if(!replyId.isEmpty()){
        const auto target=byId(lastMessages,replyId);
        if(target.isEmpty()){replyId.clear();replyBanner->hide();}
        else showReply(target);
    }
    sizeMessageRows();
    messages->doItemsLayout();
    if(bottom){messages->scrollToBottom();return;}
    for(int i=0;!firstId.isEmpty()&&i<messages->count();++i){
        auto* item=messages->item(i);
        if(item->data(Qt::UserRole).toJsonObject()["id"].toString()==firstId){
            sb->setValue(sb->value()+messages->visualItemRect(item).top()-firstY);return;
        }
    }
    sb->setValue(old);
}
