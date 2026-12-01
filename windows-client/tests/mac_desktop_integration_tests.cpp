#include "window.h"
#include "message_input.h"
#include "profile.h"
#include "version.h"
#include <QtWidgets>
#include <QtTest>
#include <mach/mach.h>

// Existing production friendship also serves this separate macOS test executable.
class NativeDesktopTests final : public QObject {
    Q_OBJECT
    QString artifacts;
    QFile samples;
    QElapsedTimer clock;
    quint64 base=0;
    void sample(const QString& state,int cycle,DesktopWindow* window=nullptr) {
        task_vm_info_data_t info{};mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
        QVERIFY(task_info(mach_task_self(),TASK_VM_INFO,reinterpret_cast<task_info_t>(&info),&count)==KERN_SUCCESS);
        if(!base)base=info.phys_footprint;
        QJsonObject data{{"state",state},{"cycle",cycle},{"elapsedMs",clock.elapsed()},
            {"physicalFootprintBytes",double(info.phys_footprint)},{"deltaBytes",double(qint64(info.phys_footprint)-qint64(base))},
            {"pid",double(QCoreApplication::applicationPid())},{"architecture",QSysInfo::currentCpuArchitecture()},
            {"version",QCoreApplication::applicationVersion()},{"debugger",false}};
        if(window){
            data["ownedWidgets"]=window->findChildren<QWidget*>().size();
            data["mediaSession"]=bool(window->media);data["videoFrames"]=window->trackFrames.size();
            data["attachmentPreview"]=bool(window->attachmentViewer);data["streamViewer"]=bool(window->viewer);
            data["overlay"]=bool(window->gameOverlay);data["overlayObserver"]=bool(window->overlayForeground);
            data["voiceTimer"]=window->voiceControlTimer.isActive();
        }
        samples.write(QJsonDocument(data).toJson(QJsonDocument::Compact)+"\n");samples.flush();
        qInfo().noquote()<<state<<"cycle"<<cycle<<"physical footprint MiB"<<double(info.phys_footprint)/1048576.;
    }
    void capture(DesktopWindow& window,const QString& name){
        QCoreApplication::processEvents();
        QVERIFY2(window.grab().save(artifacts+"/"+name+".png"),qPrintable(name));
    }
    static bool contains(const DesktopWindow& window,const QString& text){
        for(const auto& item:window.lastMessages)if(item.toObject()["text"]==text)return true;
        return false;
    }
    static void selectText(DesktopWindow& window){
        for(int i=0;i<window.channels->count();++i){
            if(window.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="text"){
                window.channels->setCurrentRow(i);return;
            }
        }
        QFAIL("Local fixture has no text channel");
    }
private slots:
    void initTestCase(){
        QApplication::setStyle("Fusion");
        QCoreApplication::setOrganizationName("Nimbo QA");
        QCoreApplication::setApplicationName("Nimbo macOS integration tests");
        QCoreApplication::setApplicationVersion(NIMBO_DESKTOP_VERSION);
        artifacts=qEnvironmentVariable("NIMBO_QA_ARTIFACTS");QVERIFY(!artifacts.isEmpty());
        QVERIFY(QDir().mkpath(artifacts));samples.setFileName(artifacts+"/desktop-memory.jsonl");
        QVERIFY(samples.open(QIODevice::WriteOnly));clock.start();
        QVERIFY(QFile::exists(QCoreApplication::applicationDirPath()+"/assets/room-preview.png"));
    }
    void realDesktopChatSettingsAndLifecycle(){
        const QUrl server(qEnvironmentVariable("NIMBO_NATIVE_TEST_URL"));
        QVERIFY(server.scheme()=="http" && server.host()=="127.0.0.1");
        const auto code=qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE");QVERIFY(!code.isEmpty());
        QTemporaryDir ownerDir,peerDir;QVERIFY(ownerDir.isValid() && peerDir.isValid());
        auto owner=std::make_unique<DesktopWindow>(ownerDir.path(),true);
        owner->resize(1264,784);owner->show();
        owner->address->setText(server.toString());owner->nickname->setText("Тестер Mac");owner->password->setText(code);
        // Exercise the shipped login handler, including profile creation and the real session API.
        QTest::mouseClick(owner->loginButton,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!owner->selfId.isEmpty() && !owner->rooms.isEmpty(),10000);
        QCOMPARE(owner->self["role"].toString(),QString("owner"));
        QVERIFY(QFileInfo::exists(ownerDir.filePath("profiles.dpapi")));
        QString invitation,error;bool done=false;
        owner->api.request("POST","/api/invitations",{{"seconds",3600},{"singleUse",false}},[&](QJsonObject result,QString issue){invitation=result["code"].toString();error=issue;done=true;});
        QTRY_VERIFY_WITH_TIMEOUT(done,5000);QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(!invitation.isEmpty());
        auto peer=std::make_unique<DesktopWindow>(peerDir.path(),true);
        peer->resize(1264,784);peer->setAttribute(Qt::WA_DontShowOnScreen);peer->show();
        peer->address->setText(server.toString());peer->nickname->setText("Собеседник QA");peer->password->setText(invitation);
        peer->loginButton->click();QTRY_VERIFY_WITH_TIMEOUT(!peer->selfId.isEmpty() && !peer->rooms.isEmpty(),10000);
        QVERIFY(peer->selfId!=owner->selfId);selectText(*owner);selectText(*peer);
        QCOMPARE(owner->selected,peer->selected);QVERIFY(!owner->selected.isEmpty());
        const QString first="Привет с Mac — тест оригинального чата 0.3.61";
        const QString second="Ответ второго участника через сервер Nimbo";
        owner->compose->setPlainText(first);QTest::keyClick(owner->compose,Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(contains(*owner,first) && contains(*peer,first),10000);
        peer->compose->setPlainText(second);peer->sendButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(contains(*owner,second) && contains(*peer,second),10000);
        QJsonObject history;done=false;error.clear();
        peer->api.request("GET","/api/messages?paged=1&channel="+QString::fromLatin1(QUrl::toPercentEncoding(peer->selected)),{},[&](QJsonObject result,QString issue){history=result;error=issue;done=true;});
        QTRY_VERIFY_WITH_TIMEOUT(done,5000);QVERIFY2(error.isEmpty(),qPrintable(error));
        QCOMPARE(history["messages"].toArray().size(),2);
        owner->openView("general");auto* language=owner->findChild<QComboBox*>("profileLanguage");QVERIFY(language);
        language->setCurrentIndex(language->findData("ru"));QCOMPARE(UiText::locale().language(),QLocale::Russian);
        owner->openView("room");QTRY_VERIFY_WITH_TIMEOUT(contains(*owner,second),5000);capture(*owner,"chat-ru");
        // These are the original widgets; settings pages must be destroyed when returning to chat.
        for(const QString locale:{"ru","en"}){
            owner->openView("general");language=owner->findChild<QComboBox*>("profileLanguage");QVERIFY(language);
            language->setCurrentIndex(language->findData(locale));
            QCOMPARE(owner->profile["language"].toString(),locale);
            for(const QString view:{"general","profile","audio","video","channels","keys","overlay"}){
                owner->openView(view);QTest::qWait(100);capture(*owner,view+"-"+locale);
            }
            owner->openView("room");QTRY_VERIFY_WITH_TIMEOUT(contains(*owner,second),5000);capture(*owner,"chat-"+locale);
        }
        QCOMPARE(owner->compose->placeholderText(),QStringLiteral("Write a message… @ to mention"));
        QTest::qWait(1000);sample("quiet-chat",0,owner.get());
        for(int cycle=1;cycle<=5;++cycle){
            for(const QString view:{"profile","general","audio","video","channels","roles","keys","overlay"}){
                owner->openView(view);QPointer<QWidget> page=owner->detailLayout->itemAt(0)->widget();QVERIFY(page);
                owner->openView("room");QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
                QVERIFY(page.isNull());QCOMPARE(owner->detailLayout->count(),0);
            }
            QTest::qWait(1000);sample("settings-return-to-chat",cycle,owner.get());
            QVERIFY(!owner->media && !owner->viewer && !owner->attachmentViewer && !owner->gameOverlay && !owner->overlayForeground);
            QVERIFY(owner->trackFrames.isEmpty());
        }
        QTest::qWait(30000);sample("settings-return-after-30s",5,owner.get());
        QPointer<QObject> watchedOwner=owner.get(),watchedPeer=peer.get();
        owner->close();peer->close();owner.reset();peer.reset();
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(watchedOwner.isNull() && watchedPeer.isNull());
        QTest::qWait(1000);sample("windows-destroyed",0);
    }
};
QTEST_MAIN(NativeDesktopTests)
#include "mac_desktop_integration_tests.moc"
