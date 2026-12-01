#include <QtTest>
#include <QtWidgets>
#include "share_picker.h"
#include "interface_text.h"
#include "desktop_style.h"

class ScreenPermissionTests final:public QObject {
    Q_OBJECT
private slots:
    void initTestCase(){
        QApplication::setStyle("Fusion");
        const QDir assets(QCoreApplication::applicationDirPath()+"/assets");
        for(int weight:{400,500,700})QFontDatabase::addApplicationFont(assets.filePath(QString("Roboto-%1.ttf").arg(weight)));
        QApplication::setFont(QFont("Roboto",10));
        qApp->setStyleSheet(desktopStyleSheet());
    }
    void productionLayout_data(){QTest::addColumn<QString>("language");QTest::newRow("ru")<<QString("ru");QTest::newRow("en")<<QString("en");}
    void productionLayout(){
        QFETCH(QString,language);UiText::setLanguage(language);
        QWidget parent;parent.resize(1150,780);parent.setStyleSheet(desktopStyleSheet());parent.show();
        bool checked=false;
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            QTimer::singleShot(3000,dialog,&QDialog::reject);
            dialog->findChild<QPushButton*>("screenPermissionRetry")->click();
            QTest::qWait(50);
            for(const auto* name:{"screenPermissionTitle","screenPermissionInstructions","screenPermissionStatus"}){
                auto* label=dialog->findChild<QLabel*>(name);QVERIFY(label);QVERIFY(label->isVisible());
                QVERIFY2(label->height()>=label->heightForWidth(label->width()),name);
                QVERIFY(dialog->rect().contains(QRect(label->mapTo(dialog,QPoint(0,0)),label->size())));
            }
            const auto buttons=dialog->findChildren<QPushButton*>();
            for(auto* a:buttons){QVERIFY(a->isVisible());QVERIFY(a->width()>=a->minimumSizeHint().width());
                const QRect ar(a->mapTo(dialog,QPoint(0,0)),a->size());QVERIFY(dialog->rect().contains(ar));
                for(auto* b:buttons)if(a!=b)QVERIFY(!ar.intersects(QRect(b->mapTo(dialog,QPoint(0,0)),b->size())));
            }
            const auto directory=qEnvironmentVariable("NIMBO_QA_PERMISSION_SCREENSHOTS");
            if(!directory.isEmpty()){QVERIFY(QDir().mkpath(directory));QVERIFY(dialog->grab().save(QDir(directory).filePath("permission-"+language+".png")));}
            qInfo()<<"production dialog"<<language<<dialog->size()<<"DPR"<<dialog->devicePixelRatioF();
            checked=true;dialog->reject();
        });
        QVERIFY(!ensureMacScreenCaptureAccess(&parent,{[]{return false;},[]{return false;},[]{return false;},[]{return false;}}));QVERIFY(checked);
    }
    void restartFailureKeepsDialogOpen(){
        int restarts=0;bool exercised=false;
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            QTimer::singleShot(2000,dialog,&QDialog::reject);
            dialog->findChild<QPushButton*>("screenPermissionRestart")->click();
            QVERIFY(dialog->isVisible());QVERIFY(dialog->findChild<QLabel*>("screenPermissionStatus")->isVisible());
            exercised=true;dialog->reject();
        });
        QVERIFY(!ensureMacScreenCaptureAccess(nullptr,{[]{return false;},[]{return false;},[]{return false;},[&]{++restarts;return false;}}));
        QVERIFY(exercised);QCOMPARE(restarts,1);
    }
    void restartSuccessDismissesPicker(){
        int restarts=0;
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            QTimer::singleShot(2000,dialog,&QDialog::reject);dialog->findChild<QPushButton*>("screenPermissionRestart")->click();
        });
        QVERIFY(!ensureMacScreenCaptureAccess(nullptr,{[]{return false;},[]{return false;},[]{return false;},[&]{++restarts;return true;}}));QCOMPARE(restarts,1);
    }
    void grantedDoesNotRequest(){
        int requests=0,settings=0;
        QVERIFY(ensureMacScreenCaptureAccess(nullptr,{[]{return true;},[&]{++requests;return true;},[&]{++settings;return true;}}));
        QCOMPARE(requests,0);QCOMPARE(settings,0);
    }
    void deniedSettingsFailureAndCancel(){
        UiText::setLanguage("ru");int requests=0,settings=0;bool exercised=false;
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            QTimer::singleShot(2000,dialog,&QDialog::reject);
            QCOMPARE(dialog->objectName(),QString("screenPermissionDialog"));
            QVERIFY(dialog->findChild<QLabel*>("screenPermissionInstructions")->text().contains("⌘Q"));
            dialog->findChild<QPushButton*>("screenPermissionSettings")->click();
            QVERIFY(!dialog->findChild<QLabel*>("screenPermissionStatus")->text().isEmpty());
            dialog->findChild<QPushButton*>("screenPermissionRetry")->click();
            QVERIFY(dialog->findChild<QLabel*>("screenPermissionStatus")->text().contains("запуску"));
            exercised=true;dialog->findChild<QPushButton*>("screenPermissionCancel")->click();
        });
        QVERIFY(!ensureMacScreenCaptureAccess(nullptr,{[]{return false;},[&]{++requests;return false;},[&]{++settings;return false;}}));
        QVERIFY(exercised);QCOMPARE(requests,1);QCOMPARE(settings,1);
    }
    void requestGrantStillNeedsPreflight(){
        UiText::setLanguage("en");bool visible=false;
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            visible=true;QVERIFY(dialog->findChild<QLabel*>("screenPermissionInstructions")->text().contains("restart"));
            dialog->reject();
        });
        QVERIFY(!ensureMacScreenCaptureAccess(nullptr,{[]{return false;},[]{return true;},[]{return true;}}));
        QVERIFY(visible);
    }
    void retryAfterSettingsContinues(){
        bool allowed=false;int requests=0,settings=0;
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            QTimer::singleShot(2000,dialog,&QDialog::reject);
            dialog->findChild<QPushButton*>("screenPermissionSettings")->click();
            dialog->findChild<QPushButton*>("screenPermissionRetry")->click();
        });
        QVERIFY(ensureMacScreenCaptureAccess(nullptr,{[&]{return allowed;},[&]{++requests;return false;},[&]{++settings;allowed=true;return true;}}));
        QCOMPARE(requests,1);QCOMPARE(settings,1);
    }
};
QTEST_MAIN(ScreenPermissionTests)
#include "mac_screen_permission_tests.moc"
