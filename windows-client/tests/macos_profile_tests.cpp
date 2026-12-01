#include "profile.h"
#include "key_binding.h"
#include <QFile>
#include <QJsonArray>
#include <stdexcept>
#include <QJsonDocument>
#include <QtTest>

class MacProfileTests final : public QObject {
    Q_OBJECT
private slots:
    void independentCryptoFixture() {
        // Generated independently using Node crypto, the same parameters as WebCrypto.
        const QByteArray fixture=R"({"format":"nimbo-encrypted-profile","version":1,"iterations":600000,"cipher":"AES-256-GCM","kdf":"PBKDF2-SHA256","salt":"ABEiM0RVZneImaq7zN3u/w==","iv":"AAECAwQFBgcICQoL","data":"RxTH1nVI2B2PwAPDXWWZKEtY9a59jxuh+avoJQh335Sa4FqoFxgvX6COKwG8pKistBx4Goae3aujIO1SQIPCUdYccPmsq8zBqKe5nolC7CxRVrZyCtRgH2eicDVF53NxHwLBsoTkClM="})";
        const auto plain=DesktopProfile::open(fixture,QString::fromUtf8("пароль-🔑-test"));
        QCOMPARE(plain["name"].toString(),QString::fromUtf8("Mac ↔ Windows"));
        QVERIFY_EXCEPTION_THROWN(DesktopProfile::open(fixture,"incorrect"),std::runtime_error);
        auto corrupted=QJsonDocument::fromJson(fixture).object();
        auto bytes=QByteArray::fromBase64(corrupted["data"].toString().toLatin1());
        bytes[bytes.size()-1]=char(bytes.back()^1);
        corrupted["data"]=QString::fromLatin1(bytes.toBase64());
        QVERIFY_EXCEPTION_THROWN(DesktopProfile::open(QJsonDocument(corrupted).toJson(),QString::fromUtf8("пароль-🔑-test")),std::runtime_error);
        corrupted=QJsonDocument::fromJson(fixture).object();corrupted["iterations"]=600001;
        QVERIFY_EXCEPTION_THROWN(DesktopProfile::open(QJsonDocument(corrupted).toJson(),QString::fromUtf8("пароль-🔑-test")),std::runtime_error);
    }
    void sealRoundTrip() {
        const QJsonObject profile{{"format","nimbo-profile"},{"version",1},{"name",QString::fromUtf8("Mac ↔ Windows")},
                                  {"avatar",""},{"servers",QJsonArray{}}};
        const auto first=DesktopProfile::seal(profile,QString::fromUtf8("пароль-🔑-test"));
        const auto second=DesktopProfile::seal(profile,QString::fromUtf8("пароль-🔑-test"));
        QVERIFY(first!=second);
        QCOMPARE(DesktopProfile::open(first,QString::fromUtf8("пароль-🔑-test")),profile);
        // Optional synthetic fixture consumed by the independent Node verification script.
        const auto path=qEnvironmentVariable("NIMBO_QA_PROFILE_EXPORT");
        if(!path.isEmpty()){
            QFile output(path);QVERIFY(output.open(QIODevice::WriteOnly));
            QCOMPARE(output.write(first),first.size());
        }
        QVERIFY_EXCEPTION_THROWN(DesktopProfile::seal(profile,"short"),std::runtime_error);
    }
    void randomKeys() {
        const auto first=DesktopProfile::randomKey(),second=DesktopProfile::randomKey();
        QCOMPARE(first.size(),43);QVERIFY(first!=second);
        QVERIFY(QRegularExpression("^[A-Za-z0-9_-]{43}$").match(QString::fromLatin1(first)).hasMatch());
    }
    void physicalKeyAndModifierMapping() {
        // A Cyrillic character on the physical Q key must keep the Windows binding.
        const QKeyEvent russian(QEvent::KeyPress,0x0419,Qt::MetaModifier,0,12,0,QString::fromUtf8("й"));
        QCOMPARE(KeyBinding::keyboard(russian),QStringLiteral("KeyQ"));
        const auto ctrl=KeyBinding::binding("KeyQ",Qt::MetaModifier|Qt::AltModifier);
        QVERIFY(ctrl["ctrl"].toBool());QVERIFY(ctrl["alt"].toBool());QVERIFY(!ctrl["meta"].toBool());
        const auto command=KeyBinding::binding("KeyQ",Qt::ControlModifier);
        QVERIFY(command["meta"].toBool());QVERIFY(!command["ctrl"].toBool());
        QVERIFY(KeyBinding::defaults()["mic"].toObject()["ctrl"].toBool());
        QCOMPARE(KeyBinding::macPhysicalKeys().value(0),QStringLiteral("KeyA"));
        QCOMPARE(KeyBinding::macPhysicalKeys().value(62),QStringLiteral("ControlRight"));
    }
};
QTEST_GUILESS_MAIN(MacProfileTests)
#include "macos_profile_tests.moc"
