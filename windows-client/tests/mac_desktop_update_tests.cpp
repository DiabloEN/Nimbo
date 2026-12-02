#include <QtTest>
#include "desktop_updates.h"

namespace {
struct UpdateResponse {
    QByteArray body;
    QNetworkReply::NetworkError error=QNetworkReply::NoError;
    int status=200;
    int chunkBytes=4096;
    QByteArray terminalBytes;
};

// Exercise the real asynchronous updater without contacting a publisher or
// executing an installer. Requests keep their original, production HTTPS URLs.
class UpdateReply final : public QNetworkReply {
    UpdateResponse response;
    QByteArray buffered;
    qsizetype offset=0;
    bool completed=false;
    void finishReply(NetworkError error){
        if(completed)return;
        completed=true;
        if(error!=NoError){setError(error,QStringLiteral("Scripted test response"));emit errorOccurred(error);}
        setFinished(true);
        emit finished();
    }
    void deliver(){
        if(completed)return;
        if(offset<response.body.size()){
            const auto part=response.body.mid(offset,response.chunkBytes);
            offset+=part.size();buffered+=part;
            emit readyRead();
            if(completed)return;
            emit downloadProgress(offset,response.body.size());
            QTimer::singleShot(0,this,[this]{deliver();});
        }else {buffered+=response.terminalBytes;finishReply(response.error);}
    }
protected:
    qint64 readData(char* destination,qint64 maximum)override{
        const auto count=qMin(maximum,qint64(buffered.size()));
        if(!count)return completed?-1:0;
        memcpy(destination,buffered.constData(),size_t(count));buffered.remove(0,count);return count;
    }
public:
    UpdateReply(const QNetworkRequest& request,UpdateResponse scripted,QObject* parent)
        :QNetworkReply(parent),response(std::move(scripted)){
        setRequest(request);setUrl(request.url());setOperation(QNetworkAccessManager::GetOperation);
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute,response.status);
        open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        QTimer::singleShot(0,this,[this]{deliver();});
    }
    void abort()override{finishReply(OperationCanceledError);}
    qint64 bytesAvailable()const override{return buffered.size()+QNetworkReply::bytesAvailable();}
    bool isSequential()const override{return true;}
};

class UpdateNetwork final : public QNetworkAccessManager {
protected:
    QNetworkReply* createRequest(Operation operation,const QNetworkRequest& request,QIODevice*)override{
        requests.append(request);operations.append(operation);
        if(responses.isEmpty()){
            ++unexpectedRequests;
            return new UpdateReply(request,{{},QNetworkReply::ContentNotFoundError,404},this);
        }
        return new UpdateReply(request,responses.takeFirst(),this);
    }
public:
    QList<UpdateResponse> responses;
    QList<QNetworkRequest> requests;
    QList<Operation> operations;
    int unexpectedRequests=0;
};

QByteArray archiveBytes(){return QByteArray("isolated-update-archive-fixture\n");}
QJsonObject manifest(QString version=QStringLiteral("0.3.62")){
    const auto bytes=archiveBytes();
    return {{"schema",1},{"platform","macos-arm64"},{"version",version},
        {"sha256",QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())},
        {"size",bytes.size()}};
}
UpdateResponse metadata(const QJsonObject& value){return {QJsonDocument(value).toJson(QJsonDocument::Compact)};}
}

class MacDesktopUpdateTests final : public QObject {
    Q_OBJECT
    QTemporaryDir directory;
    UpdateNetwork network;
    std::unique_ptr<DesktopUpdates> updater;
    int restarts=0,launches=0;
    QString launchDirectory;
    QStringList launchArguments;
    QProcessEnvironment launchEnvironment;
    std::function<bool()> onLaunch;
    void enqueueRelease(QString version=QStringLiteral("0.3.62")){
        network.responses.append(metadata(manifest(version)));
    }
    void offer(){
        enqueueRelease();updater->check();
        QTRY_VERIFY(!updater->active());QVERIFY(updater->available());
    }
    static bool marker(const QString& path){
        QFile file(path);return file.open(QIODevice::WriteOnly) && file.write("test")>0;
    }
private slots:
    void init(){
        QVERIFY(directory.isValid());
        network.responses.clear();network.requests.clear();network.operations.clear();network.unexpectedRequests=0;
        restarts=0;launches=0;launchDirectory.clear();launchArguments.clear();onLaunch={};
        updater=std::make_unique<DesktopUpdates>(nullptr,directory.filePath("isolated-profile"));
        updater->timer.stop();updater->requestNetwork=&network;
        updater->helperOverride=directory.filePath("fixture-helper");
        QFile helper(updater->helperOverride);QVERIFY(helper.open(QIODevice::WriteOnly));
        QVERIFY(helper.write("never executed")>0);helper.close();
        updater->readyTimeoutMs=200;updater->retryDelayMs=1;
        updater->restartApplication=[this]{++restarts;};
        updater->startDetached=[this](const QString& program,const QStringList& arguments,
                                     const QString& workingDirectory,const QProcessEnvironment& environment){
            ++launches;launchDirectory=workingDirectory;launchArguments=arguments;launchEnvironment=environment;
            if(!QFileInfo::exists(program))return false;
            return onLaunch?onLaunch():false;
        };
    }
    void cleanup(){
        updater.reset();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QCOMPARE(network.unexpectedRequests,0);
        QVERIFY(network.findChildren<QNetworkReply*>().isEmpty());
        // A mocked detached helper cannot remove its temporary directory.
        if(!launchDirectory.isEmpty())QVERIFY(QDir(launchDirectory).removeRecursively());
    }
    void initTestCase(){QCoreApplication::setApplicationVersion("0.3.61");}
    void manifestValidation_data(){
        QTest::addColumn<QString>("key");QTest::addColumn<QJsonValue>("value");
        QTest::newRow("windows-platform")<<QString("platform")<<QJsonValue("windows-x64");
        QTest::newRow("intel-platform")<<QString("platform")<<QJsonValue("macos-x64");
        QTest::newRow("schema")<<QString("schema")<<QJsonValue(2);
        QTest::newRow("zero-size")<<QString("size")<<QJsonValue(0);
        QTest::newRow("negative-size")<<QString("size")<<QJsonValue(-1);
        QTest::newRow("fractional-size")<<QString("size")<<QJsonValue(12.5);
        QTest::newRow("excessive-size")<<QString("size")<<QJsonValue(DesktopRelease::maxBytes+1);
        QTest::newRow("short-digest")<<QString("sha256")<<QJsonValue(QString(63,'a'));
        QTest::newRow("invalid-digest")<<QString("sha256")<<QJsonValue(QString(64,'g'));
        QTest::newRow("prerelease")<<QString("version")<<QJsonValue("0.3.62-beta");
        QTest::newRow("path-injection")<<QString("version")<<QJsonValue("../0.3.62");
        QTest::newRow("leading-zero")<<QString("version")<<QJsonValue("0.03.62");
        QTest::newRow("missing-component")<<QString("version")<<QJsonValue("0.3");
        QTest::newRow("extra-component")<<QString("version")<<QJsonValue("0.3.62.1");
        QTest::newRow("oversized-component")<<QString("version")<<QJsonValue("0.3.1000000");
    }
    void manifestValidation(){
        QFETCH(QString,key);QFETCH(QJsonValue,value);
        auto invalid=manifest();invalid[key]=value;
        DesktopRelease release;QVERIFY(!release.read(invalid));
    }
    void manifestRequiresEveryField(){
        for(const auto& key:{"schema","platform","version","sha256","size"}){
            auto invalid=manifest();invalid.remove(key);DesktopRelease release;QVERIFY(!release.read(invalid));
        }
    }
    void archiveUrlIgnoresUntrustedMetadata(){
        auto data=manifest();data["url"]="https://attacker.invalid/other.zip";
        data["archive"]="file:///tmp/other.zip";
        DesktopRelease release;QVERIFY(release.read(data));
        QCOMPARE(release.archive(),QUrl("https://github.com/DiabloEN/Nimbo/releases/download/macOS-v0.3.62/Nimbo-0.3.62-macOS-arm64.zip"));
    }
    void checksPinnedFeedAndNotifiesAvailability(){
        int changes=0;updater->availabilityChanged=[&]{++changes;};offer();
        QCOMPARE(updater->offeredVersion(),QString("0.3.62"));QVERIFY(changes>=2);
        QCOMPARE(network.requests.size(),1);
        QCOMPARE(network.requests.first().url(),QUrl("https://raw.githubusercontent.com/DiabloEN/Nimbo/main/macOS/updates/arm64.json"));
        QCOMPARE(network.operations.first(),QNetworkAccessManager::GetOperation);
        QVERIFY(network.requests.first().transferTimeout()>0);
        QCOMPARE(launches,0);QCOMPARE(restarts,0);
    }
    void comparesVersionsNumerically_data(){
        QTest::addColumn<QString>("version");QTest::addColumn<bool>("newer");
        QTest::newRow("equal")<<QString("0.3.61")<<false;
        QTest::newRow("older-patch")<<QString("0.3.9")<<false;
        QTest::newRow("newer-patch")<<QString("0.3.100")<<true;
        QTest::newRow("newer-minor")<<QString("0.10.0")<<true;
        QTest::newRow("older-minor-large-patch")<<QString("0.2.999")<<false;
        QTest::newRow("newer-major")<<QString("1.0.0")<<true;
    }
    void comparesVersionsNumerically(){
        QFETCH(QString,version);QFETCH(bool,newer);enqueueRelease(version);updater->check();
        QTRY_VERIFY(!updater->active());QCOMPARE(updater->available(),newer);
        QCOMPARE(updater->offeredVersion(),newer?version:QString());
        QCOMPARE(restarts,0);
    }
    void currentManifestClearsPreviousOffer(){
        offer();enqueueRelease("0.3.61");updater->check();QTRY_VERIFY(!updater->active());
        QVERIFY(!updater->available());QVERIFY(updater->offeredVersion().isEmpty());
    }
    void unavailableFeedDoesNotQuit(){
        network.responses.append({{},QNetworkReply::ContentNotFoundError,404});
        updater->check();QTRY_VERIFY(!updater->active());
        QCOMPARE(updater->message,UiText::Id::TheMacOSUpdateChannelIsUnavailable);
        QVERIFY(!updater->available());QCOMPARE(restarts,0);QCOMPARE(launches,0);
    }
    void invalidFeedCannotStartDownload(){
        auto invalid=manifest();invalid["platform"]="windows-x64";
        network.responses.append(metadata(invalid));updater->installLatestClient();
        QTRY_VERIFY(!updater->active());QVERIFY(!updater->available());
        QCOMPARE(updater->message,UiText::Id::InvalidMacOSUpdateInformation);
        QCOMPARE(network.requests.size(),1);QCOMPARE(restarts,0);QCOMPARE(launches,0);
    }
    void oversizedFeedIsRejected(){
        auto large=manifest();large["padding"]=QString(9000,'x');
        network.responses.append(metadata(large));updater->check();
        QTRY_VERIFY(!updater->active());QVERIFY(!updater->available());
        QCOMPARE(restarts,0);QCOMPARE(launches,0);
    }
    void missingHelperDoesNotContactPublisher(){
        updater->helperOverride=directory.filePath("absent-helper");updater->check();
        QVERIFY(!updater->active());QVERIFY(network.requests.isEmpty());
        QCOMPARE(updater->message,UiText::Id::TheUpdateComponentIsMissingFromThis);
    }
    void corruptDownloadNeverLaunchesHelper_data(){
        QTest::addColumn<QByteArray>("body");
        auto corrupted=archiveBytes();corrupted[0]='X';
        QTest::newRow("same-length-wrong-hash")<<corrupted;
        QTest::newRow("truncated")<<archiveBytes().chopped(1);
        QTest::newRow("overflow")<<(archiveBytes()+"overflow");
    }
    void corruptDownloadNeverLaunchesHelper(){
        QFETCH(QByteArray,body);offer();network.responses.append({body});updater->install();
        QTRY_VERIFY(!updater->active());QVERIFY(!updater->installing());
        QCOMPARE(network.requests.size(),2);QCOMPARE(launches,0);QCOMPARE(restarts,0);
        QCOMPARE(updater->attempts,1);
    }
    void overflowDeliveredAtFinishedNeverLaunchesHelper(){
        offer();UpdateResponse response{archiveBytes()};response.terminalBytes="unexpected-tail";
        network.responses.append(response);updater->install();QTRY_VERIFY(!updater->active());
        QCOMPARE(updater->downloadedBytes(),qint64(archiveBytes().size()));
        QCOMPARE(launches,0);QCOMPARE(restarts,0);
        QCOMPARE(updater->message,UiText::Id::TheReleaseChecksumDoesNotMatch);
    }
    void retriesTransientDownloadAndResetsPartialBytes(){
        offer();network.responses.append({archiveBytes().left(5),QNetworkReply::RemoteHostClosedError});
        network.responses.append({archiveBytes()});updater->install();
        QTRY_VERIFY(!updater->active());
        QCOMPARE(updater->attempts,2);QCOMPARE(launches,1);QCOMPARE(restarts,0);
        QCOMPARE(updater->downloadedBytes(),qint64(archiveBytes().size()));
        QCOMPARE(network.requests.size(),3);
        QCOMPARE(network.requests[1].url(),network.requests[2].url());
        QCOMPARE(network.requests[1].url(),QUrl("https://github.com/DiabloEN/Nimbo/releases/download/macOS-v0.3.62/Nimbo-0.3.62-macOS-arm64.zip"));
    }
    void transientFailuresStopAfterThreeAttempts(){
        offer();for(int i=0;i<3;++i)network.responses.append({{},QNetworkReply::TimeoutError});
        updater->install();QTRY_VERIFY(!updater->active());
        QCOMPARE(updater->attempts,3);QCOMPARE(network.requests.size(),4);
        QCOMPARE(updater->message,UiText::Id::DownloadInterruptedTryAgain);
        QCOMPARE(launches,0);QCOMPARE(restarts,0);
    }
    void permanentDownloadFailureIsNotRetried(){
        offer();network.responses.append({{},QNetworkReply::ContentAccessDenied,403});
        updater->install();QTRY_VERIFY(!updater->active());
        QCOMPARE(updater->attempts,1);QCOMPARE(launches,0);QCOMPARE(restarts,0);
    }
    void helperLaunchFailureKeepsApplicationRunning(){
        offer();network.responses.append({archiveBytes()});updater->install();
        QTRY_VERIFY(!updater->active());QCOMPARE(launches,1);QCOMPARE(restarts,0);
        QCOMPARE(updater->message,UiText::Id::CouldNotStartTheInstaller);
        QVERIFY(!QFileInfo::exists(launchDirectory));
    }
    void helperFailureMarkerKeepsApplicationRunning(){
        offer();onLaunch=[this]{return marker(launchDirectory+"/failed");};
        network.responses.append({archiveBytes()});updater->install();
        QTRY_VERIFY(!updater->active());QCOMPARE(launches,1);QCOMPARE(restarts,0);
        QCOMPARE(updater->message,UiText::Id::CouldNotStartTheInstaller);
        QTRY_VERIFY(!QFileInfo::exists(launchDirectory));
    }
    void helperFailureOverridesSimultaneousReady(){
        offer();onLaunch=[this]{return marker(launchDirectory+"/ready") && marker(launchDirectory+"/failed");};
        network.responses.append({archiveBytes()});updater->install();
        QTRY_VERIFY(!updater->active());QCOMPARE(launches,1);QCOMPARE(restarts,0);
        QCOMPARE(updater->message,UiText::Id::CouldNotStartTheInstaller);
    }
    void readinessSavesLatestRouteInsteadOfLaunchSnapshot(){
        offer();onLaunch=[] {return true;};updater->readyTimeoutMs=1000;
        QJsonObject view{{"channel","before-download"}};
        updater->restartView=[&]{return view;};
        network.responses.append({archiveBytes()});updater->install();QTRY_COMPARE(launches,1);
        QVERIFY(!launchEnvironment.contains("NIMBO_UPDATE_VIEW"));
        view["channel"]="selected-while-helper-prepares";
        view["scrollTop"]=467;
        const auto routePath=launchArguments.value(launchArguments.indexOf("--view-file")+1);
        QVERIFY(!QFileInfo::exists(routePath));QCOMPARE(restarts,0);
        QVERIFY(marker(launchDirectory+"/ready"));QTRY_COMPARE(restarts,1);
        QFile route(routePath);QVERIFY(route.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(route.readAll()).object(),view);
    }
    void routeWriteFailureDoesNotQuit(){
        offer();onLaunch=[] {return true;};updater->readyTimeoutMs=1000;
        network.responses.append({archiveBytes()});updater->install();QTRY_COMPARE(launches,1);
        QVERIFY(QDir().mkdir(launchDirectory+"/restart-view.json"));
        QVERIFY(marker(launchDirectory+"/ready"));QTRY_VERIFY(!updater->active());
        QCOMPARE(restarts,0);QCOMPARE(updater->message,UiText::Id::CouldNotPrepareTheInstaller);
    }
    void oversizedRouteDoesNotQuit(){
        offer();onLaunch=[] {return true;};updater->readyTimeoutMs=1000;
        updater->restartView=[] {return QJsonObject{{"padding",QString(33000,'x')}};};
        network.responses.append({archiveBytes()});updater->install();QTRY_COMPARE(launches,1);
        QVERIFY(marker(launchDirectory+"/ready"));QTRY_VERIFY(!updater->active());
        QCOMPARE(restarts,0);QCOMPARE(updater->message,UiText::Id::CouldNotPrepareTheInstaller);
    }
    void helperReadinessTimeoutKeepsApplicationRunning(){
        offer();onLaunch=[] {return true;};
        network.responses.append({archiveBytes()});updater->install();
        QTRY_VERIFY(!updater->active());QCOMPARE(launches,1);QCOMPARE(restarts,0);
        QCOMPARE(updater->message,UiText::Id::CouldNotStartTheInstaller);
    }
    void verifiedDownloadWaitsForReadyBeforeRestart(){
        offer();onLaunch=[] {return true;};updater->readyTimeoutMs=1000;
        network.responses.append({archiveBytes()});updater->install();
        updater->install();updater->check(); // Duplicate actions cannot start concurrent work.
        QTRY_COMPARE(launches,1);QCOMPARE(restarts,0);QVERIFY(updater->installing());
        QCOMPARE(network.requests.size(),2);
        const auto argument=[this](const QString& flag){return launchArguments.value(launchArguments.indexOf(flag)+1);};
        QCOMPARE(argument("--sha256"),manifest()["sha256"].toString());
        QCOMPARE(argument("--size"),QString::number(archiveBytes().size()));
        QCOMPARE(argument("--version"),QString("0.3.62"));
        QCOMPARE(argument("--parent"),QString::number(QCoreApplication::applicationPid()));
        QCOMPARE(argument("--profile-dir"),directory.filePath("isolated-profile"));
        QFile archive(argument("--archive"));QVERIFY(archive.open(QIODevice::ReadOnly));
        QCOMPARE(archive.readAll(),archiveBytes());archive.close();
        QVERIFY(marker(argument("--ready")));QTRY_COMPARE(restarts,1);
        QTest::qWait(150);QCOMPARE(restarts,1);
    }

};

QTEST_GUILESS_MAIN(MacDesktopUpdateTests)
#include "mac_desktop_update_tests.moc"
