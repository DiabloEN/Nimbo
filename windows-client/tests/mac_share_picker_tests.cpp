#include <QtTest>
#include <QtWidgets>
#include "share_picker.h"
#include "interface_text.h"
#include "desktop_style.h"

class SharePickerTests final:public QObject {
    Q_OBJECT
    static QImage sample(){
        QImage image(640,360,QImage::Format_ARGB32_Premultiplied);image.fill(QColor("#263946"));
        QPainter p(&image);
        p.fillRect(0,0,640,36,QColor("#1b252e"));
        p.fillRect(24,60,180,270,QColor("#384e60"));
        p.fillRect(228,60,388,126,QColor("#66979a"));
        p.fillRect(228,206,182,124,QColor("#536a81"));
        p.fillRect(430,206,186,124,QColor("#ac947b"));
        return image;
    }
private slots:
    void initTestCase(){
        QApplication::setStyle("Fusion");
        const QDir assets(QCoreApplication::applicationDirPath()+"/assets");
        for(int weight:{400,500,700})QFontDatabase::addApplicationFont(assets.filePath(QString("Roboto-%1.ttf").arg(weight)));
        QApplication::setFont(QFont("Roboto",10));qApp->setStyleSheet(desktopStyleSheet());
    }
    void previewAndSwitch_data(){QTest::addColumn<QString>("language");QTest::newRow("ru")<<QString("ru");QTest::newRow("en")<<QString("en");}
    void previewAndSwitch(){
        QFETCH(QString,language);UiText::setLanguage(language);
        QWidget parent;parent.resize(1150,780);parent.show();
        int requested=0,cancelled=0;bool exercised=false;QSize requestedPixels;
        MacSharePickerActions actions;
        actions.windows=[] {return QList<MacWindowSource>{{101,"Synthetic document","/Synthetic.app"},{102,"Synthetic unavailable window","/Synthetic.app"}};};
        actions.display=[](QScreen*){return uint32_t(71);};
        actions.cancel=[&](QObject*){++cancelled;};
        actions.thumbnail=[&](quintptr window,uint32_t display,QSize pixels,QObject* context,std::function<void(QImage)> done){
            ++requested;requestedPixels=pixels;QVERIFY(window || display==71);
            QTimer::singleShot(0,context,[window,done]{done(window==102?QImage{}:sample());});
        };
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            QTimer::singleShot(5000,dialog,&QDialog::reject);
            auto* preview=dialog->findChild<QLabel*>("sourcePreview");QVERIFY(preview);
            QTRY_VERIFY(preview->property("thumbnailReady").toBool());
            QVERIFY(requestedPixels.width()>0);QVERIFY(requestedPixels.width()<=640);QVERIFY(requestedPixels.height()<=360);
            QCOMPARE(preview->pixmap().devicePixelRatioF(),preview->devicePixelRatioF());
            QVERIFY(preview->pixmap().deviceIndependentSize().width()<=preview->width());
            QVERIFY(preview->pixmap().deviceIndependentSize().height()<=preview->height());
            auto* confirm=dialog->findChild<QPushButton*>("confirm");QVERIFY(confirm);QVERIFY(!confirm->isEnabled());
            dialog->findChild<QPushButton*>("source")->click();QVERIFY(confirm->isEnabled());
            const int monitorRequests=requested;
            dialog->findChild<QPushButton*>("applicationTab")->click();
            QVERIFY(!confirm->isEnabled());QVERIFY(cancelled>=monitorRequests);
            const auto areas=dialog->findChildren<QLabel*>("sourcePreview");QCOMPARE(areas.size(),2);
            QTRY_VERIFY(areas[0]->property("thumbnailReady").toBool());
            QTRY_VERIFY(areas[1]->property("thumbnailFailed").toBool());
            QVERIFY(!areas[1]->toolTip().isEmpty());
            for(const auto* area:areas){
                QVERIFY(dialog->rect().contains(QRect(area->mapTo(dialog,QPoint()),area->size())));
                QVERIFY(area->width()>80);QCOMPARE(area->height(),94);
            }
            const auto directory=qEnvironmentVariable("NIMBO_QA_PICKER_SCREENSHOTS");
            if(!directory.isEmpty()){QVERIFY(QDir().mkpath(directory));QVERIFY(dialog->grab().save(QDir(directory).filePath("picker-"+language+".png")));}
            exercised=true;dialog->reject();
        });
        QVERIFY(!chooseMacShareSource(&parent,actions));QVERIFY(exercised);QCOMPARE(requested,cancelled);
    }
    void validatesWindowOwner_data(){QTest::addColumn<bool>("changed");QTest::newRow("same-owner")<<false;QTest::newRow("reused-window-id")<<true;}
    void validatesWindowOwner(){
        QFETCH(bool,changed);QWidget parent;parent.resize(1150,780);parent.show();
        int enumerations=0;bool exercised=false;MacSharePickerActions actions;
        actions.windows=[&]{return QList<MacWindowSource>{{101,"Synthetic document","/Synthetic.app",uint32_t(++enumerations>1 && changed?43:42)}};};
        actions.display=[](QScreen*){return uint32_t(1);};actions.cancel=[](QObject*){};
        actions.thumbnail=[](quintptr,uint32_t,QSize,QObject* context,std::function<void(QImage)> done){QTimer::singleShot(0,context,[done]{done(sample());});};
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            QTimer::singleShot(3000,dialog,&QDialog::reject);
            dialog->findChild<QPushButton*>("applicationTab")->click();
            dialog->findChild<QPushButton*>("source")->click();
            dialog->findChild<QPushButton*>("confirm")->click();
            if(changed){QVERIFY(dialog->isVisible());QVERIFY(!dialog->findChild<QPushButton*>("confirm")->isEnabled());dialog->reject();}
            exercised=true;
        });
        const auto result=chooseMacShareSource(&parent,actions);QVERIFY(exercised);QCOMPARE(bool(result),!changed);
        if(result)QCOMPARE(result->window.description(),QString("Synthetic document"));
    }
    void switchDropsPendingPreview(){
        QWidget parent;parent.resize(1150,780);parent.show();
        QPointer<QObject> oldContext;int completions=0,cancellations=0;bool checked=false;
        MacSharePickerActions actions;actions.windows=[]{return QList<MacWindowSource>{};};
        actions.display=[](QScreen*){return uint32_t(1);};actions.cancel=[&](QObject*){++cancellations;};
        actions.thumbnail=[&](quintptr,uint32_t,QSize,QObject* context,std::function<void(QImage)> done){
            oldContext=context;QTimer::singleShot(150,context,[&,done]{++completions;done(sample());});
        };
        QTimer::singleShot(0,qApp,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);
            QTimer::singleShot(3000,dialog,&QDialog::reject);
            QTRY_VERIFY(oldContext);dialog->findChild<QPushButton*>("applicationTab")->click();
            QTRY_VERIFY(oldContext.isNull());QTest::qWait(200);QCOMPARE(completions,0);QVERIFY(cancellations>0);
            checked=true;dialog->reject();
        });
        QVERIFY(!chooseMacShareSource(&parent,actions));QVERIFY(checked);
    }
};
QTEST_MAIN(SharePickerTests)
#include "mac_share_picker_tests.moc"
