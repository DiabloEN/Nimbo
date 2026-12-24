#include "window.h"
#include "installed_shortcuts.h"
#include "voice_channel_list.h"
#include "version.h"
#include "media_session.h"
#include "window_share_source.h"
#include "microphone_recovery.h"
#include "ui.h"
#include "profile.h"
#include "message_text.h"
#include "message_row.h"
#include "message_input.h"
#include "desktop_updates.h"
#include "server_updates_panel.h"
#include "link_card.h"
#include <QTcpServer>
#include <QtGui/qscreen_platform.h>
#include <QTcpSocket>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include "invitation_settings.h"
#include "background.h"
#include "noise.h"
#include "audio_pcm.h"
#include "voice_card.h"
#include "call_gallery.h"
#include "music_listeners.h"
#include "stream_viewer.h"
#include <random>
#include <QtWidgets>
#include <QtTest>
#include <QMediaPlayer>
#include <QMovie>
#include <QVideoSink>
#include <QVideoFrame>
#include <QSoundEffect>
#include <QWindowCapture>
#include <QMediaDevices>
#include <QAudioDevice>
#include <QAudioSink>
#include <QCameraDevice>
#include <cstdio>
#include "windows_audio_meter.h"
#include "sound_check_phrase.h"
#include <psapi.h>
#include "presenter_ink.h"
#include "role_editor.h"

class NativeDesktopTests final : public QObject {
    Q_OBJECT
private:
    static void voiceMemoryProbe(DesktopWindow& win,const QString& mode){
        // Optional diagnostic on the disposable localhost server. The entry-point
        // test already verified both joining through the UI and cold SDK restart.
        QVERIFY(win.api.server.host()=="127.0.0.1");
        QVERIFY(mode=="window" || mode=="engine");
        win.timer.stop();
        auto sample=[&](int cycle){
            PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);
            QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)));
            qInfo()<<"voice-memory"<<mode<<cycle<<qulonglong(memory.WorkingSetSize)<<qulonglong(memory.PrivateUsage);
        };
        sample(0);
        for(int cycle=1;cycle<=12;++cycle){
            // The real API limits bursts of join requests. Let its rate window expire.
            if(cycle==7)QTest::qWait(61000);
            if(mode=="window"){
                win.join();QTRY_VERIFY_WITH_TIMEOUT(win.inCall,12000);QTest::qWait(250);
                win.leaveCall();QTRY_VERIFY_WITH_TIMEOUT(!win.media,6000);
            }else{
                QJsonObject invitation;QString error;bool done=false;
                win.api.request("POST","/api/join",{{"room",win.selected},{"name","Тестер"}},[&](QJsonObject data,QString issue){
                    invitation=data;error=issue;done=true;
                });
                QTRY_VERIFY_WITH_TIMEOUT(done,4000);QVERIFY2(error.isEmpty(),qPrintable(error));
                MediaOptions options;options.synthetic=true;options.url=invitation["url"].toString();options.token=invitation["token"].toString();
                MediaSession session;
                QSignalSpy state(&session,&VoiceEvents::connectedChanged);session.start(options);
                QTRY_VERIFY_WITH_TIMEOUT(!state.isEmpty() && state.last().first().toBool(),12000);QTest::qWait(250);
                session.stop();QTRY_VERIFY_WITH_TIMEOUT(!state.last().first().toBool(),4000);
            }
            QTest::qWait(400);
            sample(cycle);
        }
    }
    static void messageActions(DesktopWindow& win){
        auto* messages=win.messages;
        auto findRow=[&]{
            for(int i=0;i<messages->count();++i){
                auto* item=messages->item(i);
                if(item->data(Qt::UserRole).toJsonObject()["id"]==win.lastMessages.first().toObject()["id"])
                    return messages->itemWidget(item);
            }
            return static_cast<QWidget*>(nullptr);
        };
        const auto id=win.lastMessages.first().toObject()["id"].toString();
        auto button=[&](QString name)->QPushButton*{
            auto* row=findRow();if(!row)return nullptr;
            QEnterEvent hover(QPointF(4,4),QPointF(4,4),QPointF(row->mapToGlobal(QPoint(4,4))));
            QApplication::sendEvent(row,&hover);
            for(auto* b:row->findChildren<QPushButton*>())
                if(b->accessibleName()==name && b->isVisibleTo(row))return b;
            return nullptr;
        };
        auto lookup=[&]{return win.lastMessages.first().toObject();};
        auto* replyAction=button("Ответить на сообщение");QVERIFY(replyAction);
        auto* row=findRow();row->setFocus(Qt::MouseFocusReason);
        QEvent leaveMessage(QEvent::Leave);QApplication::sendEvent(row,&leaveMessage);
        QVERIFY(!replyAction->isVisibleTo(row));QVERIFY(!messages->verticalScrollBar()->isVisible());
        button("Ответить на сообщение")->click();
        QCOMPARE(win.replyId,id);QVERIFY(win.replyBanner->isVisible());
        win.replyBanner->findChild<QPushButton*>()->click();QVERIFY(win.replyId.isEmpty());
        QVERIFY(button("Добавить реакцию"));button("Добавить реакцию")->click();
        auto* picker=win.findChild<QFrame*>("emojiPicker");QVERIFY(picker);
        auto* search=picker->findChild<QLineEdit*>();QVERIFY(search);search->setText("кофе");
        QCoreApplication::processEvents();auto choose=picker->findChildren<QPushButton*>();
        auto coffee=std::find_if(choose.begin(),choose.end(),[&](auto* b){return b->text()=="☕"&&b->isVisibleTo(picker);});
        QVERIFY(coffee!=choose.end());(*coffee)->click();
        QTRY_VERIFY_WITH_TIMEOUT(lookup()["reactions"].toObject()["☕"].toArray().contains(win.selfId),7000);
        QVERIFY(button("☕: 1. Убрать реакцию"));button("☕: 1. Убрать реакцию")->click();
        QTRY_VERIFY_WITH_TIMEOUT(lookup()["reactions"].toObject()["☕"].toArray().isEmpty(),7000);
        QVERIFY(button("Редактировать сообщение"));button("Редактировать сообщение")->click();
        QTRY_VERIFY(findRow()->findChild<QPlainTextEdit*>("editMessageText"));
        auto* editor=findRow()->findChild<QPlainTextEdit*>("editMessageText");editor->setPlainText("Отменено");
        auto* grip=editor->findChild<QWidget*>("editResizeHandle");QVERIFY(grip);QCOMPARE(editor->height(),90);
        QTest::mousePress(grip,Qt::LeftButton,Qt::NoModifier,{5,5});QTest::mouseMove(grip,{5,37});QTest::mouseRelease(grip,Qt::LeftButton);
        QCOMPARE(editor->height(),122);
        QTest::keyClick(editor,Qt::Key_Escape);
        QTRY_VERIFY(win.editOriginal.isEmpty());
        QTRY_VERIFY(!findRow()->findChild<QPlainTextEdit*>("editMessageText"));
        QTRY_VERIFY(button("Редактировать сообщение"));button("Редактировать сообщение")->click();
        QTRY_VERIFY(findRow()->findChild<QPlainTextEdit*>("editMessageText"));editor=findRow()->findChild<QPlainTextEdit*>("editMessageText");
        QCOMPARE(editor->toPlainText(),lookup()["text"].toString());editor->setPlainText("Исправленный текст");
        editor->selectAll();QTest::keyClick(editor,Qt::Key_I,Qt::ControlModifier);
        QTest::keyClick(editor,Qt::Key_Return,Qt::ControlModifier);
        QTRY_COMPARE_WITH_TIMEOUT(lookup()["text"].toString(),QString("Исправленный текст"),7000);
        QCOMPARE(lookup()["format"].toString(),QString(QStringLiteral("Исправленный текст").size(), '3'));
        QString remove="Удалить сообщение от "+win.self["name"].toString();
        QVERIFY(button(remove));button(remove)->click();QVERIFY(win.deleteBanner->isVisible());win.cancelDelete->click();
        QVERIFY(!lookup()["deleted"].toBool());QVERIFY(button(remove));button(remove)->click();win.confirmDelete->click();
        QTRY_VERIFY_WITH_TIMEOUT(win.lastMessages.isEmpty(),7000);
    }
    static void fileActions(DesktopWindow& win){
        bool ready=false;QString error;
        win.api.request("PATCH","/api/channels/"+win.selected+"/files",{{"enabled",true}},[&](auto,QString result){error=result;ready=true;});
        QTRY_VERIFY_WITH_TIMEOUT(ready,5000);QVERIFY2(error.isEmpty(),qPrintable(error));
        // Cancel before the server can commit a large attachment; the outbox keeps the draft.
        QTemporaryDir largeDir;QFile large(largeDir.filePath("cancel-upload.bin"));
        QVERIFY(large.open(QIODevice::WriteOnly));QVERIFY(large.resize(32LL*1048576));large.close();
        win.attachFiles({large.fileName()});QTRY_COMPARE(win.fileDrafts[win.selected].size(),1);
        win.sendButton->click();QVERIFY(win.outbox.size()==1);
        auto key=win.outbox.firstKey();QPushButton* cancel=nullptr;
        for(auto* b:win.messages->findChildren<QPushButton*>())if(b->text()=="Отмена")cancel=b;
        QVERIFY(cancel);cancel->click();QTRY_VERIFY(!win.sending);
        QVERIFY(win.outbox.contains(key));QCOMPARE(win.outbox[key].error,QString("Загрузка отменена."));
        QCOMPARE(win.outbox[key].files,QStringList{large.fileName()});
        for(auto* b:win.messages->findChildren<QPushButton*>())if(b->text()=="Убрать"){b->click();break;}
        QTRY_VERIFY(win.outbox.isEmpty());
        const auto path=QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("../artifacts/oct30-qa/preview-flower.mp4");
        QVERIFY(QFileInfo::exists(path));
        win.attachFiles({path,path});QTRY_COMPARE_WITH_TIMEOUT(win.fileDrafts[win.selected].size(),2,6000);
        auto* remove=win.draftPanel->findChild<QPushButton*>();QVERIFY(remove);remove->click();
        QCOMPARE(win.fileDrafts[win.selected].size(),1);
        win.sendButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(win.outbox.isEmpty(),15000);
        QTRY_VERIFY_WITH_TIMEOUT(win.messages->findChild<QWidget*>("videoAttachment"),8000);
        auto currentCard=[&]()->QWidget*{
            for(int i=0;i<win.messages->count();++i)
                if(auto* row=win.messages->itemWidget(win.messages->item(i)))
                    if(auto* video=row->findChild<QWidget*>("videoAttachment"))return video;
            return nullptr;
        };
        auto decoder=[&]()->QMediaPlayer*{auto* card=currentCard();return card?card->findChild<QMediaPlayer*>("attachmentPlayback"):nullptr;};
        win.messages->scrollToBottom();
        QTRY_VERIFY_WITH_TIMEOUT(currentCard() && currentCard()->property("posterReady").toBool() && !decoder(),8000);
        const auto controls=currentCard()->findChildren<QPushButton*>();
        auto start=std::find_if(controls.begin(),controls.end(),[](auto* b){return b->accessibleName()=="Воспроизвести";});
        QVERIFY(start!=controls.end());QTest::mouseClick(*start,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(decoder() && currentCard()->findChild<QSlider*>()->maximum()>1000 && currentCard()->findChild<QSlider*>()->value()>100,8000);
        auto* sink=decoder()->videoSink();QVERIFY(sink);
        QTRY_VERIFY(sink->videoFrame().isValid());
        auto firstTime=sink->videoFrame().startTime();
        QTRY_VERIFY(sink->videoFrame().isValid() && sink->videoFrame().startTime()>firstTime);
        const auto duration=currentCard()->findChild<QSlider*>()->maximum();
        QTest::mouseClick(currentCard(),Qt::LeftButton);QTRY_VERIFY(!decoder());
        auto* seek=currentCard()->findChild<QSlider*>();QVERIFY(seek);
        seek->sliderMoved(int(duration-600));
        QTest::mouseClick(currentCard(),Qt::LeftButton);QTRY_VERIFY(decoder() && seek->value()>=duration-650);
        QTRY_VERIFY_WITH_TIMEOUT(!decoder() && seek->value()==0,5000);
        QTemporaryDir files;QVERIFY(files.isValid());
        QScopedValueRollback<QString> downloads(win.downloadDirectory,files.path());
        QFile existing(files.filePath("preview-flower.mp4"));QVERIFY(existing.open(QIODevice::WriteOnly));existing.write("keep");existing.close();
        auto directDownload=[](QWidget* parent)->QPushButton*{
            for(auto* b:parent->findChildren<QPushButton*>())if(b->accessibleName()=="Скачать видео")return b;
            return nullptr;
        };
        auto* direct=directDownload(currentCard());QVERIFY(direct && !direct->menu());
        const auto screenshot=qEnvironmentVariable("NIMBO_NATIVE_TEST_SCREENSHOT");
        if(!screenshot.isEmpty()){
            const auto path=QFileInfo(screenshot).dir().filePath("video-download-controls.png");
            QVERIFY(currentCard()->grab().save(path));
        }
        direct->click();
        QPushButton* expand=nullptr;
        for(auto* button:controls)if(button->accessibleName()=="Открыть видео крупно")expand=button;
        QVERIFY(expand);
        expand->click();
        auto* videoViewer=win.attachmentViewer.data();
        QVERIFY(videoViewer && videoViewer->window()==&win && !QApplication::activeModalWidget());
        auto* expandedCard=videoViewer->findChild<QWidget*>("videoAttachment");QVERIFY(expandedCard);
        QTest::mouseClick(expandedCard,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(expandedCard->findChild<QMediaPlayer*>() && expandedCard->findChild<QMediaPlayer*>()->position()>150,8000);
        auto* downloadVideo=directDownload(videoViewer);QVERIFY(downloadVideo && !downloadVideo->menu());downloadVideo->click();
        QTest::keyClick(videoViewer,Qt::Key_Escape);
        QTRY_VERIFY(!win.attachmentViewer);
        QFile original(path);QVERIFY(original.open(QIODevice::ReadOnly));const auto expectedVideo=original.readAll();
        for(int number:{1,2}){
            QFile saved(files.filePath(QString("preview-flower (%1).mp4").arg(number)));
            QTRY_VERIFY2_WITH_TIMEOUT(saved.exists(),qPrintable(win.status->text()+" | "+QDir(files.path()).entryList().join(", ")),8000);QVERIFY(saved.open(QIODevice::ReadOnly));
            QCOMPARE(saved.readAll(),expectedVideo);
        }
        auto filesInChat=win.lastMessages.last().toObject()["attachments"].toArray();
        if(filesInChat.isEmpty())filesInChat.append(win.lastMessages.last().toObject()["attachment"]);
        QCOMPARE(filesInChat.size(),1);QVERIFY(filesInChat.first().toObject()["name"].toString().endsWith(".mp4"));
        filesInChat.append(filesInChat.first());win.viewAttachments(filesInChat,0);
        QTRY_VERIFY_WITH_TIMEOUT(win.attachmentViewer && win.attachmentViewer->findChild<QMediaPlayer*>() &&
            win.attachmentViewer->findChild<QMediaPlayer*>()->position()>150,8000);
        QPushButton* nextFile=nullptr;
        for(auto* button:win.attachmentViewer->findChildren<QPushButton*>())
            if(button->accessibleName()=="Следующее вложение")nextFile=button;
        QVERIFY(nextFile && nextFile->isVisible());QTest::mouseClick(nextFile,Qt::LeftButton);
        auto* nextCard=win.attachmentViewer->findChild<QWidget*>("videoAttachment");QVERIFY(nextCard);
        QTRY_VERIFY(nextCard->property("posterReady").toBool());QVERIFY(!nextCard->findChild<QMediaPlayer*>("attachmentPlayback"));
        QTest::keyClick(win.attachmentViewer,Qt::Key_Escape);QTRY_VERIFY(!win.attachmentViewer);
        QVERIFY(existing.open(QIODevice::ReadOnly));QCOMPARE(existing.readAll(),QByteArray("keep"));

        QStringList imagePaths;
        for(const auto& color:{QColor(Qt::red),QColor(Qt::blue)}){
            QImage image(64,48,QImage::Format_RGB32);image.fill(color);
            auto file=files.filePath(QString::number(imagePaths.size())+".png");QVERIFY(image.save(file));imagePaths<<file;
        }
        QJsonArray uploaded;QString photoMessage;ready=false;
        win.api.upload("/api/channels/"+win.selected+"/files",imagePaths,{{"clientId",QString::fromLatin1(DesktopProfile::randomKey())}},[&](QJsonObject msg,QString err){
            uploaded=msg["attachments"].toArray();photoMessage=msg["id"].toString();error=err;ready=true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(ready,8000);QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(uploaded.size(),2);
        for(int i=0;i<2;++i){
            const auto route="/api/files/"+uploaded[i].toObject()["id"].toString();
            QFile file(imagePaths[i]);QVERIFY(file.open(QIODevice::ReadOnly));const auto expected=file.readAll();
            int completed=0;
            auto check=[&](const auto& file){QVERIFY(file);QFile cached(file->fileName());QVERIFY(cached.open(QIODevice::ReadOnly));QCOMPARE(cached.readAll(),expected);++completed;};
            win.loadImage(route,check);win.loadImage(route,check);
            QTRY_COMPARE_WITH_TIMEOUT(completed,2,5000);
            win.loadImage(route,check);QCOMPARE(completed,3);
        }
        win.viewAttachments(uploaded,0);
        {
            auto* viewer=win.attachmentViewer.data();
            QVERIFY(viewer && viewer->window()==&win && !QApplication::activeModalWidget());
            const auto oldPosition=win.pos();
            const auto oldSize=win.size();
            win.move(oldPosition+QPoint(32,24));win.resize(oldSize-QSize(80,40));
            QCoreApplication::processEvents();
            QCOMPARE(viewer->geometry(),win.pages->contentsRect());
            QVERIFY(win.isEnabled());QCOMPARE(win.pos(),oldPosition+QPoint(32,24));
            win.move(oldPosition);win.resize(oldSize);
            auto visibleColor=[&]{
                for(auto* label:viewer->findChildren<QLabel*>()){
                    const auto pix=label->pixmap();
                    if(!pix.isNull())return pix.toImage().pixelColor(pix.width()/2,pix.height()/2);
                }
                return QColor();
            };
            QCOMPARE(visibleColor(),QColor(Qt::red));
            for(auto* button:viewer->findChildren<QPushButton*>())if(button->accessibleName()=="Следующее вложение")button->click();
            QCOMPARE(visibleColor(),QColor(Qt::blue));
            for(auto* button:viewer->findChildren<QPushButton*>())if(button->accessibleName()=="Предыдущее вложение")button->click();
            QCOMPARE(visibleColor(),QColor(Qt::red));
            for(auto* button:viewer->findChildren<QPushButton*>())if(button->accessibleName()=="Закрыть просмотр"){QVERIFY(button->isVisibleTo(viewer));button->click();break;}
        }
        QVERIFY(!win.attachmentViewer);
        for(const auto& photo:uploaded){
            const auto id=photo.toObject()["id"].toString();
            const QString key=win.api.server.toString()+"/"+win.selfId+"/api/files/"+id;
            const auto* cached=win.imageFiles.object(key);QVERIFY(cached && !(*cached)->isOpen() && QFileInfo::exists((*cached)->fileName()));
        }
        // A new API instance simulates a cold client with only the account's disk cache.
        const auto photoId=uploaded.first().toObject()["id"].toString();
        const auto route="/api/files/"+photoId;
        ServerApi cold;
        cold.token=win.api.token;cold.server=win.api.server;
        cold.syncMedia(win.dataPath+"/media-cache-v1",win.selfId);
        QTRY_VERIFY_WITH_TIMEOUT(!cold.posterPath(route).isEmpty(),3000);
        bool hit=false;
        cold.download(route,files.filePath("cold.png"),[&](QString err){hit=err.isEmpty();});
        QVERIFY(hit); // Synchronous disk hit proves no HTTP transfer.
        QCOMPARE(QImage(files.filePath("cold.png")).pixelColor(0,0),QColor(Qt::red));
        QTemporaryDir offlineStore;
        QDirIterator diskFiles(win.dataPath+"/media-cache-v1",{"*.bin"},QDir::Files,QDirIterator::Subdirectories);
        QString offlinePath;
        const auto leaf=QByteArray::fromBase64(photoId.toLatin1(),QByteArray::Base64UrlEncoding).toHex()+".bin";
        while(diskFiles.hasNext()){
            diskFiles.next();if(diskFiles.fileName()!=leaf)continue;
            auto folder=offlineStore.path()+"/"+diskFiles.fileInfo().dir().dirName();
            QVERIFY(QDir().mkpath(folder));offlinePath=folder+"/"+leaf;
            QVERIFY(QFile::copy(diskFiles.filePath(),offlinePath));break;
        }
        QVERIFY(!offlinePath.isEmpty());
        cold.reset(); // Offline during deletion. The other client has the gallery open.
        win.viewAttachments(uploaded,0);
        QVERIFY(win.attachmentViewer);
        bool deleted=false;
        ServerApi actor;actor.server=win.api.server;actor.token=win.api.token;
        actor.request("DELETE","/api/messages/"+photoMessage+"?channel="+win.selected,{},[&](QJsonObject,QString err){deleted=err.isEmpty();});
        QTRY_VERIFY_WITH_TIMEOUT(deleted,2000);
        QTRY_VERIFY_WITH_TIMEOUT(!win.attachmentViewer && win.api.posterPath(route).isEmpty(),1000);
        cold.server=win.api.server;cold.token=win.api.token;
        cold.syncMedia(offlineStore.path(),win.selfId);
        bool rejected=false;
        cold.download(route,files.filePath("stale.png"),[&](QString err){rejected=!err.isEmpty();});
        QTRY_VERIFY_WITH_TIMEOUT(rejected && !QFile::exists(offlinePath),2000);
        QVERIFY(!QFile::exists(files.filePath("stale.png")));
        QFile sound(files.filePath("audio-test.wav"));QVERIFY(sound.open(QIODevice::WriteOnly));
        QDataStream wave(&sound);wave.setByteOrder(QDataStream::LittleEndian);
        const QByteArray silence(48000,0); // Three seconds of mono 8 kHz PCM.
        wave.writeRawData("RIFF",4);wave<<quint32(36+silence.size());wave.writeRawData("WAVEfmt ",8);
        wave<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(8000)<<quint32(16000)<<quint16(2)<<quint16(16);
        wave.writeRawData("data",4);wave<<quint32(silence.size());sound.write(silence);sound.close();
        win.attachFiles({sound.fileName()});QTRY_COMPARE_WITH_TIMEOUT(win.fileDrafts[win.selected].size(),1,6000);
        win.sendButton->click();QTRY_VERIFY_WITH_TIMEOUT(win.outbox.isEmpty(),10000);win.messages->scrollToBottom();
        QWidget* audio=nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((audio=win.messages->findChild<QWidget*>("audioAttachment")),7000);
        audio->grab(); // Trigger the same lazy load as the first paint of a visible message.
        auto* timeline=audio->findChild<QSlider*>();QVERIFY(timeline);
        QPushButton* play=nullptr;
        for(auto* b:audio->findChildren<QPushButton*>())if(b->accessibleName().startsWith("Воспроизвести"))play=b;
        QVERIFY(play);
        auto audioDecoder=[audio]{return audio->findChild<QMediaPlayer*>("attachmentPlayback");};
        QTRY_VERIFY_WITH_TIMEOUT(timeline->maximum()==3000 && !audioDecoder(),6000);
        play->click();QTRY_VERIFY_WITH_TIMEOUT(audioDecoder() && timeline->value()>150,5000);
        play->click();QVERIFY(!audioDecoder());QVERIFY(timeline->value()>0);
        timeline->setValue(2200);play->click();
        QTRY_VERIFY_WITH_TIMEOUT(audioDecoder() && timeline->value()>=2200,3000);
        QTRY_VERIFY_WITH_TIMEOUT(!audioDecoder() && timeline->value()==0,5000);
        QCOMPARE(timeline->maximum(),3000);
        QList<QPointer<QWidget>> previousRows;
        for(auto* widget:win.messages->findChildren<QWidget*>()){
            if(widget->objectName()=="chatMessage" || widget->objectName()=="videoAttachment" || widget->objectName()=="audioAttachment")
                previousRows.append(widget);
        }
        QVERIFY(!previousRows.isEmpty());
        const int chatRow=win.channels->currentRow();
        for(int i=0;i<win.channels->count();++i){
            if(win.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice"){
                win.channels->setCurrentRow(i);
                break;
            }
        }
        QVERIFY(win.channels->currentRow()!=chatRow);
        QTRY_VERIFY(std::all_of(previousRows.cbegin(),previousRows.cend(),[](const auto& row){return row.isNull();}));
        QVERIFY(win.thumbnails.isEmpty());
        QVERIFY(win.messages->findChildren<QMediaPlayer*>().isEmpty());
        win.channels->setCurrentRow(chatRow);
        QTRY_VERIFY(!win.lastMessages.isEmpty());
    }
    static void channelChanges(DesktopWindow& win){
        win.openView("channels");
        const bool mixed=win.workspace["voiceChat"].toBool();
        auto button=[&](const QString& key){
            for(auto* b:win.findChildren<QPushButton*>())if(b->isVisibleTo(&win)&&(b->accessibleName()==key || b->text()==key))return b;
            return static_cast<QPushButton*>(nullptr);
        };
        auto field=[&](const QString& key){
            for(auto* e:win.findChildren<QLineEdit*>())if(e->isVisibleTo(&win)&&e->accessibleName()==key)return e;
            return static_cast<QLineEdit*>(nullptr);
        };
        auto click=[&](QString key){QTRY_VERIFY_WITH_TIMEOUT(button(key),5000);button(key)->click();QCoreApplication::processEvents();};
        auto testMove=[&](QString source,QString destination,bool section){
            auto readOrder=[&]{
                QStringList result;
                for(auto v:win.workspace[section?"sectionOrder":"channels"].toArray())
                    result.append(section?v.toString():v.toObject()["id"].toString());
                return result;
            };
            auto* handle=button(source);auto* target=button(destination);QVERIFY(handle);QVERIFY(target);
            const auto original=readOrder();
            auto drag=[&]{
                handle=button(source);target=button(destination);QVERIFY(handle);QVERIFY(target);
                const auto global=target->mapToGlobal(QPoint(target->width()/2,2));
                QTest::mousePress(handle,Qt::LeftButton);
                QMouseEvent motion(QEvent::MouseMove,QPointF(handle->mapFromGlobal(global)),QPointF(global),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(handle,&motion);
                auto* ghost=win.findChild<QFrame*>("channelDragGhost");QVERIFY(ghost);QVERIFY(ghost->isVisibleTo(&win));
            };
            drag();QTest::keyClick(handle,Qt::Key_Escape);QTest::mouseRelease(handle,Qt::LeftButton);
            QVERIFY(!win.findChild<QFrame*>("channelDragGhost"));QCOMPARE(readOrder(),original);
            drag();QTest::mouseRelease(handle,Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(readOrder()!=original,4000);
            handle=button(source);QVERIFY(handle);QTest::keyClick(handle,Qt::Key_Down);
            QTRY_COMPARE_WITH_TIMEOUT(readOrder(),original,4000);
        };
        click("Добавить секцию");
        QComboBox* sectionType=nullptr;
        for(auto* box:win.findChildren<QComboBox*>())if(box->isVisibleTo(&win)&&box->accessibleName()=="Тип секции")sectionType=box;
        QVERIFY(bool(sectionType)!=mixed);
        if(sectionType)sectionType->setCurrentIndex(sectionType->findData("text"));
        QVERIFY(field("Название новой секции"));
        if(mixed){
            const auto count=win.workspace["sectionOrder"].toArray().size()+1;
            click("Создать");
            const auto emptyTitle=QString("Без названия %1").arg(count);
            QTRY_VERIFY_WITH_TIMEOUT(button("Изменить секцию "+emptyTitle),5000);
            QVERIFY(button("Изменить секцию "+emptyTitle)->text().isEmpty());
            QVERIFY(button("Изменить секцию "+emptyTitle)->width()>=36);
            click("Изменить секцию "+emptyTitle);
            QVERIFY(field("Название секции"));QVERIFY(field("Название секции")->text().isEmpty());
            field("Название секции")->setText("Пробная секция");click("Сохранить название секции");
        }else{
            field("Название новой секции")->setText("Пробная секция");click("Создать");
        }
        QTRY_VERIFY_WITH_TIMEOUT(button("Добавить канал: Пробная секция"),5000);
        auto voiceSwitch=[&]{
            for(auto* box:win.findChildren<QCheckBox*>())if(box->isVisibleTo(&win)&&box->accessibleName()=="Голосовой чат")return box;
            return static_cast<QCheckBox*>(nullptr);
        };
        click("Добавить канал: Пробная секция");QVERIFY(field("Название нового канала"));
        if(mixed){
            QVERIFY(voiceSwitch());QVERIFY(!voiceSwitch()->isChecked());
            voiceSwitch()->click();QCOMPARE(button("Выбрать иконку канала")->property("iconId").toString(),QString("sound"));
            voiceSwitch()->click();QCOMPARE(button("Выбрать иконку канала")->property("iconId").toString(),QString("hash"));
        }
        field("Название нового канала")->setText("Пробный канал");click("Создать");
        QTRY_VERIFY_WITH_TIMEOUT(button("Изменить Пробный канал"),5000);click("Изменить Пробный канал");
        auto* picker=button("Выбрать иконку канала");QVERIFY(picker);
        const auto originalIcon=picker->property("iconId");
        click("Выбрать иконку канала");
        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(&win,&deactivate);
        auto* coffee=button("Кофе");QVERIFY(coffee);QVERIFY(!coffee->rect().isEmpty());
        QTest::mouseClick(coffee,Qt::LeftButton);
        QCOMPARE(picker->property("iconId").toString(),QString("coffee"));QVERIFY(!button("Кофе"));
        click("Отменить изменения канала");click("Изменить Пробный канал");
        picker=button("Выбрать иконку канала");QVERIFY(picker);QCOMPARE(picker->property("iconId"),originalIcon);
        click("Выбрать иконку канала");click("Кофе");
        const bool acl=win.workspace["channelVisibility"].toBool();
        const auto access=QString(acl?UiText::WhoCanView():UiText::WhoCanPost());
        auto* posting=button(access);QVERIFY(posting);QCOMPARE(posting->text(),QString(acl?"Видят все":"Пишут все"));
        click(access);
        auto visibleCheck=[&](QString role){
            for(auto* box:win.findChildren<QCheckBox*>())if(box->isVisibleTo(&win)&&!box->property("visibility").toBool()&&box->property("roleId").isValid()&&box->property("roleId").toString()==role)return box;
            return static_cast<QCheckBox*>(nullptr);
        };
        auto* everyone=visibleCheck({});QVERIFY(everyone);QVERIFY(everyone->isChecked());
        everyone->click();QCOMPARE(posting->text(),QString(acl?"Видят все":"Только владелец"));
        auto* admin=visibleCheck("admin");QVERIFY(admin);admin->click();QCOMPARE(posting->text(),QString(acl?"Видят все":"Пишут роли · 1"));
        QTest::keyClick(admin,Qt::Key_Escape);QVERIFY(!admin->isVisibleTo(&win));
        QVERIFY(field("Название канала Пробный канал"));field("Название канала Пробный канал")->setText("Новое имя");click("Сохранить канал");
        click("Изменить Новое имя");picker=button("Выбрать иконку канала");QVERIFY(picker);
        QCOMPARE(picker->property("iconId").toString(),QString("coffee"));
        QCOMPARE(button(access)->text(),QString(acl?"Видят все":"Пишут роли · 1"));click(access);
        admin=visibleCheck("admin");QVERIFY(admin);QVERIFY(admin->isChecked());
        everyone=visibleCheck({});QVERIFY(everyone);everyone->click();QVERIFY(!admin->isChecked());click("Отменить изменения канала");
        if(mixed){
            auto channel=[&](const QString& title){
                for(auto value:win.workspace["channels"].toArray())if(value.toObject()["name"].toString()==title)return value.toObject();
                return QJsonObject{};
            };
            const auto group=win.workspace["channelSections"].toObject()[channel("Новое имя")["id"].toString()].toString();
            QVERIFY(!group.isEmpty());
            click("Добавить канал: Пробная секция");QVERIFY(voiceSwitch());QVERIFY(!voiceSwitch()->isChecked());voiceSwitch()->click();
            field("Название нового канала")->setText("Пробный голос");
            click(access);everyone=visibleCheck({});QVERIFY(everyone);everyone->click();QTest::keyClick(everyone,Qt::Key_Escape);
            click("Создать");click("Изменить Пробный голос");
            QVERIFY(voiceSwitch());QVERIFY(voiceSwitch()->isChecked());
            QCOMPARE(channel("Пробный голос")["kind"].toString(),QString("voice"));
            QCOMPARE(button(access)->text(),QString(acl?"Видят все":"Только владелец"));
            QCOMPARE(channel("Пробный голос")["posting"].toObject()["mode"].toString(),QString("roles"));
            QString textSection;
            for(auto value:win.workspace["sections"].toArray())if(value.toObject()["kind"]=="text"&&value.toObject()["id"].toString()!=group)textSection=value.toObject()["id"].toString();
            QVERIFY(!textSection.isEmpty());
            QComboBox* destination=nullptr;
            for(auto* box:win.findChildren<QComboBox*>())if(box->isVisibleTo(&win)&&box->accessibleName()=="Секция канала")destination=box;
            QVERIFY(destination);QVERIFY(destination->findData(textSection)>=0);
            destination->setCurrentIndex(destination->findData(textSection));click("Сохранить канал");
            const auto voiceId=channel("Пробный голос")["id"].toString();
            QTRY_COMPARE_WITH_TIMEOUT(win.workspace["channelSections"].toObject()[voiceId].toString(),textSection,5000);
            click("Изменить Пробный голос");QVERIFY(voiceSwitch());voiceSwitch()->click();click("Сохранить канал");
            QTRY_COMPARE_WITH_TIMEOUT(channel("Пробный голос")["kind"].toString(),QString("text"),5000);
            QCOMPARE(channel("Пробный голос")["posting"].toObject()["mode"].toString(),QString("roles"));
            click("Удалить Пробный голос");click("Удалить канал");QTRY_VERIFY_WITH_TIMEOUT(!button("Изменить Пробный голос"),5000);
        }
        QTRY_VERIFY_WITH_TIMEOUT(button("Удалить Новое имя"),5000);click("Удалить Новое имя");click("Отмена");QVERIFY(button("Изменить Новое имя"));
        click("Удалить Новое имя");click("Удалить канал");QTRY_VERIFY_WITH_TIMEOUT(button("Удалить пустую секцию Пробная секция"),5000);
        click("Удалить пустую секцию Пробная секция");QTRY_VERIFY_WITH_TIMEOUT(!button("Изменить секцию Пробная секция"),5000);
        const auto groups=win.workspace["sectionOrder"].toArray();
        QVERIFY(groups.size()>=2);
        auto groupName=[&](int n){return QString("Переместить секцию ")+Ui::byId(win.workspace["sections"].toArray(),groups[n].toString())["name"].toString();};
        testMove(groupName(1),groupName(0),true);
        QStringList voices;
        for(auto v:win.workspace["channels"].toArray()){
            auto channel=v.toObject();
            if(channel["kind"]=="voice")voices.append("Переместить канал "+channel["name"].toString());
        }
        QVERIFY(voices.size()>=2);testMove(voices[1],voices[0],false);
        win.openView("room");
    }
    static void longChatReactions(DesktopWindow& win){
        constexpr int count=45;
        int pending=count;QString error;
        for(int i=0;i<count;++i)
            win.api.request("POST","/api/messages",{{"channel",win.selected},{"clientId",QString::fromLatin1(DesktopProfile::randomKey())},{"text",QString("Прокрутка %1").arg(i)}},
                [&](QJsonObject,QString err){if(!err.isEmpty())error=err;--pending;});
        QTRY_COMPARE_WITH_TIMEOUT(pending,0,10000);QVERIFY2(error.isEmpty(),qPrintable(error));
        win.loadMessages();QTRY_VERIFY_WITH_TIMEOUT(win.messages->count()>=count,7000);
        auto* list=win.messages;auto* bar=list->verticalScrollBar();bar->setValue(bar->maximum()/2+5);
        auto* first=list->itemAt(1,0);QVERIFY(first);
        const int row=list->row(first);QVERIFY(row>0);
        const auto id=list->item(row+2)->data(Qt::UserRole).toJsonObject()["id"].toString();
        const auto pinned=first->data(Qt::UserRole).toJsonObject()["id"].toString();
        const int y=list->visualItemRect(first).top();
        auto check=[&]{
            const auto* now=list->itemAt(1,0);QVERIFY(now);QCOMPARE(now->data(Qt::UserRole).toJsonObject()["id"].toString(),pinned);
            QCOMPARE(list->visualItemRect(now).top(),y);
        };
        win.toggleReaction(id,"☕");
        QTRY_VERIFY_WITH_TIMEOUT(Ui::byId(win.lastMessages,id)["reactions"].toObject()["☕"].toArray().contains(win.selfId),7000);check();
        auto* target=list->itemWidget(list->item(row+2));QVERIFY(target);
        QPushButton* undo=nullptr;
        for(auto* b:target->findChildren<QPushButton*>())if(b->accessibleName().contains("Убрать реакцию"))undo=b;
        QVERIFY(undo);QTest::mouseClick(undo,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(Ui::byId(win.lastMessages,id)["reactions"].toObject()["☕"].toArray().isEmpty(),7000);check();
        win.refresh();QTest::qWait(250);check();
    }
    static void invitations(DesktopWindow& win){
        win.openView("roles");
        auto* section=win.detailLayout->itemAt(0)->widget()->findChild<QWidget*>("invitationSettings");
        QVERIFY(section);QTRY_VERIFY(section->isVisible());
        auto visibleButton=[&](const QString& name){
            for(auto* b:section->findChildren<QPushButton*>())
                if(b->isVisibleTo(section) && b->text()==name)return b;
            return static_cast<QPushButton*>(nullptr);
        };
        auto* type=section->findChild<QComboBox*>();QVERIFY(type);
        QVERIFY(!type->isVisible());QVERIFY(visibleButton("Создать приглашение"));
        visibleButton("Создать приглашение")->click();
        QTRY_VERIFY(type->isVisible());QCOMPARE(type->count(),6);
        auto* label=section->findChild<QLineEdit*>("inviteLabel");QVERIFY(label);QCOMPARE(label->maxLength(),80);
        label->setText("Черновик");
        type->setCurrentIndex(1);visibleButton("Отмена")->click();QVERIFY(!type->isVisible());
        auto* open=visibleButton("Создать приглашение");QVERIFY(open);open->click();QCOMPARE(type->currentData().toInt(),3600);
        auto* submit=section->findChild<QPushButton*>("inviteSubmit");QVERIFY(submit);
        auto ids=[&]{
            QSet<QString> result;
            for(const auto v:win.workspace["invitations"].toArray())result.insert(v.toObject()["id"].toString());
            return result;
        };
        QVERIFY(label->text().isEmpty());label->setText("  Для команды  ");
        const auto before=ids();submit->click();QTRY_COMPARE(ids().size(),before.size()+1);QVERIFY(!type->isVisible());
        const auto added=ids()-before;const auto item=Ui::byId(win.workspace["invitations"].toArray(),*added.begin());
        QCOMPARE(item["singleUse"].toBool(),false);QVERIFY(item["expiresAt"].toInteger()>item["createdAt"].toInteger());
        QCOMPARE(item["label"].toString(),QString("Для команды"));
        auto* list=section->findChild<QScrollArea*>();QVERIFY(list);
        auto* firstCard=list->widget()->layout()->itemAt(0)->widget();QVERIFY(firstCard);
        QTRY_VERIFY(list->viewport()->height()>=qMin(400,firstCard->sizeHint().height()));
        QTRY_VERIFY(firstCard->visibleRegion().contains(firstCard->rect().center()));
        QStringList labels;for(auto* caption:firstCard->findChildren<QLabel*>())labels.append(caption->text());
        QVERIFY(labels.contains("Для команды"));QVERIFY(labels.contains("Многоразовое"));QVERIFY(labels.contains("Только что создано"));
        QVERIFY(labels.join(" ").contains("Создано "));QVERIFY(labels.join(" ").contains("До "));
        auto* link=firstCard->findChild<QLineEdit*>("inviteLink");QVERIFY(link && link->isReadOnly());
        QCOMPARE(link->text(),ServerLinks::invitation(win.api.server,item["code"].toString(),item["shortLink"].toBool()));
        QPushButton* revoke=nullptr;
        for(auto* b:section->findChildren<QPushButton*>())if(b->accessibleName()=="Отозвать приглашение "+*added.begin())revoke=b;
        QVERIFY(revoke);revoke->click();QTRY_COMPARE(ids(),before);
        win.openView("room");
    }
    static void memberSettings(DesktopWindow& owner,const QString& memberId){
        owner.refresh();
        QTRY_VERIFY(!Ui::byId(owner.workspace["members"].toArray(),memberId).isEmpty());
        owner.openView("roles");
        auto* section=owner.detailLayout->itemAt(0)->widget()->findChild<QWidget*>("memberSettings");
        QVERIFY(section);QTRY_VERIFY(section->isVisible());
        auto* search=section->findChild<QLineEdit*>();QVERIFY(search);
        auto findButton=[&](const QString& text){
            for(auto* b:section->findChildren<QPushButton*>())if(b->isVisibleTo(section)&&b->text()==text)return b;
            return static_cast<QPushButton*>(nullptr);
        };
        auto hasText=[&](const QString& text){
            for(auto* l:section->findChildren<QLabel*>())if(l->isVisibleTo(section)&&l->text()==text)return true;
            return false;
        };
        search->setText("неизвестный участник");
        QVERIFY(hasText("Найдено: 0"));QVERIFY(hasText("Никого не нашли. Попробуйте другое имя."));
        search->setText(owner.self["name"].toString());
        QVERIFY(hasText("Найдено: 1"));QVERIFY(!findButton("Роли"));QVERIFY(!findButton("Заблокировать"));
        search->setText("  сОБеСеД  ");QVERIFY(hasText("Найдено: 1"));
        QTRY_VERIFY(findButton("Заблокировать"));findButton("Заблокировать")->click();
        QTRY_VERIFY(findButton("Отмена"));findButton("Отмена")->click();
        QVERIFY(!findButton("Подтвердить"));
        QTRY_VERIFY(findButton("Роли"));findButton("Роли")->click();
        auto* panel=section->findChild<QFrame*>("rolePopup");QVERIFY(panel);
        auto* role=panel->findChild<QCheckBox*>();QVERIFY(role);QVERIFY(role->isEnabled());
        const auto label=role->text();QString key;
        for(const auto item:owner.workspace["roles"].toArray())
            if(item.toObject()["name"]==label)key=item.toObject()["id"].toString();
        QVERIFY(!key.isEmpty());
        const bool original=role->isChecked();
        auto assigned=[&]{return Ui::byId(owner.workspace["members"].toArray(),memberId)["roleIds"].toArray().contains(key);};
        role->click();QTRY_COMPARE(assigned(),!original);QTRY_VERIFY(role->isEnabled());
        role->click();QTRY_COMPARE(assigned(),original);panel->close();
        QTRY_VERIFY(findButton("Заблокировать"));findButton("Заблокировать")->click();
        QTRY_VERIFY(findButton("Подтвердить"));
        for(auto* box:section->findChildren<QComboBox*>())if(box->isVisibleTo(section)){
            QCOMPARE(box->count(),6);box->setCurrentIndex(1);
        }
        findButton("Подтвердить")->click();
        QTRY_VERIFY(Ui::byId(owner.workspace["members"].toArray(),memberId)["blocked"].toBool());
        QVERIFY(Ui::byId(owner.workspace["members"].toArray(),memberId)["blockedUntil"].toInteger()>0);
        QTRY_VERIFY(findButton("Разблокировать"));findButton("Разблокировать")->click();
        QTRY_VERIFY(findButton("Подтвердить"));findButton("Подтвердить")->click();
        QTRY_VERIFY(!Ui::byId(owner.workspace["members"].toArray(),memberId)["blocked"].toBool());
        owner.openView("room");
    }
    static void stageBadLocalRelease(DesktopWindow& win){
        // Exercise the real download and integrity checks without a published release or restarting the test runner.
        QCOMPARE(win.api.server.host(),QString("127.0.0.1"));auto* updater=win.updates;
        QVERIFY(!updater->working);updater->asset=win.api.server.resolved(QUrl("/healthz"));
        updater->expected=8192;updater->digest=QString(64,'0');updater->version="9.9.9";updater->refresh();
    }
    static void generalSettings(DesktopWindow& win){
        win.openView("general");
        QLineEdit *quota=nullptr,*file=nullptr;QPushButton* save=nullptr;
        for(auto* field:win.detailPage->findChildren<QLineEdit*>()){
            if(field->accessibleName().startsWith("Лимит хранения"))quota=field;
            if(field->accessibleName().startsWith("Макс. размер файла"))file=field;
        }
        for(auto* b:win.detailPage->findChildren<QPushButton*>())if(b->accessibleName()=="Обновить лимиты")save=b;
        QVERIFY(quota && file && save);QTRY_VERIFY(file->isEnabled());
        QCOMPARE(file->size(),QSize(68,38));QCOMPARE(quota->size(),file->size());
        const auto edit=[](QLineEdit* field,QString value){field->selectAll();QTest::keyClicks(field,value);};
        edit(quota,"1");edit(file,"820");save->click();QVERIFY(save->isEnabled());
        edit(file,"819");save->click();QTRY_VERIFY(file->isEnabled() && !save->isEnabled());
        bool checkedLimits=false;win.api.request("GET","/api/storage",{},[&](QJsonObject data,QString issue){
            const auto p=data["policy"].toObject();checkedLimits=issue.isEmpty()&&p["limitBytes"].toInteger()==1073741824LL&&p["maxFileBytes"].toInteger()==819LL*1048576;
        });QTRY_VERIFY(checkedLimits);
        const auto output=qEnvironmentVariable("NIMBO_SETTINGS_SHOTS");
        if(!output.isEmpty()){
            QDir().mkpath(output);auto size=win.size();
            for(int width:{1264,730}){
                win.resize(width,784);
                for(auto view:{"general","audio","keys"}){
                    win.openView(view);QTest::qWait(300);
                    auto* section=win.detailLayout->itemAt(0)->widget()->findChild<QWidget*>("settingsSection");QVERIFY(section);
                    QVERIFY(section->grab().save(output+QString("/%1-%2.png").arg(view).arg(width)));
                }
            }
            win.resize(size);win.openView("general");
        }
        const QString inbox=qEnvironmentVariable("NIMBO_QA_UPDATE_INBOX");
        if(!inbox.isEmpty()){
            QVERIFY(win.api.server.host()=="127.0.0.1");
            auto* panel=win.detailPage->findChild<QWidget*>("serverUpdates");QVERIFY(panel);
            QPushButton *check=nullptr,*install=nullptr;
            for(auto* b:panel->findChildren<QPushButton*>()){
                if(b->text()=="Проверить обновления")check=b;
                if(b->text()=="Обновить")install=b;
            }
            QVERIFY(check && install);QTRY_VERIFY(install->isVisibleTo(panel));
            auto* scroll=win.detailPage->findChild<QScrollArea*>("settingsScroll");
            auto* nav=win.detailPage->findChild<QWidget*>("settingsNavPanel");QVERIFY(scroll && nav);
            scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            const auto navAt=nav->mapTo(&win,QPoint());
            check->click();
            const QString marker=inbox+"/check";QTRY_VERIFY(QFile::exists(marker));
            QVERIFY(!QFile::exists(inbox+"/install"));QTRY_VERIFY(!install->isVisibleTo(panel));
            QVERIFY(QFile::remove(marker));QTRY_VERIFY_WITH_TIMEOUT(install->isVisibleTo(panel),3000);
            QCOMPARE(nav->mapTo(&win,QPoint()),navAt);QVERIFY(!nav->visibleRegion().isEmpty());
            stageBadLocalRelease(win);
            install->click();QTRY_VERIFY(QFile::exists(marker));QVERIFY(QFile::remove(marker));QTRY_VERIFY(QFile::exists(inbox+"/install"));
            QTRY_VERIFY(win.updates->status().contains("Контрольная сумма"));win.updates->asset.clear();win.updates->refresh();
            QFile request(inbox+"/install");QVERIFY(request.open(QIODevice::ReadOnly));QCOMPARE(request.readAll(),QByteArray("server-v1.2.3"));request.close();
            QVERIFY(QFile::remove(inbox+"/install"));
            QPushButton* rollback=nullptr;for(auto* b:panel->findChildren<QPushButton*>())if(b->text().startsWith("Откатиться на server-v1.2.2"))rollback=b;
            QVERIFY(rollback);QTRY_VERIFY_WITH_TIMEOUT(rollback->isEnabled(),6500);rollback->click();
            QTRY_VERIFY(request.exists());QVERIFY(request.open(QIODevice::ReadOnly));QCOMPARE(request.readAll(),QByteArray("rollback:server-v1.2.2"));request.close();QVERIFY(QFile::remove(inbox+"/install"));
        }
        win.openView("room");
    }
public:
    static bool fontSamples(const QString& directory){
        QTemporaryDir profileDir;
        if(!profileDir.isValid() || !QDir().mkpath(directory))return false;
        QApplication::setStyle("Fusion");
        DesktopWindow win(profileDir.path());
        win.setAttribute(Qt::WA_DontShowOnScreen);win.resize(1264,784);win.show();
        win.pages->setCurrentIndex(1);win.messages->show();
        win.lastMessages=QJsonArray{QJsonObject{{"id","sample"},{"name","Автор"},{"text","Проверка переписки"}}};
        win.updateMessageRows();QApplication::processEvents();
        auto* body=win.messages->findChild<QTextBrowser*>("messageBody");
        if(!body)return false;
        for(const auto& sample:{QStringLiteral("latin"),QStringLiteral("cyrillic"),QStringLiteral("chat")}){
            QWidget* widget=sample=="chat"?static_cast<QWidget*>(body):static_cast<QWidget*>(win.profileName);
            if(sample!="chat")win.profileName->setText(sample=="latin"?"he he":"Тестер");
            const auto original=widget->font();
            auto resolved=QRawFont::fromFont(original);
            QRawFont bundled(QCoreApplication::applicationDirPath()+QString("/assets/Roboto-%1.ttf").arg(sample=="chat"?400:500),original.pixelSize());
            qInfo()<<sample<<resolved.familyName()<<resolved.styleName()<<original.pixelSize()
                   <<"same outlines"<<(resolved.isValid() && bundled.isValid() && resolved.fontTable("glyf")==bundled.fontTable("glyf"));
            for(auto hint:{QFont::PreferDefaultHinting,QFont::PreferNoHinting,QFont::PreferVerticalHinting,QFont::PreferFullHinting}){
                auto font=original;font.setHintingPreference(hint);widget->setFont(font);
                const QRect bounds(widget->mapTo(&win,QPoint(-2,0)),QSize(sample=="chat"?157:47,widget->height()));
                if(!win.grab(bounds).save(directory+"/"+sample+"-"+QString::number(hint)+".png"))return false;
            }
            for(const auto strategy:{QFont::PreferAntialias,QFont::NoSubpixelAntialias,QFont::PreferQuality}){
                auto font=original;font.setStyleStrategy(strategy);widget->setFont(font);
                const QRect bounds(widget->mapTo(&win,QPoint(-2,0)),QSize(sample=="chat"?157:47,widget->height()));
                if(!win.grab(bounds).save(directory+"/"+sample+"-"+QString::number(int(strategy)+10)+".png"))return false;
            }
            widget->setFont(original);
        }
        return true;
    }
private slots:
    void callGalleryLiveResize(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1")QSKIP("Temporary local workspace required");
        QTemporaryDir folder;QVERIFY(folder.isValid());
        DesktopWindow w(folder.path(),true);w.setAttribute(Qt::WA_DontShowOnScreen);
        w.resize(1152,640);w.show();w.address->setText(url);w.nickname->setText("Stage QA");
        w.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));w.loginButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.rooms.isEmpty(),11000);w.openView("room");
        for(int i=0;i<w.channels->count();++i){
            if(w.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]!="voice")continue;
            w.channels->setCurrentRow(i);break;
        }
        w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,14000);
        bool ready=false;QString problem;
        w.api.request("PATCH","/api/channels/"+w.selected+"/files",{{"enabled",true}},
            [&](auto,QString error){problem=error;ready=true;});
        QTRY_VERIFY(ready);QVERIFY2(problem.isEmpty(),qPrintable(problem));
        w.attachFiles({QDir(qEnvironmentVariable("NIMBO_QA_CHAT_FIXTURES")).filePath("animation.webp")});
        QTRY_COMPARE(w.fileDrafts[w.selected].size(),1);w.sendButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.sending && w.outbox.isEmpty() && w.messages->findChild<QWidget*>("attachmentImage"),10000);
        w.messages->scrollToBottom();w.grab();
        QTRY_VERIFY_WITH_TIMEOUT(w.messages->findChild<QMovie*>("chatWebpMovie"),6000);
        const bool before=qEnvironmentVariableIsSet("NIMBO_QA_STAGE_BASELINE");
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        auto card=[&]()->QWidget*{return w.frameHosts.value(w.callIdentity+"/camera").data();};
        QTRY_VERIFY(card() && card()->isVisible());
        const auto corner=QPoint(43,43);
        auto hover=[&](QWidget* surface){
            const QPointF point=corner;
            QEnterEvent enter(point,point,surface->mapToGlobal(corner));QApplication::sendEvent(surface,&enter);
            QTest::mouseMove(surface,corner);QTest::qWait(180);
        };
        hover(card());
        auto countExit=[&]{
            int count=0;
            for(auto* b:card()->findChildren<QAbstractButton*>())
                if(b->accessibleName()==UiText::LeaveVoiceChannel())++count;
            return count;
        };
        qInfo()<<"self leave buttons"<<countExit()<<"focusable"<<card()->findChildren<QAbstractButton*>().size();
        QVERIFY(w.grab().save(dir+"/self-hover.png"));
        if(!before){
            QCOMPARE(countExit(),0);QVERIFY(!card()->childAt(corner));
            QTest::mouseClick(card(),Qt::LeftButton,Qt::NoModifier,corner);
            QTest::qWait(150);QVERIFY(w.inCall && !w.leavingVoice);
            for(auto* control:card()->findChildren<QWidget*>())QVERIFY(!(control->focusPolicy() & Qt::TabFocus));
        }
        struct Probe final : QObject {
            int hides=0,resizes=0,created=0;
            bool eventFilter(QObject* object,QEvent* event) override {
                if(object->objectName()=="voiceCard"){
                    if(event->type()==QEvent::Hide)++hides;
                    if(event->type()==QEvent::Resize)++resizes;
                    if(event->type()==QEvent::Show)++created;
                }
                return false;
            }
        } probe;
        qApp->installEventFilter(&probe);
        auto* original=card();
        int invalid=0,replaced=0;
        QSet<QRgb> frames;
        for(int leg=0;leg<6;++leg)for(int i=0;i<=28;++i){
            const int f=(leg%2?28-i:i);
            w.resize(1152-qRound(162.*f/28),640-qRound(85.*f/28));
            QTest::qWait(8);
            auto* tile=card();
            if(tile!=original)++replaced;
            if(!tile || !tile->isVisible() || tile->visibleRegion().isEmpty())++invalid;
            if(auto* frame=w.messages->findChild<QMovie*>("chatWebpMovie"))
                frames.insert(frame->currentPixmap().toImage().pixel(15,15));
        }
        qApp->removeEventFilter(&probe);
        qInfo()<<"174 sizes, hides / shows / tile resizes / changed pointer / missing / WebP colors"
               <<probe.hides<<probe.created<<probe.resizes<<replaced<<invalid<<frames.size();
        if(before){QVERIFY(probe.hides>0);w.leaveCall();QTRY_VERIFY(!w.inCall);return;}
        QCOMPARE(probe.hides,0);QCOMPARE(probe.created,0);QCOMPARE(replaced,0);QCOMPARE(invalid,0);
        QVERIFY(probe.resizes>120);QVERIFY(frames.size()>1);
        QVERIFY(w.joinButton->isVisible());QVERIFY(w.joinButton->isEnabled());
        QTest::mouseClick(w.joinButton,Qt::LeftButton);QTRY_VERIFY_WITH_TIMEOUT(!w.inCall,10000);
        QTRY_VERIFY(!w.leavingVoice);
        w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,14000);
        auto channelLeave=[&]()->QPushButton*{
            auto* row=w.channels->itemWidget(w.channels->currentItem());
            if(!row)return nullptr;
            if(row->objectName()=="channelLeave")return qobject_cast<QPushButton*>(row);
            return row->findChild<QPushButton*>("channelLeave");
        };
        QTRY_VERIFY(channelLeave() && channelLeave()->isEnabled());
        channelLeave()->click();QTRY_VERIFY_WITH_TIMEOUT(!w.inCall,10000);
    }

    void callChatSplitter(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1")QSKIP("Requires disposable chat server");
        const QDir fixtures(qEnvironmentVariable("NIMBO_QA_CHAT_FIXTURES"));
        const QDir shots(qEnvironmentVariable("NIMBO_SCREEN_SHOTS"));
        QTemporaryDir dir;QVERIFY(dir.isValid());
        DesktopWindow w(dir.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1152,780);w.show();
        w.address->setText(url);w.nickname->setText("Call QA");w.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        w.loginButton->click();QTRY_VERIFY_WITH_TIMEOUT(!w.rooms.isEmpty(),10000);
        w.openView("room");
        QString textRoom,voice;
        for(const auto& entry:w.rooms){
            const auto channel=entry.toObject();
            if(channel["kind"]=="text")textRoom=channel["id"].toString();
            if(channel["kind"]=="voice" && voice.isEmpty())voice=channel["id"].toString();
        }
        QVERIFY(!textRoom.isEmpty() && !voice.isEmpty());
        w.openChannelChat(voice);w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,15000);
        auto* grip=w.findChild<QWidget*>("callChatSplitter");QVERIFY(grip);
        auto settle=[](){QCoreApplication::processEvents();QTest::qWait(85);};
        auto capture=[&](const QString& label){
            const auto room=w.roomPage->size();
            qInfo()<<label<<w.size()<<"room"<<room<<"stage"<<w.callPane->width()<<"chat"<<w.chatPane->width()
                   <<"handle"<<grip->geometry()<<"dock minimum"<<w.dock->minimumSizeHint().width();
            return shots.path().isEmpty() || w.grab().save(shots.filePath(label+".png"));
        };
        auto change=[&](int dx){
            const auto center=grip->rect().center();
            const auto end=grip->mapToGlobal(center)+QPoint(dx,0);
            QTest::mousePress(grip,Qt::LeftButton,Qt::NoModifier,center);
            QMouseEvent move(QEvent::MouseMove,grip->mapFromGlobal(end),end,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QCoreApplication::sendEvent(grip,&move);
            QCoreApplication::processEvents();
            QTest::mouseRelease(grip,Qt::LeftButton,Qt::NoModifier,grip->mapFromGlobal(end));settle();
        };
        auto reset=[&]{QTest::mouseDClick(grip,Qt::LeftButton);settle();};
        auto fits=[&]{
            QVERIFY(grip->isVisible());QCOMPARE(grip->width(),8);
            QCOMPARE(w.chatPane->x()-w.callPane->geometry().right()-1,8);
            QVERIFY(w.callPane->width()>=360);
            QVERIFY(w.chatPane->width()>=280);
            for(auto* button:w.dock->findChildren<QPushButton*>(QString(),Qt::FindDirectChildrenOnly))
                if(button->isVisible())QVERIFY(w.dock->rect().contains(button->geometry()));
        };
        settle();QVERIFY(capture("default-1152"));fits();QCOMPARE(w.chatPane->width(),304);
        QCOMPARE(grip->cursor().shape(),Qt::SplitHCursor);
        change(1400);QCOMPARE(w.chatPane->width(),280);fits();
        change(-1400);fits();QCOMPARE(w.callPane->width(),qMax(360,w.callPane->minimumSizeHint().width()));
        const auto high=w.chatPane->width();QVERIFY(high>400);
        QTest::keyClick(grip,Qt::Key_Right);settle();QCOMPARE(w.chatPane->width(),high-16);
        QTest::keyClick(grip,Qt::Key_Left);settle();QCOMPARE(w.chatPane->width(),high);
        reset();QCOMPARE(w.chatPane->width(),304);
        bool policyReady=false;QString problem;
        w.api.request("PATCH","/api/channels/"+voice+"/files",{{"enabled",true}},
            [&](auto,QString error){problem=error;policyReady=true;});
        QTRY_VERIFY(policyReady);QVERIFY2(problem.isEmpty(),qPrintable(problem));
        const QStringList names{"static.avif","animation.webp","last-photo.png","clip.mp4"};
        auto attachment=[&](const QString& name)->QWidget*{
            for(int i=0;i<w.messages->count();++i){
                auto* row=w.messages->itemWidget(w.messages->item(i));if(!row)continue;
                for(auto* child:row->findChildren<QWidget*>())
                    if((child->objectName()=="attachmentImage" || child->objectName()=="videoAttachment") &&
                       child->accessibleName().endsWith(name))return child;
            }
            return nullptr;
        };
        auto* scroll=w.messages->verticalScrollBar();
        auto pinned=[&]{return scroll->value()==scroll->maximum();};
        for(const auto& name:names){
            w.attachFiles({fixtures.filePath(name)});
            QTRY_COMPARE(w.fileDrafts[w.selected].size(),1);
            w.sendButton->click();
            QTRY_VERIFY_WITH_TIMEOUT(w.outbox.isEmpty() && !w.sending && attachment(name),12000);
            w.messages->scrollToBottom();
            QTRY_VERIFY_WITH_TIMEOUT(attachment(name)->property("posterReady").toBool(),10500);
            QTRY_VERIFY(pinned());settle();
        }
        QList<QSize> original;
        for(const auto& name:names)original.append(attachment(name)->size());
        auto* video=attachment("clip.mp4");
        QTest::mouseClick(video,Qt::LeftButton);
        auto* player=video->findChild<QMediaPlayer*>("attachmentPlayback");
        QTRY_VERIFY_WITH_TIMEOUT((player=video->findChild<QMediaPlayer*>("attachmentPlayback")) && player->position()>65,6500);
        const auto time=player->position();
        const auto stableCard=w.frameHosts.value(w.callIdentity+"/camera");
        QVERIFY(stableCard && stableCard->isVisible());
        change(-135);QCOMPARE(w.chatPane->width(),439);
        QVERIFY(stableCard && stableCard->isVisible());
        QCOMPARE(w.frameHosts.value(w.callIdentity+"/camera").data(),stableCard.data());
        QTRY_VERIFY(pinned());
        QVERIFY(capture("video-1152-439"));
        QCOMPARE(video->findChild<QMediaPlayer*>("attachmentPlayback"),player);
        QTRY_VERIFY(player->position()>time+60);QCOMPARE(player->playbackState(),QMediaPlayer::PlayingState);
        QTest::mouseClick(video,Qt::LeftButton);
        change(-1100);fits();QVERIFY(pinned());
        for(int i=0;i<names.size();++i){
            auto* media=attachment(names[i]);QVERIFY(media);
            const auto before=original[i],after=media->size();const int controls=i==3?32:0;
            qInfo()<<"media"<<names[i]<<before<<"to"<<after;
            QVERIFY(after.width()>before.width()*1.4);
            QVERIFY(qAbs(double(before.width())/(before.height()-controls)-double(after.width())/(after.height()-controls))<.025);
            QVERIFY(media->width()<w.messages->viewport()->width());
        }
        auto* anchor=w.messages->item(1);w.messages->scrollToItem(anchor,QAbstractItemView::PositionAtTop);
        settle();QTRY_VERIFY(w.messages->findChild<QMovie*>("chatWebpMovie"));
        auto* movie=w.messages->findChild<QMovie*>("chatWebpMovie");
        const int start=w.messages->visualItemRect(anchor).top();
        const auto color=movie->currentPixmap().toImage().pixelColor(24,24);
        change(60);QCOMPARE(w.messages->visualItemRect(anchor).top(),start);
        QTRY_COMPARE(w.messages->findChild<QMovie*>("chatWebpMovie"),movie);
        QTRY_VERIFY(movie->currentPixmap().toImage().pixelColor(24,24)!=color);
        QVERIFY(capture("webp-1152"));
        w.resize(1808,960);settle();reset();QCOMPARE(w.chatPane->width(),402);
        change(-514);QCOMPARE(w.chatPane->width(),916);
        w.messages->scrollToBottom();settle();fits();
        QVERIFY(capture("wide-1808-916"));
        auto* portrait=attachment("last-photo.png");QVERIFY(portrait);
        auto* row=portrait->parentWidget();
        const auto cursor=QPointF(row->rect().center());
        QEnterEvent enterRow(cursor,cursor,row->mapToGlobal(cursor.toPoint()));
        QCoreApplication::sendEvent(row,&enterRow);
        auto* actions=row->findChild<QWidget*>("messageActions");QVERIFY(actions && actions->isVisible());
        QCOMPARE(actions->x()-portrait->geometry().right()-1,8);
        QCOMPARE(actions->geometry().bottom(),portrait->geometry().bottom());
        QTest::mouseMove(actions,actions->rect().center());QVERIFY(actions->isVisible());
        QVERIFY(capture("wide-actions-1808"));
        QEvent leave(QEvent::Leave);QCoreApplication::sendEvent(row,&leave);
        w.messages->scrollToItem(w.messages->item(2),QAbstractItemView::PositionAtTop);
        settle();scroll->setValue(scroll->value()+51);
        const int offset=w.messages->visualItemRect(w.messages->item(2)).top();
        QCOMPARE(offset,-51);
        change(180);QCOMPARE(w.messages->visualItemRect(w.messages->item(2)).top(),offset);
        change(-180);QCOMPARE(w.messages->visualItemRect(w.messages->item(2)).top(),offset);
        qInfo()<<"Reading anchor / resized twice"<<offset<<"width"<<w.chatPane->width();
        w.messages->scrollToBottom();settle();
        const auto preference=[&]{return QSettings(dir.path()+"/desktop.ini",QSettings::IniFormat).value("voiceChatWidth").toInt();};
        QCOMPARE(preference(),916);
        w.resize(1152,780);settle();fits();QVERIFY(w.chatPane->width()<916);QCOMPARE(preference(),916);
        w.setMemberPanel(true,false);settle();QVERIFY(capture("roster-1152"));fits();QCOMPARE(preference(),916);
        w.setMemberPanel(false,false);w.resize(1808,960);settle();QCOMPARE(w.chatPane->width(),916);
        w.media->changeVideo(false,1,{},{},{});QTRY_COMPARE_WITH_TIMEOUT(w.cameraMode,1,10000);
        w.media->changeVideo(true,1,{},{},{});QTRY_COMPARE_WITH_TIMEOUT(w.screenMode,1,10000);
        settle();change(-1800);fits();QVERIFY(capture("two-sources-1808"));
        w.setMemberPanel(true,false);settle();fits();QVERIFY(capture("two-sources-members-1808"));
        w.resize(1152,780);settle();QVERIFY(capture("two-sources-members-1152"));fits();
        w.setMemberPanel(false,false);settle();fits();
        w.media->changeVideo(true,0,{},{},{});QTRY_COMPARE(w.screenMode,0);
        w.media->changeVideo(false,0,{},{},{});QTRY_COMPARE(w.cameraMode,0);
        w.resize(780,730);settle();QVERIFY(!grip->isVisible());QVERIFY(w.chatPane->isVisible());
        QVERIFY(w.chatPane->y()>w.callPane->geometry().bottom());QVERIFY(capture("stacked-780"));
        w.resize(1808,960);settle();fits();reset();QCOMPARE(preference(),0);
        w.openChannelChat(textRoom);settle();QVERIFY(!grip->isVisible());QCOMPARE(w.chatPane->width(),w.roomPage->width());
        w.openChannelChat(voice);settle();fits();QCOMPARE(w.chatPane->width(),402);
        w.leaveCall();QTRY_VERIFY_WITH_TIMEOUT(!w.inCall,10000);settle();
        QVERIFY(!grip->isVisible());QCOMPARE(w.chatPane->width(),w.roomPage->width());
        QTRY_COMPARE(w.messages->count(),names.size());
        QTRY_VERIFY(attachment("clip.mp4") && attachment("clip.mp4")->width()<=480);
        QVERIFY(capture("after-exit-1808"));
    }

    void chatAttachmentGeometry(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        const QDir fixtures(qEnvironmentVariable("NIMBO_QA_CHAT_FIXTURES"));
        const auto shots=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        if(QUrl(url).host()!="127.0.0.1" || !fixtures.exists("static.avif"))QSKIP("Requires local attachment fixtures");
        QTemporaryDir ownerDir,guestDir,downloads;
        DesktopWindow owner(ownerDir.path(),true),guest(guestDir.path(),true);
        auto enter=[&](DesktopWindow& client,const QString& nick,const QString& invite){
            client.resize(1152,780);client.show();
            client.address->setText(url);client.nickname->setText(nick);client.password->setText(invite);
            client.loginButton->click();QTRY_VERIFY(!client.rooms.isEmpty());client.openView("room");
            for(int i=0;i<client.channels->count();++i){
                if(client.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]!="voice")continue;
                client.channels->setCurrentRow(i);break;
            }
            client.join();QTRY_VERIFY_WITH_TIMEOUT(client.inCall,12000);
        };
        enter(owner,"Attachment QA",qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        QVERIFY(owner.inCall);
        bool policyReady=false;QString problem,invite;
        owner.api.request("PATCH","/api/channels/"+owner.selected+"/files",{{"enabled",true}},
            [&](auto,QString error){problem=error;policyReady=true;});
        QTRY_VERIFY(policyReady);QVERIFY2(problem.isEmpty(),qPrintable(problem));
        owner.api.request("POST","/api/invitations",{{"seconds",3600},{"singleUse",false}},
            [&](QJsonObject result,QString){invite=result["code"].toString();});
        QTRY_VERIFY(!invite.isEmpty());
        enter(guest,"Chat QA",invite);QVERIFY(guest.inCall);
        auto snap=[&](QWidget* widget,const QString& name){
            return shots.isEmpty() || widget->grab().save(shots+"/"+name+".png");
        };
        auto submit=[&](QString name){
            const auto path=fixtures.filePath(name);
            QVERIFY(QFileInfo::exists(path));owner.attachFiles({path});
            QTRY_COMPARE(owner.fileDrafts[owner.selected].size(),1);
            owner.sendButton->click();
            QTRY_VERIFY_WITH_TIMEOUT(!owner.sending && owner.outbox.isEmpty(),12000);
            QTRY_VERIFY_WITH_TIMEOUT(std::any_of(guest.lastMessages.begin(),guest.lastMessages.end(),[&](const QJsonValue& value){
                const auto msg=value.toObject();
                if(msg["attachment"].toObject()["name"]==name)return true;
                for(const auto& file:msg["attachments"].toArray())if(file.toObject()["name"]==name)return true;
                return false;
            }),12000);
        };
        owner.attachFiles({fixtures.filePath("clip.mp4")});
        QTRY_VERIFY(owner.draftPanel->findChild<QWidget*>("fileDraft"));
        auto* chip=owner.draftPanel->findChild<QWidget*>("fileDraft");QVERIFY(chip);
        auto* remove=chip->findChild<QPushButton*>();QVERIFY(remove);
        QVERIFY(owner.draftPanel->width()>chip->width());
        const auto panel=owner.chatPane->grab().toImage();
        const QPoint clear=owner.draftPanel->mapTo(owner.chatPane,QPoint(owner.draftPanel->width()-18,chip->geometry().center().y()));
        QCOMPARE(panel.pixelColor((clear*panel.devicePixelRatio())),QColor("#101010"));
        QVERIFY(snap(&owner,"50-draft"));
        QTest::mouseClick(remove,Qt::LeftButton);QTRY_VERIFY(owner.fileDrafts[owner.selected].isEmpty());
        owner.compose->setPlainText("Synthetic attachment QA");
        submit("clip.mp4");
        auto* video=guest.messages->findChild<QWidget*>("videoAttachment");QVERIFY(video);
        QTRY_VERIFY_WITH_TIMEOUT(video->property("posterReady").toBool(),8000);
        auto inside=[&](QWidget* card){
            const auto* viewport=guest.messages->viewport();
            const auto x=card->mapToGlobal(QPoint()).x()-viewport->mapToGlobal(QPoint()).x();
            return x>=0 && x+card->width()<=viewport->width();
        };
        QVERIFY(inside(video));
        for(auto* control:video->findChildren<QWidget*>()){
            if(qobject_cast<QSlider*>(control) || (qobject_cast<QPushButton*>(control) && control->isVisible())){
                const int x=control->mapTo(video,QPoint()).x();
                QVERIFY(x>=0 && x+control->width()<=video->width());
                QVERIFY(control->width()>0);
            }
        }
        qInfo()<<"narrow video / viewport"<<video->size()<<guest.messages->viewport()->size();
        QVERIFY(snap(&guest,"51-video-narrow"));
        for(auto* button:video->findChildren<QPushButton*>()){
            if(button->text()!="▶")continue;
            QTest::mouseClick(button,Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(video->findChild<QMediaPlayer*>() && video->findChild<QMediaPlayer*>()->position()>120,6000);
            QTest::mouseClick(button,Qt::LeftButton);QTRY_VERIFY(!video->findChild<QMediaPlayer*>());
        }
        guest.downloadDirectory=downloads.path();
        for(auto* button:video->findChildren<QPushButton*>()){
            if(button->accessibleName()=="Скачать видео")QTest::mouseClick(button,Qt::LeftButton);
        }
        QTRY_VERIFY(QFileInfo::exists(downloads.filePath("clip.mp4")));
        auto verifyDownload=[&](const QString& name){
            QFile original(fixtures.filePath(name)),saved(downloads.filePath(name));
            QVERIFY(original.open(QIODevice::ReadOnly));QVERIFY(saved.open(QIODevice::ReadOnly));
            QCOMPARE(saved.readAll(),original.readAll());
        };
        verifyDownload("clip.mp4");
        auto image=[&](const QString& name)->QPushButton*{
            for(auto* card:guest.messages->findChildren<QPushButton*>("attachmentImage"))
                if(card->accessibleName().endsWith(name))return card;
            return nullptr;
        };
        auto visibleBottom=[&](QWidget* card){
            if(!card)return false;
            auto* viewport=guest.messages->viewport();
            const auto bottom=card->mapToGlobal(QPoint(0,card->height())).y()-viewport->mapToGlobal(QPoint()).y();
            return bottom<=viewport->height();
        };
        for(const auto& name:QStringList{"static.webp","animation.webp","static.avif","last-photo.png"}){
            guest.messages->scrollToBottom();
            submit(name);
            QTRY_VERIFY_WITH_TIMEOUT(image(name) && image(name)->isVisible() && image(name)->property("posterReady").toBool(),12000);
            QVERIFY(inside(image(name)));
            if(!visibleBottom(image(name))){
                auto* item=guest.messages->item(guest.messages->count()-1);
                const auto* latest=guest.messages->itemWidget(item);
                qInfo()<<name<<image(name)->geometry()<<latest->geometry()<<item->sizeHint()
                    <<guest.messages->visualItemRect(item)<<guest.messages->viewport()->size()
                    <<guest.messages->verticalScrollBar()->value()<<guest.messages->verticalScrollBar()->maximum();
            }
            QTRY_VERIFY(visibleBottom(image(name)));
            QCOMPARE(guest.messages->verticalScrollBar()->value(),guest.messages->verticalScrollBar()->maximum());
            if(name=="static.webp")QVERIFY(snap(&guest,"52-webp-static"));
            if(name=="static.avif")QVERIFY(snap(&guest,"54-avif"));
        }
        qInfo()<<"last image and scroll"<<image("last-photo.png")->geometry()<<guest.messages->verticalScrollBar()->value();
        QVERIFY(snap(&guest,"53-last-photo"));
        auto* animated=image("animation.webp");QVERIFY(animated);
        QTest::mouseClick(animated,Qt::LeftButton);
        QTRY_VERIFY(guest.attachmentViewer);
        QLabel* frames=nullptr;
        for(auto* candidate:guest.attachmentViewer->findChildren<QLabel*>())
            if(!candidate->pixmap().isNull()){frames=candidate;break;}
        QVERIFY(frames);
        const auto first=frames->pixmap().toImage();
        QTRY_VERIFY_WITH_TIMEOUT(frames->pixmap().toImage()!=first,3000);
        QVERIFY(snap(guest.attachmentViewer,"52-webp-animation"));
        QTest::keyClick(guest.attachmentViewer,Qt::Key_Escape);QTRY_VERIFY(!guest.attachmentViewer);
        auto* avif=image("static.avif");QVERIFY(avif);
        QTest::mouseClick(avif,Qt::LeftButton);
        QTRY_VERIFY(guest.attachmentViewer);
        auto avifFull=[&]{
            for(auto* label:guest.attachmentViewer->findChildren<QLabel*>())
                if(label->pixmap().width()>480)return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(avifFull(),8000);
        QVERIFY(snap(guest.attachmentViewer,"54-avif-open"));
        QTest::keyClick(guest.attachmentViewer,Qt::Key_Escape);QTRY_VERIFY(!guest.attachmentViewer);
        const auto before=guest.lastMessages.size();
        guest.leaveCall();QTRY_VERIFY(!guest.inCall);
        QTRY_COMPARE(guest.lastMessages.size(),before);
        guest.resize(2048,900);
        QTRY_VERIFY(guest.messages->viewport()->width()>510);
        video=guest.messages->findChild<QWidget*>("videoAttachment");QVERIFY(video);
        guest.messages->scrollToTop();
        QTRY_VERIFY(inside(video) && video->width()>220);
        qInfo()<<"wide video / viewport"<<video->size()<<guest.messages->viewport()->size();
        QVERIFY(snap(&guest,"51-video-wide"));
        guest.messages->scrollToBottom();
        auto* photo=image("last-photo.png");QVERIFY(photo && inside(photo));
        QTRY_VERIFY(visibleBottom(photo));
        auto* tool=photo->findChild<QPushButton*>("attachmentImageDownload");QVERIFY(tool);
        const auto hover=QPointF(photo->rect().center());
        QEnterEvent enterPhoto(hover,hover,photo->mapToGlobal(hover.toPoint()));
        QCoreApplication::sendEvent(photo,&enterPhoto);
        QVERIFY(tool->isVisible());
        QCOMPARE(tool->geometry().topRight()+QPoint(1,0),QPoint(photo->width()-8,8));
        const auto icon=tool->grab().toImage();
        QRect mark;
        for(int y=0;y<icon.height();++y)for(int x=0;x<icon.width();++x)
            if(icon.pixelColor(x,y).lightness()>130)mark|=QRect(x,y,1,1);
        QVERIFY(!mark.isEmpty());QVERIFY(qAbs(mark.center().x()-icon.rect().center().x())<=2);
        auto hoverRow=[&](QWidget* row){
            const auto point=QPointF(row->rect().center());
            QEnterEvent enterRow(point,point,row->mapToGlobal(point.toPoint()));
            QCoreApplication::sendEvent(row,&enterRow);
            return row->findChild<QWidget*>("messageActions");
        };
        auto* row=photo->parentWidget();
        const auto geometry=row->geometry();
        auto* actions=hoverRow(row);QVERIFY(actions && actions->isVisible());
        const auto wide=row->grab().toImage();
        const QPoint edge=row->mapFromGlobal(photo->mapToGlobal(QPoint(photo->width()+12,photo->height()/2)));
        const auto scale=wide.devicePixelRatio();
        QCOMPARE(wide.pixelColor(edge*scale),wide.pixelColor(QPoint(row->width()-18,edge.y())*scale));
        QCOMPARE(row->geometry(),geometry);
        const auto photoBounds=QRect(photo->mapTo(row,QPoint()),photo->size());
        QCOMPARE(actions->geometry().left()-photoBounds.right()-1,8);
        QCOMPARE(actions->geometry().bottom(),photoBounds.bottom());
        qInfo()<<"wide photo / actions / width"<<photoBounds<<actions->geometry()<<guest.width();
        QVERIFY(snap(&guest,"54-wide-hover"));
        const bool oldDialogMode=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        auto restoreDialog=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,oldDialogMode);});
        QTimer::singleShot(100,&guest,[&]{
            for(auto* widget:QApplication::topLevelWidgets())if(auto* dialog=qobject_cast<QFileDialog*>(widget)){
                dialog->selectFile(downloads.filePath("last-photo.png"));
                static_cast<QDialog*>(dialog)->accept();
            }
        });
        QTest::mouseClick(tool,Qt::LeftButton);
        QTRY_VERIFY(QFileInfo::exists(downloads.filePath("last-photo.png")));
        verifyDownload("last-photo.png");
        auto actionWith=[&](QWidget* bar,const QString& name)->QPushButton*{
            for(auto* button:bar->findChildren<QPushButton*>())if(button->accessibleName()==name)return button;
            return nullptr;
        };
        auto* reply=actionWith(actions,"Ответить на сообщение");QVERIFY(reply);
        QTest::mouseMove(actions,actions->rect().center());
        QVERIFY(reply->isVisible());QTest::mouseClick(reply,Qt::LeftButton);
        QTRY_VERIFY(guest.replyBanner->isVisible());
        guest.compose->setPlainText("Short reply");
        guest.sendButton->click();
        QTRY_COMPARE(guest.lastMessages.last().toObject()["text"].toString(),QString("Short reply"));
        auto lastRow=[&]{return guest.messages->itemWidget(guest.messages->item(guest.messages->count()-1));};
        row=lastRow();QVERIFY(row);
        auto* body=dynamic_cast<MessageBody*>(row->findChild<QTextBrowser*>("messageBody"));QVERIFY(body && body->inlineEnd()>0);
        actions=hoverRow(row);QVERIFY(actions && actions->isVisible());
        QCOMPARE(actions->x()-body->x()-body->inlineEnd(),8);
        qInfo()<<"wide text / actions"<<body->inlineEnd()<<actions->geometry();
        QVERIFY(snap(&guest,"55-short-wide"));
        auto* edit=actionWith(actions,"Редактировать сообщение");QVERIFY(edit);QTest::mouseClick(edit,Qt::LeftButton);
        QTRY_VERIFY(guest.messages->findChild<QPlainTextEdit*>("editMessageText"));
        auto* editor=guest.messages->findChild<QPlainTextEdit*>("editMessageText");
        const auto longText=QString("Long wrapped message ").repeated(18).trimmed();
        editor->setPlainText(longText);QTest::keyClick(editor,Qt::Key_Return,Qt::ControlModifier);
        QTRY_COMPARE(guest.lastMessages.last().toObject()["text"].toString(),longText);
        guest.resize(1152,780);guest.join();QTRY_VERIFY_WITH_TIMEOUT(guest.inCall,12000);
        guest.messages->scrollToBottom();
        row=lastRow();QVERIFY(row);body=dynamic_cast<MessageBody*>(row->findChild<QTextBrowser*>("messageBody"));QVERIFY(body);
        QTRY_VERIFY(body->inlineEnd()<0);
        actions=hoverRow(row);QVERIFY(actions && actions->isVisible());
        QVERIFY(actions->geometry().top()>body->geometry().bottom());
        QVERIFY(guest.messages->viewport()->rect().contains(actions->mapTo(guest.messages->viewport(),actions->rect().bottomRight())));
        QVERIFY(snap(&guest,"55-long-narrow"));
        guest.activateWindow();
        auto* keyboardReply=actionWith(actions,"Ответить на сообщение");QVERIFY(keyboardReply);
        keyboardReply->setAttribute(Qt::WA_KeyboardFocusChange);
        keyboardReply->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(keyboardReply->hasFocus());
        QEvent leaveRow(QEvent::Leave);QCoreApplication::sendEvent(row,&leaveRow);
        QVERIFY(actions->isVisible());
        QTest::keyClick(keyboardReply,Qt::Key_Space);
        QTRY_VERIFY(guest.replyBanner->isVisible());
        guest.leaveCall();
        owner.leaveCall();QTRY_VERIFY(!owner.inCall);
    }
    void authRestoration(){
        QTemporaryDir dir;QTcpServer server;QVERIFY(server.listen(QHostAddress::LocalHost));
        const QString origin=QString("http://127.0.0.1:%1").arg(server.serverPort());
        const QString second=QString("http://localhost:%1").arg(server.serverPort());
        const auto key=QString::fromLatin1(DesktopProfile::randomKey());
        const QJsonObject me{{"id","member"},{"name","Returner"},{"role","member"}};
        const QJsonObject saved{{"url",origin},{"profileKey",key},{"name","Fixture"},{"displayName","Returner"},{"role","member"}};
        const QJsonObject profile{{"format","nimbo-profile"},{"version",1},{"name","Returner"},{"avatar",""},{"servers",QJsonArray{saved}}};
        int status=200,requests=0;bool revokedSecond=false;
        connect(&server,&QTcpServer::newConnection,&server,[&]{
            while(auto* socket=server.nextPendingConnection()){
                connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
                connect(socket,&QTcpSocket::readyRead,socket,[&,socket]{
                    const auto bytes=socket->peek(socket->bytesAvailable());if(!bytes.contains("\r\n\r\n")||socket->property("handled").toBool())return;
                    socket->setProperty("handled",true);socket->readAll();
                    const auto path=bytes.split(' ').value(1);
                    const bool rejected=revokedSecond && bytes.toLower().contains("\r\nhost: localhost:");
                    int result=200,delay=0;QJsonObject body;
                    if(path=="/api/profile-session"){
                        ++requests;result=rejected?401:status;delay=380;
                        if(result==200)body={{"member",me},{"session","fixture-session"},{"profileKey",key}};
                        else body={{"error","Fixture unavailable"}};
                    }else if(path.startsWith("/api/workspace")){
                        if(rejected){result=401;delay=120;}
                        body={{"selfId","member"},{"members",QJsonArray{me}},{"name","Fixture"},{"channels",QJsonArray{QJsonObject{{"kind","text"},{"name","Room"},{"id","text"}}}}};
                    }
                    const auto json=QJsonDocument(body).toJson(QJsonDocument::Compact);
                    QTimer::singleShot(delay,socket,[socket,result,json]{
                        socket->write("HTTP/1.1 "+QByteArray::number(result)+" Fixture\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(json.size())+"\r\n\r\n"+json);
                        socket->disconnectFromHost();
                    });
                });
            }
        });
        QString id;
        {DesktopWindow seed(dir.path(),true);seed.profile=profile;seed.saveLocal();id=seed.localId;}
        QSettings prefs(dir.path()+"/desktop.ini",QSettings::IniFormat);
        // A previous Windows version saved the address only. It belongs to this profile.
        prefs.setValue("lastServer",origin);prefs.remove("resumeProfile");prefs.sync();
        DesktopWindow win(dir.path(),true);win.setAttribute(Qt::WA_DontShowOnScreen);win.show();
        QCOMPARE(win.pages->currentWidget(),win.authRestorePage);QVERIFY(!win.loginButton->isVisible());
        int loginTransitions=0;connect(win.pages,&QStackedWidget::currentChanged,&win,[&](int index){if(index==0)++loginTransitions;});
        QTRY_VERIFY(requests>0);QTest::qWait(120);QVERIFY(win.authRestorePage && !win.loginButton->isVisible());
        QTRY_COMPARE(win.selfId,QString("member"));QCOMPARE(loginTransitions,0);QCOMPARE(win.api.server,QUrl(origin));QVERIFY(!win.authRestorePage);
        status=503;win.showLogin();loginTransitions=0;
        win.startAuthRestore(saved,{{"view","general"},{"channel","text"}});
        QTRY_VERIFY(win.authRestoreTimer && win.authRestoreTimer->isActive());
        QVERIFY(win.authRestoreStatus->text().contains(UiText::ServerTemporarilyUnavailable()));
        QCOMPARE(win.authRestoreTimer->interval(),1000);
        const int failedOnce=requests;
        QTRY_VERIFY(requests==failedOnce+1 && win.authRestoreTimer->isActive());
        QCOMPARE(win.authRestoreTimer->interval(),2000);
        QCOMPARE(loginTransitions,0);QVERIFY(!win.loginButton->isVisible());
        status=200;QTRY_COMPARE(win.selfId,QString("member"));QCOMPARE(loginTransitions,0);
        QCOMPARE(win.view,QString("general"));QCOMPARE(win.selected,QString("text"));QVERIFY(!win.authRestoreTimer);
        status=401;win.showLogin();loginTransitions=0;win.password->setText(origin+"/#/server");win.loginButton->click();
        QTest::qWait(100);QVERIFY(!win.loginButton->isVisible());QTRY_VERIFY(win.loginButton->isVisible());
        QCOMPARE(loginTransitions,1);QCOMPARE(win.address->text(),origin);QCOMPARE(win.profile["servers"].toArray().first().toObject()["profileKey"].toString(),key);
        status=503;win.password->setText(origin);win.loginButton->click();
        QTRY_VERIFY(win.authRestoreTimer && win.authRestoreTimer->isActive());
        auto* back=win.authRestorePage->findChild<QPushButton*>("authRestoreProfile");QVERIFY(back);back->click();
        QVERIFY(!win.authRestoreTimer);status=200;
        // Opening the profile can prefetch its saved server once.
        QTest::qWait(500);const int afterOpeningProfile=requests;
        QTest::qWait(1300);QCOMPARE(requests,afterOpeningProfile);
        QCOMPARE(win.pages->currentWidget(),win.localHome);QVERIFY(win.api.token.isEmpty());
        {DesktopWindow signedOut(dir.path(),true);QCOMPARE(signedOut.pages->currentWidget(),signedOut.localHome);}
        auto secondEntry=saved;secondEntry["url"]=second;
        win.profile["servers"]=QJsonArray{saved,secondEntry};win.saveLocal();
        win.switchServer(saved);QTRY_COMPARE(win.api.server,QUrl(origin));
        QTRY_VERIFY(win.preparedServers.value(QUrl(second)).received.isValid());
        revokedSecond=true;win.switchServer(secondEntry);QCOMPARE(win.api.server,QUrl(origin));
        QTest::qWait(100);QCOMPARE(win.api.server,QUrl(origin));QVERIFY(!win.loginButton->isVisible());
        QTRY_COMPARE(win.view,QString("profile"));QCOMPARE(win.api.server,QUrl(origin));
        auto* deniedAddress=win.detailPage->findChild<QLineEdit*>("addServerAddress");QVERIFY(deniedAddress && deniedAddress->isVisible());
        QCOMPARE(deniedAddress->text(),second);QCOMPARE(win.selfId,QString("member"));
        prefs.setValue("lastServer","http://localhost:7777");prefs.remove("resumeProfile");prefs.sync();
        {DesktopWindow foreign(dir.path(),true);QCOMPARE(foreign.pages->currentWidget(),foreign.localHome);QVERIFY(foreign.api.token.isEmpty());}
    }
    void serverLinks(){
        const QString host="https://chat.example:8443",code="AbCdEf0123456789_-abcd";
        const auto url=QUrl(host);
        QCOMPARE(ServerLinks::invitation(url,code),host+"/#/invite/"+code);
        const QString shortCode="Ab7kQ2mX9pR4-_T6",shortLink=host+"/"+shortCode;
        QCOMPARE(ServerLinks::invitation(url,shortCode,true),shortLink);
        QCOMPARE(ServerLinks::invitation(url,shortCode),host+"/#/invite/"+shortCode);
        QCOMPARE(ServerLinks::invitation(url,code,true),host+"/#/invite/"+code);
        for(const auto& raw:{shortLink,QStringLiteral("Вход: ")+shortLink,host+"/#/invite/"+shortCode}){
            const auto link=ServerLinks::read(raw);QVERIFY(link);QCOMPARE(link->origin,url);QCOMPARE(link->code,shortCode);
        }
        for(const auto& raw:{shortLink+"?ref=x",shortLink+"#x",shortLink+"/",host+"/other/"+shortCode,
                             host+"/Ab7kQ2mX9pR4-_T%36",QString("http://chat.example/")+shortCode,
                             QString("https://user@chat.example:8443/")+shortCode})
            QVERIFY(!ServerLinks::readEntry(raw));
        const auto legacy=QStringLiteral("Приглашение в Nimbo\nСсылка для входа: ")+host+"/#/i/"+code+"%2F%2B\nАдрес сервера: "+host;
        const auto parsed=ServerLinks::read(legacy);QVERIFY(parsed);QCOMPARE(parsed->origin,url);QCOMPARE(parsed->code,code+"/+");
        QCOMPARE(ServerLinks::returnLink(url),host);
        const auto returning=ServerLinks::readEntry(ServerLinks::returnLink(url));QVERIFY(returning);QVERIFY(returning->code.isEmpty());QCOMPARE(returning->origin,url);
        const auto oldReturn=ServerLinks::readEntry(host+"/#/server");QVERIFY(oldReturn);QVERIFY(oldReturn->code.isEmpty());QCOMPARE(oldReturn->origin,url);
        for(const auto& raw:QStringList{host+"/#/connect/"+code,host+"/#/invite/%GG",host+"/#/invite/short",host+"/private/#/invite/"+code,
                 "https://user@chat.example/#/invite/"+code,"http://chat.example/#/invite/"+code,host+"/#/invite/"+code+"%0A",host+"/#/invite/"+code+"%FF"})
            QVERIFY(!ServerLinks::read(raw).has_value());
        QTemporaryDir dir;DesktopWindow win(dir.path(),true);win.resize(1300,920);
        win.setAttribute(Qt::WA_DontShowOnScreen);win.show();
        win.nickname->setText("QA");win.password->setText(legacy);QCOMPARE(win.password->text(),code+"/+");QCOMPARE(win.address->text(),host);
        win.password->setText(shortLink);QCOMPARE(win.password->text(),shortCode);QCOMPARE(win.address->text(),host);
        win.password->setText(ServerLinks::returnLink(url));QVERIFY(win.password->text().isEmpty());
        win.loginButton->click();QVERIFY(win.api.token.isEmpty());QVERIFY(win.api.server.isEmpty());QVERIFY(win.profile["servers"].toArray().isEmpty());
        win.api.server=url;win.pages->setCurrentIndex(1);win.view="room";win.setMemberPanel(true,false);QCoreApplication::processEvents();
        auto* button=win.memberPanel->findChild<QPushButton*>("copyServerLink");QVERIFY(button && button->isVisible());
        QCOMPARE(button->width(),button->parentWidget()->width()-16);QCOMPARE(button->height(),36);button->clearFocus();
        const auto file=qEnvironmentVariable("NIMBO_QA_MEMBER_FOOTER");
        if(!file.isEmpty()){
            QWidget* footer=button->parentWidget();QCOMPARE(footer->height(),52);
            const auto region=QRect(footer->mapTo(&win,QPoint()),footer->size());QVERIFY(win.grab(region).save(file));
        }
        if(QGuiApplication::platformName()=="offscreen"){
            button->setFocus();QTest::keyClick(button,Qt::Key_Space);
            QCOMPARE(QApplication::clipboard()->text(),host);QCOMPARE(button->text(),QString(UiText::Copied()));
            QTRY_COMPARE_WITH_TIMEOUT(button->text(),QString(UiText::ServerLink()),3000);
        }
        win.setMemberPanel(false,false);QVERIFY(!button->isVisible());win.close();
    }
    void serverLinksLive(){
        const QUrl first(qEnvironmentVariable("NIMBO_NATIVE_TEST_URL")),second(qEnvironmentVariable("NIMBO_NATIVE_TEST_URL2"));
        if(first.host()!="127.0.0.1" || second.host()!="127.0.0.1")QSKIP("Two disposable localhost servers required");
        QTemporaryDir ownerDir,guestDir,otherDir;
        DesktopWindow owner(ownerDir.path(),true),guest(guestDir.path(),true),other(otherDir.path(),true);
        for(auto* w:{&owner,&guest,&other}){w->setAttribute(Qt::WA_DontShowOnScreen);w->show();}
        owner.nickname->setText("Link owner");owner.password->setText(ServerLinks::invitation(first,qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE")));owner.loginButton->click();
        QTRY_VERIFY(!owner.selfId.isEmpty());const auto ownerId=owner.selfId;
        invitations(owner);
        bool ready=false;QString invite;bool shortRoute=false;
        owner.api.request("POST","/api/invitations",{{"singleUse",true},{"seconds",0}},[&](QJsonObject data,QString){invite=data["code"].toString();shortRoute=data["shortLink"].toBool();ready=true;});
        QTRY_VERIFY(ready);QVERIFY(shortRoute?ServerLinks::shortCode(invite):invite.size()>=16);
        if(qEnvironmentVariableIsSet("NIMBO_QA_EXPECT_SHORT_INVITES"))QVERIFY(shortRoute);
        const auto link=ServerLinks::invitation(first,invite,shortRoute);
        if(shortRoute){
            QNetworkAccessManager browser;
            QNetworkRequest request{QUrl(link)};
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
            auto* reply=browser.get(request);
            QTRY_VERIFY(reply->isFinished());
            QCOMPARE(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(),303);
            QCOMPARE(reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl().toString(),QString("/#/invite/")+invite);
            QCOMPARE(reply->rawHeader("Cache-Control"),QByteArray("no-store"));
            // Loading the browser entry route did not spend the invite; the next GUI guest must still join.
            qInfo()<<"Short invitation route: 96-bit format, browser redirect and no-store verified";
        }
        owner.showLogin();owner.password->setText(link);owner.loginButton->click();QTRY_COMPARE(owner.selfId,ownerId);
        guest.nickname->setText("Link guest");guest.password->setText(link);guest.loginButton->click();QTRY_VERIFY(!guest.selfId.isEmpty());const auto guestId=guest.selfId;
        other.nickname->setText("Link stranger");other.password->setText(link);other.loginButton->click();
        QTRY_VERIFY(other.pages->currentWidget()->isEnabled());QVERIFY(other.api.token.isEmpty());QVERIFY(other.profile["servers"].toArray().isEmpty());
        ready=false;QJsonObject revoked;
        owner.api.request("POST","/api/invitations",{{"singleUse",false},{"seconds",600}},[&](QJsonObject data,QString){revoked=data;ready=true;});
        QTRY_VERIFY(ready);QVERIFY(!revoked["id"].toString().isEmpty());
        ready=false;QString revokeError;
        owner.api.request("DELETE","/api/invitations/"+revoked["id"].toString(),{},[&](QJsonObject,QString err){revokeError=err;ready=true;});
        QTRY_VERIFY(ready);QVERIFY(revokeError.isEmpty());
        other.password->setText(ServerLinks::invitation(first,revoked["code"].toString(),revoked["shortLink"].toBool()));other.loginButton->click();
        QTRY_VERIFY(other.pages->currentWidget()->isEnabled());QVERIFY(other.api.token.isEmpty());
        guest.showLogin();guest.password->setText(ServerLinks::returnLink(first));guest.loginButton->click();QTRY_COMPARE(guest.selfId,guestId);
        guest.openView("profile");
        auto* addr=guest.detailPage->findChild<QLineEdit*>("addServerAddress");
        auto* code=guest.detailPage->findChild<QLineEdit*>("addServerCode");
        auto* add=guest.detailPage->findChild<QPushButton*>("submitServerLink");QVERIFY(addr && code && add);
        UiText::setLanguage("en");addr->setText(first.toString());QCOMPARE(add->text(),QString("Open server"));QVERIFY(code->parentWidget()->isHidden());
        addr->setText(second.toString());QCOMPARE(add->text(),QString("Add"));QVERIFY(!code->parentWidget()->isHidden());
        UiText::setLanguage("ru");addr->setText(first.toString()+"/#/server");QCOMPARE(add->text(),QStringLiteral("Открыть сервер"));
        addr->setText(ServerLinks::returnLink(second));QCOMPARE(add->text(),QStringLiteral("Добавить"));add->click();
        QCOMPARE(guest.profile["servers"].toArray().size(),1);QVERIFY(code->text().isEmpty());
        const QString sample="Ab7kQ2mX9pR4-_T6";
        addr->setText(ServerLinks::invitation(second,sample,true));QCOMPARE(addr->text(),second.toString());QVERIFY(code->text()==sample);
        code->clear();code->setText(ServerLinks::invitation(second,sample,true));QCOMPARE(addr->text(),second.toString());QVERIFY(code->text()==sample);
        const auto ownerCode=qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE2");
        other.password->setText(ServerLinks::invitation(second,ownerCode));other.loginButton->click();QTRY_VERIFY(!other.selfId.isEmpty());
        ready=false;QJsonObject secondInvite;
        other.api.request("POST","/api/invitations",{{"singleUse",true},{"seconds",0}},[&](QJsonObject data,QString){secondInvite=data;ready=true;});
        QTRY_VERIFY(ready);QVERIFY(!secondInvite["code"].toString().isEmpty());
        if(qEnvironmentVariableIsSet("NIMBO_QA_EXPECT_SHORT_INVITES"))QVERIFY(secondInvite["shortLink"].toBool());
        code->setText(QStringLiteral("Ссылка для входа: ")+ServerLinks::invitation(second,secondInvite["code"].toString(),secondInvite["shortLink"].toBool())+"\nАдрес сервера: "+second.toString());
        QCOMPARE(addr->text(),second.toString());QVERIFY(code->text()==secondInvite["code"].toString());add->click();
        QTRY_COMPARE(guest.profile["servers"].toArray().size(),2);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        addr=guest.detailPage->findChild<QLineEdit*>("addServerAddress");add=guest.detailPage->findChild<QPushButton*>("submitServerLink");QVERIFY(addr && add);
        addr->setText(ServerLinks::returnLink(second));add->click();QTRY_COMPARE(guest.api.server,second);
        QCOMPARE(guest.profile["servers"].toArray().size(),2);QVERIFY(!guest.api.token.isEmpty());
        guest.showLogin();guest.password->setText(first.toString());guest.loginButton->click();QTRY_COMPARE(guest.selfId,guestId);
        QCOMPARE(guest.api.server,first);QCOMPARE(guest.profile["servers"].toArray().size(),2);
        guest.showLogin();guest.password->setText(second.toString()+"/#/server");guest.loginButton->click();
        QTRY_COMPARE(guest.api.server,second);QTRY_VERIFY(!guest.selfId.isEmpty());QCOMPARE(guest.profile["servers"].toArray().size(),2);
    }
    void installedShortcutMigration(){
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir base(root.path());
        for(const auto name:{"Nimbo","Nimbo Desktop Preview","menu","desktop","other"}) QVERIFY(base.mkdir(name));
        const QDir menu(base.filePath("menu")), desk(base.filePath("desktop"));
        const QString exe=base.filePath("Nimbo/Nimbo.exe");
        const QString old=base.filePath("Nimbo Desktop Preview/NimboDesktop.exe");
        const QString other=base.filePath("other/Nimbo.exe");
        for(const auto &path:{exe,old,other}) {QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly));}
        const QString canonical=menu.filePath("Nimbo.lnk");
        const QString legacy=menu.filePath("Nimbo Desktop.lnk");
        const QString personal=desk.filePath("Nimbo Desktop.lnk");
        const QString unrelated=desk.filePath("Nimbo Desktop Preview.lnk");
        for(const auto &path:{legacy,personal}) QVERIFY(QFile::link(old,path));
        QVERIFY(QFile::link(other,unrelated));
        QVERIFY(QFile::remove(old));
        QVERIFY(repairInstalledShortcuts(exe,menu,desk));
        QCOMPARE(QFileInfo(canonical).symLinkTarget(),exe);
        QCOMPARE(QFileInfo(personal).symLinkTarget(),exe);
        QCOMPARE(QFileInfo(unrelated).symLinkTarget(),other);
        QVERIFY(!QFileInfo::exists(old));
        QVERIFY(!QFileInfo::exists(legacy));
        QVERIFY(!QFileInfo::exists(desk.filePath("Nimbo.lnk")));
        QVERIFY(QFile::remove(canonical));
        QVERIFY(QFile::link(base.filePath("Nimbo/NimboDesktop.exe"),canonical));
        QVERIFY(repairInstalledShortcuts(exe,menu,desk));
        QCOMPARE(QFileInfo(canonical).symLinkTarget(),exe);
        QVERIFY(repairInstalledShortcuts(exe,menu,desk));
    }
    void voiceMemberMenuLayout(){
        QTemporaryDir store;DesktopWindow w(store.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1100,760);w.show();
        w.selfId="owner";w.self={{"id",w.selfId},{"role","owner"}};
        const QJsonObject person={{"id","guest"},{"role","member"},{"name","Ника"}};
        w.workspace["members"]=QJsonArray{w.self,person};
        w.workspace["presence"]=QJsonObject{{"lounge",QJsonObject{{"people",QJsonArray{QJsonObject{{"identity","guest.one"}}}}}}};
        w.memberMenu("guest",w.mapToGlobal(QPoint(20,50)));
        auto* menu=w.findChild<QFrame*>("participantMenu");QVERIFY(menu);QCOMPARE(menu->width(),252);
        QVERIFY(!menu->isWindow());QCOMPARE(menu->window(),&w);
        for(QString action:{UiText::MuteMicrophone(),UiText::TurnOffCamera(),UiText::StopScreenSharing2(),UiText::DisconnectFromVoice()}){
            QPushButton* found=nullptr;
            for(auto* b:menu->findChildren<QPushButton*>())if(b->accessibleName()==action)found=b;
            QVERIFY(found);QVERIFY(found->height()>=36);
            const auto icons=found->findChildren<QLabel*>();QCOMPARE(icons.size(),2);
            QVERIFY(!icons.front()->pixmap().isNull());QCOMPARE(icons.front()->pixmap().deviceIndependentSize().width(),16.);
        }
        const auto shot=qEnvironmentVariable("NIMBO_MOVE_MENU_SHOT");
        const auto picture=menu->grab();
        QCOMPARE(picture.toImage().pixelColor(picture.width()/2,6),QColor("#252525"));
        if(!shot.isEmpty())QVERIFY(picture.save(shot));
        menu->close();
    }
    void voiceMoveCaptureCycles(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1")QSKIP("Requires isolated media server");
        QTemporaryDir store;DesktopWindow w(store.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.show();w.address->setText(url);w.nickname->setText("Capture");
        w.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));w.loginButton->click();
        QTRY_VERIFY(!w.rooms.isEmpty());
        for(int i=0;i<w.channels->count();++i)if(w.channels->item(i)->data(Qt::UserRole).toJsonObject()["id"]=="lounge"){w.channels->setCurrentRow(i);break;}
        w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,12000);
        auto sample=[&](QString mode,int cycle,QString stage){
            PROCESS_MEMORY_COUNTERS_EX2 memory{};memory.cb=sizeof(memory);
            QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)));
            qInfo()<<mode<<cycle<<stage<<"privateWS"<<qulonglong(memory.PrivateWorkingSetSize)<<"queues"<<w.media->activeEncoderQueues();
        };
        const bool physical=qEnvironmentVariableIsSet("NIMBO_QA_PHYSICAL_VIDEO_CYCLES");
        const int cameraOn=physical ? 2 : 1;
        const int screenOn=physical ? 3 : 1;
        int cameraFrames=0,screenFrames=0;
        QObject frameObserver;
        connect(w.media.get(),&VoiceEvents::participantFrame,&frameObserver,[&](const QString& member,bool screen,const QImage& frame){
            if(member.isEmpty() && !frame.isNull()){
                if(screen)++screenFrames;else ++cameraFrames;
            }
        });
        for(QString mode:{"control","camera","screen","both"}){
            bool camera=mode=="camera" || mode=="both",screen=mode=="screen" || mode=="both";
            for(int i=1;i<=5;++i){
                const int priorCamera=cameraFrames,priorScreen=screenFrames;
                if(camera)w.media->changeVideo(false,cameraOn,{}, {},{});
                if(screen)w.media->changeVideo(true,screenOn,{}, {},{});
                QTRY_VERIFY(w.cameraMode==(camera?cameraOn:0) && w.screenMode==(screen?screenOn:0));
                if(physical){
                    QTRY_VERIFY_WITH_TIMEOUT(!camera || cameraFrames>priorCamera,12000);
                    QTRY_VERIFY_WITH_TIMEOUT(!screen || screenFrames>priorScreen,12000);
                }
                QTest::qWait(600);QCOMPARE(w.media->activeEncoderQueues(),int(camera)+int(screen));sample(mode,i,"on");
                if(camera)w.media->changeVideo(false,0,{}, {},{});
                if(screen)w.media->changeVideo(true,0,{}, {},{});
                QTRY_VERIFY(!w.cameraMode && !w.screenMode);
                QTest::qWait(600);QCOMPARE(w.media->activeEncoderQueues(),0);sample(mode,i,"off");
            }
        }
        if(physical){
            QTest::qWait(30000);
            sample("voice",0,"rest");
        }
        w.leaveCall();QTRY_VERIFY(!w.inCall);
        if(physical){
            QTest::qWait(1000);
            PROCESS_MEMORY_COUNTERS_EX2 memory{};memory.cb=sizeof(memory);
            QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)));
            qInfo()<<"left privateWS"<<qulonglong(memory.PrivateWorkingSetSize);
        }
    }
    void recoverStalledVoiceOutput(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1" || !qEnvironmentVariableIsSet("NIMBO_QA_SILENT_OUTPUT"))QSKIP("Silent isolated audio fixture required");
        QTemporaryDir store;
        QSettings(store.filePath("desktop.ini"),QSettings::IniFormat).setValue("output",QByteArray("disconnected-test-headset"));
        DesktopWindow w(store.path(),false);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.show();w.address->setText(url);w.nickname->setText("Audio");
        w.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));w.loginButton->click();QTRY_VERIFY(!w.rooms.isEmpty());
        for(int i=0;i<w.channels->count();++i)if(w.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice"){w.channels->setCurrentRow(i);break;}
        w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,12000);
        const auto identity=w.callIdentity;auto* worker=w.media->workerContext();
        bool ready=false,replaced=false;QPointer<QAudioSink> original;
        auto probe=[&](bool suspend){
            QMetaObject::invokeMethod(worker,[&]{
                auto* sink=worker->findChild<QAudioSink*>();
                ready=sink && sink->error()==QtAudio::NoError && sink->volume()==0.f;
                if(ready && suspend){original=sink;sink->suspend();}
                if(!suspend)replaced=ready && original.isNull();
            },Qt::BlockingQueuedConnection);
            return ready;
        };
        QTRY_VERIFY(probe(false));QVERIFY(probe(true));replaced=false;
        QTRY_VERIFY_WITH_TIMEOUT(probe(false) && replaced,8000);
        QCOMPARE(w.outputDevice,QByteArray("disconnected-test-headset"));QCOMPARE(w.callIdentity,identity);
        QVERIFY(w.inCall);w.leaveCall();QTRY_VERIFY(!w.inCall);
    }
    void windowShareIdentityLifetime(){
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires native Windows window identity");
        auto makeWindow=[] {
            return CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Nimbo share identity fixture",
                                   WS_POPUP|WS_VISIBLE,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        };
        HWND selected=makeWindow();QVERIFY(selected);
        auto cleanup=qScopeGuard([&]{if(selected)DestroyWindow(selected);});
        const auto identity=WindowShareSource::identify(selected);
        QVERIFY(identity && identity->valid());
        QCOMPARE(identity->window(),selected);
        QCOMPARE(identity->processId(),GetCurrentProcessId());
        const auto second=makeWindow();QVERIFY(second);
        const auto cleanupSecond=qScopeGuard([&]{DestroyWindow(second);});
        const auto other=WindowShareSource::identify(second);QVERIFY(other && other->valid());
        QVERIFY(DestroyWindow(selected));selected=nullptr;
        QVERIFY(!identity->valid());QVERIFY(other->valid());
        selected=makeWindow();QVERIFY(selected);
        QVERIFY(!identity->valid());
        const auto replacement=WindowShareSource::identify(selected);QVERIFY(replacement && replacement->valid());
    }
    void microphoneRecoveryPolicyWithoutDevices(){
        MicrophoneRecovery recovery;
        const QByteArray original("fixture-primary"),different("fixture-different");
        QList<QByteArray> available{different},attempts;
        auto reopen=[&](const QByteArray& endpoint){
            attempts.append(endpoint);return available.contains(endpoint);
        };
        recovery.opened(original);
        for(int cycle=0;cycle<3;++cycle){
            available={different};attempts.clear();
            recovery.lost(true);QVERIFY(recovery.pending());
            QVERIFY(!recovery.retry(reopen));QVERIFY(!recovery.retry(reopen));
            QCOMPARE(attempts,QList<QByteArray>({original,original}));
            available.append(original);QVERIFY(recovery.retry(reopen));
            QCOMPARE(attempts.back(),original);QVERIFY(!recovery.pending());
            QVERIFY(!recovery.retry(reopen));QCOMPARE(attempts.size(),3);
        }
        recovery.lost(false);QVERIFY(!recovery.pending());QVERIFY(!recovery.retry(reopen));
        // Manual mute, moderator mute, and room move all cancel the same pending operation.
        for(int cancelled=0;cancelled<3;++cancelled){
            recovery.lost(true);QVERIFY(recovery.pending());
            recovery.cancel();attempts.clear();QVERIFY(!recovery.retry(reopen));QVERIFY(attempts.isEmpty());
        }
        recovery.lost(true);recovery.opened(different);QVERIFY(!recovery.pending());
        recovery.lost(true);attempts.clear();QVERIFY(recovery.retry(reopen));QCOMPARE(attempts.back(),different);
        recovery.lost(true);recovery.reset();QVERIFY(!recovery.pending());QVERIFY(recovery.endpoint().isEmpty());
        recovery.lost(true);QVERIFY(!recovery.retry(reopen));
    }
    void sameMicrophoneRecoversOnlyWhileEnabled(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        const auto endpoint=QMediaDevices::defaultAudioInput();
        if(QUrl(url).host()!="127.0.0.1" || endpoint.isNull() || !qEnvironmentVariableIsSet("NIMBO_QA_MIC_RECONNECT") ||
           !qEnvironmentVariableIsSet("NIMBO_QA_SILENT_OUTPUT"))QSKIP("Requires isolated voice server, a test microphone and silent output");
        QTemporaryDir hostDir,guestDir;
        DesktopWindow host(hostDir.path(),true),guest(guestDir.path(),false);
        auto login=[&](DesktopWindow& participant,const QString& code,const QString& name){
            participant.setAttribute(Qt::WA_DontShowOnScreen);participant.show();
            participant.address->setText(url);participant.nickname->setText(name);participant.password->setText(code);
            participant.loginButton->click();QTRY_VERIFY(!participant.rooms.isEmpty());
            for(int i=0;i<participant.channels->count();++i){
                if(participant.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice"){
                    participant.channels->setCurrentRow(i);break;
                }
            }
            participant.join();QTRY_VERIFY_WITH_TIMEOUT(participant.inCall,12000);
        };
        login(host,qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"),"Mic QA host");
        QString invitation;
        host.api.request("POST","/api/invitations",{{"seconds",600},{"singleUse",true}},[&](QJsonObject data,QString){invitation=data["code"].toString();});
        QTRY_VERIFY(!invitation.isEmpty());login(guest,invitation,"Mic QA guest");
        QVERIFY(!guest.muted);QVERIFY(guest.inputDevice.isEmpty());
        QSignalSpy sent(guest.media.get(),&VoiceEvents::statistics);
        const auto packets=[&]{return sent.isEmpty()?quint64(0):sent.last()[0].toULongLong();};
        QTRY_VERIFY_WITH_TIMEOUT(packets()>0,7000);
        QCOMPARE(guest.media->testOpenInputId(),endpoint.id());
        for(int cycle=0;cycle<3;++cycle){
            guest.media->setTestInputUnavailable(true);
            QTRY_VERIFY(guest.media->testInputRecoveryPending());QVERIFY(guest.media->testOpenInputId().isEmpty());
            QTest::qWait(750);const auto before=packets();QTest::qWait(750);QCOMPARE(packets(),before);
            QVERIFY(guest.inCall && !guest.muted);
            guest.media->setTestInputUnavailable(false);
            QTRY_COMPARE(guest.media->testOpenInputId(),endpoint.id());
            QTRY_VERIFY(packets()>before);QVERIFY(!guest.media->testInputRecoveryPending());
        }
        // Explicit mute while absent cancels recovery, including after the endpoint returns.
        guest.media->setTestInputUnavailable(true);QTRY_VERIFY(guest.media->testInputRecoveryPending());
        guest.toggleMute();QTRY_VERIFY(!guest.media->testInputRecoveryPending());
        guest.media->setTestInputUnavailable(false);QTest::qWait(1000);
        QVERIFY(guest.muted && guest.media->testOpenInputId().isEmpty());
        guest.toggleMute();QTRY_COMPARE(guest.media->testOpenInputId(),endpoint.id());
        // An input that was manually muted before the interruption stays closed.
        guest.toggleMute();guest.media->setTestInputUnavailable(true);
        QTRY_VERIFY(guest.media->testOpenInputId().isEmpty());QVERIFY(!guest.media->testInputRecoveryPending());
        guest.media->setTestInputUnavailable(false);QTest::qWait(1000);
        QVERIFY(guest.muted && guest.media->testOpenInputId().isEmpty());
        guest.toggleMute();QTRY_COMPARE(guest.media->testOpenInputId(),endpoint.id());
        // A failed manual device selection cannot fall back to another microphone.
        guest.media->setTestInputUnavailable(true);QTRY_VERIFY(guest.media->testInputRecoveryPending());
        QSignalSpy selected(guest.media.get(),&VoiceEvents::audioDeviceSelected);
        guest.media->selectAudioDevice(true,"missing-fixture-endpoint");
        QTRY_VERIFY(!selected.isEmpty());QVERIFY(!selected.last()[2].toString().isEmpty());
        QVERIFY(!guest.media->testInputRecoveryPending());guest.media->setTestInputUnavailable(false);QTest::qWait(1000);
        QVERIFY(guest.muted && guest.media->testOpenInputId().isEmpty());
        guest.toggleMute();QTRY_COMPARE(guest.media->testOpenInputId(),endpoint.id());
        // The unmodified server moderation endpoint can still mute a disconnected input.
        guest.media->setTestInputUnavailable(true);QTRY_VERIFY(guest.media->testInputRecoveryPending());
        bool moderated=false;QString moderationError;
        host.api.request("POST","/api/members/"+guest.selfId+"/moderate",{{"action","mute_mic"}},[&](QJsonObject,QString error){moderationError=error;moderated=true;});
        QTRY_VERIFY(moderated);QVERIFY2(moderationError.isEmpty(),qPrintable(moderationError));
        QTRY_VERIFY(guest.muted && !guest.media->testInputRecoveryPending());
        guest.media->setTestInputUnavailable(false);QTest::qWait(1000);QVERIFY(guest.media->testOpenInputId().isEmpty());
        guest.toggleMute();QTRY_COMPARE(guest.media->testOpenInputId(),endpoint.id());
        guest.media->setTestInputUnavailable(true);QTRY_VERIFY(guest.media->testInputRecoveryPending());
        guest.leaveCall();host.leaveCall();QTRY_VERIFY(!guest.inCall && !host.inCall);
    }
    void voiceOutputWarnings(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1" || !qEnvironmentVariableIsSet("NIMBO_QA_SILENT_OUTPUT"))QSKIP("Silent isolated audio fixture required");
        QVERIFY(!QMediaDevices::defaultAudioOutput().isNull());
        QTemporaryDir profile;
        DesktopWindow sender(profile.path(),true);
        sender.setAttribute(Qt::WA_DontShowOnScreen);sender.show();
        sender.address->setText(url);sender.nickname->setText("Audio QA");
        sender.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        sender.loginButton->click();QTRY_VERIFY(!sender.rooms.isEmpty());
        for(int i=0;i<sender.channels->count();++i){
            if(sender.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]!="voice")continue;
            sender.channels->setCurrentRow(i);break;
        }
        sender.join();QTRY_VERIFY_WITH_TIMEOUT(sender.inCall,12000);

        for(const auto scenario:{"default","stale-id","transient","persistent"}){
            QJsonObject ticket;
            QString error;
            bool done=false;
            sender.api.request("POST","/api/join",{{"room",sender.activeVoice},{"name","Audio QA"}},[&](QJsonObject data,QString issue){
                ticket=data;error=issue;done=true;
            });
            QTRY_VERIFY_WITH_TIMEOUT(done,4000);QVERIFY2(error.isEmpty(),qPrintable(error));
            const QLatin1StringView mode(scenario);
            MediaOptions options;
            options.url=ticket["url"].toString();options.token=ticket["token"].toString();
            options.inputId="fixture-no-microphone";options.noise=options.echo=options.agc=false;
            if(mode=="stale-id")options.outputId="disconnected-test-headset";
            MediaSession receiver;
            if(mode=="transient")receiver.setTestOutputFailures(1);
            if(mode=="persistent")receiver.setTestOutputFailures(-1);
            QSignalSpy state(&receiver,&VoiceEvents::connectedChanged);
            int outputWarnings=0;
            connect(&receiver,&VoiceEvents::audioWarning,this,[&](const QString& message){
                if(message.contains("WIN_AUDIO_OUTPUT_UNAVAILABLE"))++outputWarnings;
            });
            receiver.start(options);
            QTRY_VERIFY_WITH_TIMEOUT(!state.isEmpty() && state.last().first().toBool(),12000);
            QCOMPARE(outputWarnings,0);
            if(mode=="persistent"){
                QTRY_COMPARE_WITH_TIMEOUT(outputWarnings,1,4500);
                QTest::qWait(2500);QCOMPARE(outputWarnings,1);QCOMPARE(receiver.audibleTestBlocks(),quint64(0));
                QVERIFY(state.last().first().toBool());
                receiver.setTestOutputFailures(0);
            }
            QTRY_VERIFY_WITH_TIMEOUT(receiver.audibleTestBlocks()>=20,10000);
            QCOMPARE(outputWarnings,mode=="persistent"?1:0);
            qInfo()<<scenario<<"output warnings"<<outputWarnings<<"non-silent blocks written to muted Windows sink"<<receiver.audibleTestBlocks();
            receiver.stop();QTRY_VERIFY(!state.last().first().toBool());
        }
        sender.leaveCall();QTRY_VERIFY(!sender.inCall);
    }
    void roleColorRowBackground(){
        QTemporaryDir store;QVERIFY(store.isValid());DesktopWindow w(store.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.show();
        const QJsonObject owner{{"role","owner"}};
        const QJsonArray roles{QJsonObject{{"id","owner"},{"name","Owner"},{"color","#aaaaff"}},
                               QJsonObject{{"id","member"},{"name","Member"},{"color",""}},
                               QJsonObject{{"id","admin"},{"name","Admin"},{"color","#aaaaff"}}};
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        for(int i=0;i<roles.size();++i){
            const auto path=store.path()+"/colors.ini";
            for(int n=0;n<12;++n)RoleColors::remember(path,QColor::fromHsv(30*n,102,248).name());
            RoleColors::remember(path,"#f0c8ca");
            QCOMPARE(RoleColors::recent(path).size(),10);QCOMPARE(RoleColors::recent(path).first(),QString("#f0c8ca"));
            RoleEditor editor(w.api,{{"roles",roles}},owner,[](const QJsonObject&){},path);
            editor.setParent(&w);editor.setFixedWidth(635);editor.show();editor.adjustSize();
            auto* card=editor.findChildren<QWidget*>("roleCard").at(i);
            auto* edit=card->findChild<QPushButton*>();QVERIFY(edit);edit->click();
            QTest::qWait(180);editor.adjustSize();QApplication::processEvents();
            QLineEdit* field=nullptr;
            for(auto* line:editor.findChildren<QLineEdit*>())if(line->placeholderText()=="#RRGGBB")field=line;
            QVERIFY(field);auto* row=field->parentWidget();card=row->parentWidget();
            const auto shot=card->grab();
            if(!dir.isEmpty())QVERIFY(shot.save(dir+"/role-"+roles.at(i).toObject()["id"].toString()+".png"));
            const auto pixel=row->mapTo(card,QPoint(row->width()-5,row->height()/2));
            QCOMPARE(shot.toImage().pixelColor(pixel*shot.devicePixelRatio()),QColor("#151515"));
            QCOMPARE(field->text(),roles.at(i).toObject()["color"].toString());
            const auto bounds=card->geometry();
            QPushButton *save=nullptr;
            for(auto* button:card->findChildren<QPushButton*>()){
                if(button->text()==UiText::Save())save=button;
                QVERIFY(button->text()!=UiText::RoleDefaultColor());
            }
            QVERIFY(save);
            auto* pickerButton=row->findChild<QPushButton*>();QVERIFY(pickerButton);
            pickerButton->click();QTest::qWait(40);
            auto* popup=w.findChild<QFrame*>("rolePicker");QVERIFY(popup&&popup->isVisible());
            QCOMPARE(popup->window(),&w);QCOMPARE(popup->findChildren<QPushButton*>().size(),12);
            auto* reset=popup->findChild<QPushButton*>("roleDefaultColor");QVERIFY(reset);
            auto* input=popup->findChild<QLineEdit*>();QVERIFY(input);
            QLineEdit* roleName=nullptr;
            for(auto* line:card->findChildren<QLineEdit*>())if(line->accessibleName()==UiText::RoleName())roleName=line;
            QVERIFY(roleName);
            const auto savedRoleName=roleName->text();
            const auto beforeStyle=roleName->styleSheet();
            auto before=RoleColors::recent(path);
            const auto original=field->text();
            auto* spectrum=popup->findChild<QWidget*>("roleSpectrum");QVERIFY(spectrum);
            QTest::mousePress(spectrum,Qt::LeftButton,Qt::NoModifier,{130,164});
            QMouseEvent hueMove(QEvent::MouseMove,QPointF(100,164),spectrum->mapToGlobal(QPoint(100,164)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(spectrum,&hueMove);
            QVERIFY(Ui::validRoleColor(input->text()));
            QVERIFY(roleName->styleSheet().contains("color:"+input->text()));
            QTest::mouseRelease(spectrum,Qt::LeftButton,Qt::NoModifier,{100,164});
            QTest::mousePress(spectrum,Qt::LeftButton,Qt::NoModifier,{132,9});
            QMouseEvent spectrumMove(QEvent::MouseMove,QPointF(112,7),spectrum->mapToGlobal(QPoint(112,7)),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(spectrum,&spectrumMove);
            QVERIFY(Ui::validRoleColor(input->text()));
            QVERIFY(roleName->styleSheet().contains("color:"+input->text()));
            QCOMPARE(field->text(),original);
            QTest::mouseRelease(spectrum,Qt::LeftButton,Qt::NoModifier,{112,7});
            QVERIFY(input->text()!=original);
            if(!dir.isEmpty())QVERIFY(popup->grab().save(dir+"/picker.png"));
            QTest::keyClick(input,Qt::Key_Escape);QVERIFY(!popup->isVisible());QCOMPARE(field->text(),original);
            QCOMPARE(roleName->styleSheet(),beforeStyle);
            QCOMPARE(roleName->text(),savedRoleName);
            QCOMPARE(RoleColors::recent(path),before);
            pickerButton->click();
            auto* chip=popup->findChild<QPushButton*>("roleColorChip");QVERIFY(chip);
            QTest::mouseClick(chip,Qt::LeftButton);
            QVERIFY(roleName->styleSheet().contains("color:"+chip->toolTip()));
            QCOMPARE(field->text(),original);
            input->selectAll();QTest::keyClicks(input,"#111111");
            QPushButton* apply=nullptr;
            for(auto* button:popup->findChildren<QPushButton*>())if(button->text()==UiText::Apply())apply=button;
            QVERIFY(apply&&!apply->isEnabled());
            QVERIFY(roleName->styleSheet().contains("color:"+chip->toolTip()));
            QCOMPARE(field->text(),original);
            input->selectAll();QTest::keyClicks(input,"#afffdd");
            QVERIFY(roleName->styleSheet().contains("color:#afffdd"));
            QCOMPARE(field->text(),original);
            QCOMPARE(RoleColors::recent(path),before);
            if(i==0&&!dir.isEmpty())QVERIFY(w.grab().save(dir+"/role-live-preview.png"));
            QTest::keyClick(input,Qt::Key_Return);
            QCOMPARE(field->text(),QString("#afffdd"));QVERIFY(!popup->isVisible());
            QVERIFY(roleName->styleSheet().contains("color:#afffdd"));
            field->setText("#111111");QVERIFY(!save->isEnabled());
            field->setText("#aaaaff");QVERIFY(save->isEnabled());
            before=RoleColors::recent(path);
            pickerButton->click();QVERIFY(popup->isVisible());reset->click();
            QVERIFY(field->text().isEmpty());QVERIFY(save->isEnabled());QVERIFY(!popup->isVisible());
            QVERIFY(roleName->styleSheet().contains("color:#ededed"));
            QCOMPARE(RoleColors::recent(path),before);
            QApplication::processEvents();
            QCOMPARE(card->geometry(),bounds);
        }
    }
    void unifiedChannelNavigation(){
        QTemporaryDir store;QVERIFY(store.isValid());DesktopWindow w(store.path(),true);
        w.resize(1280,780);w.setAttribute(Qt::WA_DontShowOnScreen);w.show();
        w.pages->setCurrentIndex(1);w.openView("room");
        const QJsonObject self{{"id","qa-member"},{"name","QA"},{"role","member"}};
        const QJsonArray groups{QJsonObject{{"id","mixed"},{"name","Голосовые"}},
                                QJsonObject{{"id","flat"},{"name",""}},QJsonObject{{"id","empty"},{"name",""}}};
        const QJsonArray rooms{QJsonObject{{"id","game"},{"name","Игровая"},{"kind","voice"},{"icon","game"},{"section","mixed"}},
                               QJsonObject{{"id","voice-one"},{"name","Разговорная"},{"kind","voice"},{"icon","chat"},{"section","mixed"}},
                               QJsonObject{{"id","quiet"},{"name","Шептальная"},{"kind","voice"},{"icon","star"},{"section","mixed"}},
                               QJsonObject{{"id","text-one"},{"name","Общая"},{"kind","text"},{"icon","heart"},{"section","flat"}},
                               QJsonObject{{"id","text-two"},{"name","Без секции"},{"kind","text"},{"section","flat"}}};
        w.renderWorkspace({{"name","QA"},{"selfId","qa-member"},{"members",QJsonArray{self}},{"channels",rooms},
                           {"sections",groups},{"sectionOrder",QJsonArray{"mixed","flat","empty"}},{"voiceChat",true}});
        auto* list=static_cast<VoiceChannelList*>(w.channels);
        auto item=[&](QString id){
            for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toJsonObject()["id"]==id)return list->item(i);
            return static_cast<QListWidgetItem*>(nullptr);
        };
        auto* text=item("text-one");auto* voice=item("voice-one");auto* flat=item("text-two");
        QVERIFY(text&&voice&&flat);QVERIFY(text->data(Qt::UserRole+8).toBool());QVERIFY(!text->data(Qt::UserRole+7).toBool());
        QCOMPARE(text->toolTip(),UiText::TextChannel());
        QCOMPARE(list->findChildren<QLabel*>("sectionCaption").size(),1);
        QCOMPARE(list->findChild<QLabel*>("sectionCaption")->text(),QStringLiteral("Голосовые"));
        QVERIFY(voice->data(Qt::UserRole+7).toBool());QVERIFY(!list->itemWidget(text));
        auto* controls=static_cast<ChannelActions*>(list->itemWidget(voice));QVERIFY(controls);
        QCOMPARE(controls->readButton->accessibleName(),UiText::OpenRoomChat()+QStringLiteral(" · Разговорная"));
        QCOMPARE(controls->readButton->iconSize(),QSize(16,16));
        QApplication::processEvents();
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        list->setCurrentItem(text);
        const QRect preview(0,0,list->width(),list->visualItemRect(text).bottom()+1);
        if(!dir.isEmpty())QVERIFY(list->grab(preview).save(dir+"/channels.png"));
        const auto before=list->visualItemRect(voice);
        QCOMPARE(before.height(),37);
        QCOMPARE(list->visualItemRect(text).height(),37);
        QCOMPARE(list->visualItemRect(item("quiet")).top()-before.top(),40);
        QCOMPARE(list->visualItemRect(text).top()-list->visualItemRect(item("quiet")).top(),40);
        QCOMPARE(list->visualItemRect(flat).top()-list->visualItemRect(text).top(),40);
        auto* vp=list->viewport();const QPoint center=list->visualItemRect(voice).center();
        QMouseEvent hover(QEvent::MouseMove,center,vp->mapToGlobal(center),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&hover);
        QVERIFY(!controls->readButton->isHidden());
        QCOMPARE(list->visualItemRect(voice),before);
        QVERIFY(before.contains(controls->geometry()));
        if(!dir.isEmpty())QVERIFY(list->grab(preview).save(dir+"/channels-hover.png"));
        controls->readButton->click();
        QCOMPARE(w.selected,QStringLiteral("voice-one"));QVERIFY(w.requestedVoiceView.isEmpty());
        QVERIFY(!w.inCall&&!w.joining);QVERIFY(w.compose->isVisible());
        w.workspace["notifications"]=QJsonArray{QJsonObject{{"channel","voice-one"},{"id","qa-notice"}}};
        w.updateMentionIndicators();
        QVERIFY(controls->readButton->property("hasNotification").toBool());
        list->setCurrentItem(text);w.settingsButton->setFocus();
        QEvent left(QEvent::Leave);QApplication::sendEvent(vp,&left);
        QVERIFY(!controls->readButton->isHidden());
    }
    void voiceSidebarPixels(){
        const QString dir=qEnvironmentVariable("NIMBO_SIDEBAR_FIXTURE");
        if(dir.isEmpty())QSKIP("Requires the recorded browser workspace");
        QFile file(dir+"/fixture.json");QVERIFY(file.open(QIODevice::ReadOnly));
        QTemporaryDir store;DesktopWindow w(store.path(),true);
        w.resize(1280,780);w.setAttribute(Qt::WA_DontShowOnScreen);w.show();
        w.pages->setCurrentIndex(1);w.openView("room");
        w.renderWorkspace(QJsonDocument::fromJson(file.readAll()).object());
        auto* list=w.channels;auto* vp=list->viewport();
        auto find=[&](QString id){
            for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toJsonObject()["id"]==id)return list->item(i);
            return static_cast<QListWidgetItem*>(nullptr);
        };
        auto* first=find("lounge");auto* last=find("test");
        QVERIFY(first && last && find("general"));list->setCurrentItem(first);
        auto rect=[&](QListWidgetItem* item){return list->visualItemRect(item);};
        auto snap=[&](QString name){
            const QRect bounds=rect(first).united(rect(last));
            const auto area=QRect(vp->mapTo(&w,bounds.topLeft()),bounds.size());
            const auto actual=w.grab(area).toImage().convertToFormat(QImage::Format_RGB32);
            QVERIFY(actual.save(dir+"/qt-"+name+".png"));
            const QImage reference=QImage(dir+"/web-"+name+".png").convertToFormat(QImage::Format_RGB32);
            QCOMPARE(actual.size(),reference.size());QVERIFY(!reference.isNull());
            const qreal scale=actual.devicePixelRatio();
            int different=0;
            for(int y=0;y<actual.height();++y){
                for(int x=0;x<actual.width();++x){
                    if(actual.pixel(x,y)==reference.pixel(x,y))continue;
                    ++different;
                    // Every pixel in the destination strip, except the dynamic name.
                    const QPointF pt(x/scale,y/scale);
                    const int destY=rect(last).top()-bounds.top();
                    if(pt.y()>=destY && !QRectF(40,destY+10,95,26).contains(pt))
                        QFAIL("Destination surface or channel icon differs from Chromium");
                }
            }
            qInfo()<<name<<different<<"different pixels in the complete panel";
        };
        QApplication::processEvents();snap("selected");list->setCurrentItem(find("general"));snap("idle");
        const QPoint dest=rect(last).center();
        QMouseEvent hover(QEvent::MouseMove,dest,vp->mapToGlobal(dest),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&hover);snap("hover");
        const auto source=rect(list->item(list->row(first)+1)).center();
        QTest::mousePress(vp,Qt::LeftButton,Qt::NoModifier,source);
        QMouseEvent motion(QEvent::MouseMove,dest,vp->mapToGlobal(dest),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(vp,&motion);
        QCOMPARE(list->property("voiceDrop").toString(),QString("test"));snap("drag");
        QTest::keyClick(list,Qt::Key_Escape);QTest::mouseRelease(vp,Qt::LeftButton,Qt::NoModifier,dest);
    }
    void voiceDropOverOccupants(){
        VoiceChannelList list;
        bool permitted=true;
        list.canMove=[&](QString){return permitted;};
        list.origin=[]{return QStringLiteral("local");};
        QStringList moved;
        list.moveMember=[&](QString who,QString from,QString to){moved={who,from,to};};
        auto person=[&](QString room,QString id){
            auto* row=new QListWidgetItem(id,&list);
            row->setData(Qt::UserRole+2,QJsonObject{{"identity",id}});
            row->setData(Qt::UserRole+5,room);
            row->setFlags(Qt::NoItemFlags);
            return row;
        };
        auto* first=person("a","one.1");
        auto* second=person("b","two.1");
        auto* text=new QListWidgetItem("Chat",&list);
        text->setData(Qt::UserRole,QJsonObject{{"id","general"},{"kind","text"}});
        list.setAttribute(Qt::WA_DontShowOnScreen);list.show();
        auto* surface=list.viewport();
        auto pos=[&](QListWidgetItem* row){return list.visualItemRect(row).center();};
        auto motion=[&](QListWidgetItem* row){
            const auto pt=pos(row);
            QMouseEvent event(QEvent::MouseMove,pt,surface->mapToGlobal(pt),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(surface,&event);
        };
        QTest::mousePress(surface,Qt::LeftButton,Qt::NoModifier,pos(first));
        motion(second);QCOMPARE(list.property("voiceDrop").toString(),"b");
        motion(text);QVERIFY(list.property("voiceDrop").toString().isEmpty());
        motion(first);QVERIFY(list.property("voiceDrop").toString().isEmpty());
        motion(second);QTest::keyClick(&list,Qt::Key_Escape);
        QTest::mouseRelease(surface,Qt::LeftButton,Qt::NoModifier,pos(second));
        QVERIFY(moved.isEmpty());QVERIFY(list.property("voiceDrag").toString().isEmpty());
        for(bool allow:{false,true}){
            QTest::mousePress(surface,Qt::LeftButton,Qt::NoModifier,pos(first));
            motion(second);permitted=allow;
            QTest::mouseRelease(surface,Qt::LeftButton,Qt::NoModifier,pos(second));
            QCOMPARE(!moved.isEmpty(),allow);
            permitted=true;
        }
        QCOMPARE(moved,QStringList({"one.1","a","b"}));
    }
    void windowsShareSound(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        const auto title=qEnvironmentVariable("NIMBO_SHARE_AUDIO_TEST_WINDOW");
        if(title.isEmpty() || QUrl(url).host()!="127.0.0.1" || !qEnvironmentVariableIsSet("NIMBO_QA_SILENT_OUTPUT"))
            QSKIP("Requires isolated call and separate virtual audio source");
        QCapturableWindow source;
        auto findSource=[&]{
            for(const auto& w:QWindowCapture::capturableWindows())if(w.description()==title)source=w;
            return source.isValid();
        };
        QTRY_VERIFY_WITH_TIMEOUT(findSource(),8000);
        QTemporaryDir hostDir,guestDir;
        DesktopWindow host(hostDir.path(),true),guest(guestDir.path(),false);
        auto join=[&](DesktopWindow& w,QString name,QString code){
            w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1280,780);w.show();
            w.address->setText(url);w.nickname->setText(name);w.password->setText(code);w.loginButton->click();
            QTRY_VERIFY(!w.rooms.isEmpty());
            for(int i=0;i<w.channels->count();++i){
                if(w.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice"){
                    w.channels->setCurrentRow(i);break;
                }
            }
            w.join();QTRY_VERIFY_WITH_TIMEOUT(w.inCall,12000);
            if(!w.muted)w.toggleMute();
        };
        join(host,"Host",qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        QString invite;
        host.api.request("POST","/api/invitations",{{"seconds",600},{"singleUse",true}},
                         [&](QJsonObject data,QString){invite=data["code"].toString();});
        QTRY_VERIFY(!invite.isEmpty());join(guest,"Guest",invite);
        const auto key=host.callIdentity+"/screen";
        auto card=[&](DesktopWindow& w)->QPushButton*{
            auto tile=w.frameHosts.value(key);
            return tile?tile->findChild<QPushButton*>("streamCardSound"):nullptr;
        };
        auto silence=[&]{
            QTest::qWait(600);
            auto before=guest.media->audibleTestBlocks();QTest::qWait(500);
            QCOMPARE(guest.media->audibleTestBlocks(),before);
        };
        for(int mode:{4,3}){
            host.media->changeVideo(true,mode,{},QGuiApplication::primaryScreen()->name(),source);
            QTRY_VERIFY_WITH_TIMEOUT(card(host) && card(guest),15000);
            QTRY_COMPARE(host.screenMode,mode);
            QVERIFY(card(host)->isEnabled());silence();
            host.viewTrack(key,"Host",true);
            QPushButton* button=nullptr;
            const QString action=mode==4?UiText::ShareWindowAudio():UiText::ShareSystemAudio();
            for(auto* b:host.viewer->findChildren<QPushButton*>())if(b->accessibleName()==action)button=b;
            QVERIFY(button && button->isVisible() && host.viewer->mini);
            QSignalSpy state(host.media.get(),&VoiceEvents::screenAudioChanged);
            QTest::mouseClick(mode==4?button:card(host),Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(!state.isEmpty(),8000);
            QVERIFY2(state.last().at(0).toBool(),qPrintable(state.last().at(1).toString()));
            QCOMPARE(host.media->activeScreenAudioResources(),3);
            auto before=guest.media->audibleTestBlocks();
            QTRY_VERIFY_WITH_TIMEOUT(guest.media->audibleTestBlocks()>=before+12,12000);
            qInfo()<<"screen mode"<<mode<<"received audible blocks"<<guest.media->audibleTestBlocks()-before;
            QTest::mouseClick(card(guest),Qt::LeftButton);QVERIFY(guest.mutedStreams.contains(host.callIdentity));silence();
            QTest::mouseClick(card(guest),Qt::LeftButton);before=guest.media->audibleTestBlocks();
            QTRY_VERIFY_WITH_TIMEOUT(guest.media->audibleTestBlocks()>=before+12,12000);
            QTest::mouseClick(card(host),Qt::LeftButton);QTRY_VERIFY(!host.sharingSound);silence();
            QCOMPARE(host.media->activeScreenAudioResources(),0);
            for(int cycle=2;cycle<=5;++cycle){
                QTest::mouseClick(card(host),Qt::LeftButton);QTRY_VERIFY(host.sharingSound);
                before=guest.media->audibleTestBlocks();
                QTRY_VERIFY_WITH_TIMEOUT(guest.media->audibleTestBlocks()>=before+8,12000);
                if(cycle==5)host.media->changeVideo(true,0,{},{},{});
                else QTest::mouseClick(card(host),Qt::LeftButton);
                QTRY_VERIFY(!host.sharingSound);silence();
                QCOMPARE(host.media->activeScreenAudioResources(),0);
                PROCESS_MEMORY_COUNTERS_EX2 usage{};usage.cb=sizeof(usage);
                QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&usage),sizeof(usage)));
                qInfo()<<"audio off, mode"<<mode<<"cycle"<<cycle<<"private WS"<<qulonglong(usage.PrivateWorkingSetSize);
            }
            QTRY_COMPARE(host.screenMode,0);
            QTRY_VERIFY(!card(guest));
        }
        host.leaveCall();guest.leaveCall();QTRY_VERIFY(!host.inCall && !guest.inCall);
    }
    void browserScreenShareVoice(){
        const auto dir=qEnvironmentVariable("NIMBO_BROWSER_AUDIO_FIXTURE");
        if(dir.isEmpty() || !qEnvironmentVariableIsSet("NIMBO_QA_SILENT_OUTPUT"))QSKIP("Requires muted browser fixture");
        QFile invite(dir+"/receiver.json");
        QTRY_VERIFY_WITH_TIMEOUT(invite.exists(),20000);
        QVERIFY(invite.open(QIODevice::ReadOnly));
        const auto data=QJsonDocument::fromJson(invite.readAll()).object();
        MediaOptions options;
        options.url=data["url"].toString();options.token=data["token"].toString();
        QCOMPARE(QUrl(options.url).host(),QString("127.0.0.1"));
        options.inputId="fixture-no-microphone";
        MediaSession session;
        int frames=0;
        connect(&session,&VoiceEvents::participantFrame,this,[&](QString peer,bool screen,const QImage& image){
            if(!peer.isEmpty() && screen && !image.isNull())++frames;
        });
        session.start(options);
        for(int stage=0;stage<=10;++stage){
            QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dir+"/stage-"+QString::number(stage)),15000);
            const auto start=session.audibleTestBlocks();
            const int before=frames;
            if(stage%2)QTRY_VERIFY_WITH_TIMEOUT(frames>=before+3,10000);
            QTRY_VERIFY_WITH_TIMEOUT(session.audibleTestBlocks()>=start+20,10000);
            qInfo()<<"stage"<<stage<<"audible 10 ms blocks"<<session.audibleTestBlocks()-start;
            QFile ack(dir+"/heard-"+QString::number(stage));QVERIFY(ack.open(QIODevice::WriteOnly));
        }
        session.stop();
    }
    void crossClientVoiceMove(){
        const auto dir=qEnvironmentVariable("NIMBO_MOVE_FIXTURE"),url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(dir.isEmpty() || QUrl(url).host()!="127.0.0.1")QSKIP("Requires isolated browser peer");
        if(!qEnvironmentVariableIsSet("NIMBO_QA_SILENT_OUTPUT") && !qEnvironmentVariableIsSet("NIMBO_MOVE_AUDIO_METER"))
            QSKIP("Use silent output for the browser fixture. Audible metering requires explicit opt-in.");
        QFile invitation(dir+"/invite");
        QTRY_VERIFY_WITH_TIMEOUT(invitation.exists(),15000);
        QVERIFY(invitation.open(QIODevice::ReadOnly));
        QTemporaryDir store;
        DesktopWindow w(store.path(),false);
        const auto outputId=qgetenv("NIMBO_MOVE_OUTPUT");
        w.outputDevice=outputId;
        w.setAttribute(Qt::WA_DontShowOnScreen);w.show();
        w.address->setText(url);w.nickname->setText("Windows");w.password->setText(QString::fromUtf8(invitation.readAll()));
        w.loginButton->click();QTRY_VERIFY(!w.rooms.isEmpty());
        QString from="lounge",to;
        for(auto value:w.rooms){auto room=value.toObject();if(room["kind"]=="voice" && room["id"]!=from)to=room["id"].toString();}
        QVERIFY(!to.isEmpty());
        auto select=[&](QString id){for(int i=0;i<w.channels->count();i++)if(w.channels->item(i)->data(Qt::UserRole).toJsonObject()["id"]==id){w.channels->setCurrentRow(i);return;}};
        select("general");
        QTRY_VERIFY_WITH_TIMEOUT(!w.roomPeople(from).isEmpty(),18000);
        auto roomItem=[&](const QString& id)->QListWidgetItem*{
            for(int i=0;i<w.channels->count();++i)
                if(w.channels->item(i)->data(Qt::UserRole).toJsonObject()["id"]==id)return w.channels->item(i);
            return nullptr;
        };
        auto* viewport=w.channels->viewport();
        auto* occupied=roomItem(from);QVERIFY(occupied);
        const auto occupiedPos=w.channels->visualItemRect(occupied).center();
        // Use the widget a real click would hit, including the activity timer area.
        QVERIFY(!viewport->childAt(occupiedPos));
        QTest::mousePress(viewport,Qt::LeftButton,Qt::NoModifier,occupiedPos);
        w.renderWorkspace(w.workspace,DesktopWindow::WorkspaceRefresh::Channels);
        QTest::mouseRelease(viewport,Qt::LeftButton,Qt::NoModifier,occupiedPos);
        QTRY_VERIFY_WITH_TIMEOUT(w.inCall,12000);
        QCOMPARE(w.selected,from);
        auto* exit=w.channels->itemWidget(roomItem(from));QVERIFY(exit);
        QCOMPARE(exit->objectName(),QString("channelLeave"));
        QVERIFY(!viewport->childAt(occupiedPos));QVERIFY(viewport->childAt(exit->geometry().center())==exit);
        const auto identity=w.callIdentity;
        if(!w.muted)w.toggleMute();
        select("general");
        QSignalSpy stats(w.media.get(),&VoiceEvents::statistics);
        auto incoming=[&]{for(const auto& s:stats)if(s[1].toULongLong()>0 && s[3].toDouble()>.00005)return true;return false;};
        QTRY_VERIFY_WITH_TIMEOUT(!w.liveRoster.isEmpty(),12000);
        const auto peer=w.liveRoster.first().toObject()["identity"].toString();
        QTRY_VERIFY_WITH_TIMEOUT(w.canDragVoice(peer),10000);
        auto output=[&](QString stage){
            if(qEnvironmentVariableIsSet("NIMBO_QA_SILENT_OUTPUT"))return;
            const auto file=dir+"/"+stage;
            QStringList args={"--measure-output",QString::number(QCoreApplication::applicationPid()),file};
            if(!outputId.isEmpty())args<<QString::fromUtf8(outputId);
            QProcess meter;meter.start(QCoreApplication::applicationFilePath(),args);
            QTRY_COMPARE_WITH_TIMEOUT(meter.state(),QProcess::NotRunning,6000);
            QFile reading(file);if(reading.open(QIODevice::ReadOnly))qInfo()<<stage<<"Windows audio session peak"<<reading.readAll();
            QCOMPARE(meter.exitCode(),0);
        };
        QTRY_VERIFY_WITH_TIMEOUT(incoming(),10000);output("before");
        w.media->changeVideo(false,1,{}, {},{});w.media->changeVideo(true,1,{}, {},{});
        QTRY_VERIFY(w.cameraMode && w.screenMode && !w.ownInkSession.isEmpty());
        auto epoch=w.ownInkSession;
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dir+"/web-present"),15000);
        QPoint rowPos,targetPos;
        for(int i=0;i<w.channels->count();++i){
            const auto* row=w.channels->item(i);
            if(row->data(Qt::UserRole+2).toJsonObject()["identity"]==peer)rowPos=w.channels->visualItemRect(row).center();
            if(row->data(Qt::UserRole).toJsonObject()["id"]==to)targetPos=w.channels->visualItemRect(row).center();
        }
        QVERIFY(!rowPos.isNull() && !targetPos.isNull());
        auto* list=w.channels->viewport();
        QMouseEvent hover(QEvent::MouseMove,rowPos,list->mapToGlobal(rowPos),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(list,&hover);
        QCOMPARE(list->cursor().shape(),Qt::OpenHandCursor);
        QTest::mousePress(list,Qt::LeftButton,Qt::NoModifier,rowPos);
        QMouseEvent motion(QEvent::MouseMove,targetPos,list->mapToGlobal(targetPos),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(list,&motion);
        QCOMPARE(w.channels->property("voiceDrag").toString(),peer);
        QCOMPARE(w.channels->property("voiceDrop").toString(),to);
        auto pixels=list->grab().toImage();
        const auto screenshot=qEnvironmentVariable("NIMBO_MOVE_SCREENSHOT");
        if(!screenshot.isEmpty())QVERIFY(list->grab().save(screenshot));
        const auto sample=w.channels->visualItemRect(roomItem(to)).topLeft()+QPoint(16,4);
        QCOMPARE(pixels.pixelColor((QPointF(sample)*pixels.devicePixelRatio()).toPoint()),QColor("#080808"));
        QTest::mouseRelease(list,Qt::LeftButton,Qt::NoModifier,targetPos);
        QCOMPARE(w.roomPeople(from).size(),1);QCOMPARE(w.roomPeople(to).size(),1);
        QTRY_COMPARE_WITH_TIMEOUT(w.activeVoice,to,20000);
        QCOMPARE(w.callIdentity,identity);QVERIFY(w.muted);QCOMPARE(w.selected,"general");
        QVERIFY(w.cameraMode && w.screenMode && w.inkTransport);QCOMPARE(w.ownInkSession,epoch);
        stats.clear();QTRY_VERIFY_WITH_TIMEOUT(incoming(),10000);output("after");
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dir+"/video-ok"),10000);
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(dir+"/twin") && w.liveRoster.size()==2,20000);
        QTRY_VERIFY(w.canDragVoice(peer));
        QPoint peerPos;
        for(int i=0;i<w.channels->count();++i){
            auto* row=w.channels->item(i);
            if(row->data(Qt::UserRole+2).toJsonObject()["identity"]==peer)peerPos=w.channels->visualItemRect(row).center();
        }
        QVERIFY(!peerPos.isNull());
        QTest::mousePress(list,Qt::LeftButton,Qt::NoModifier,peerPos);
        const auto returnPos=w.channels->visualItemRect(roomItem(from)).center();
        QMouseEvent returnMotion(QEvent::MouseMove,returnPos,list->mapToGlobal(returnPos),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(list,&returnMotion);
        QCOMPARE(w.channels->property("voiceDrop").toString(),from);
        QTest::mouseRelease(list,Qt::LeftButton,Qt::NoModifier,returnPos);
        QCOMPARE(w.roomPeople(to).size(),2);QCOMPARE(w.roomPeople(from).size(),1);
        QTRY_VERIFY_WITH_TIMEOUT(!w.allowed("move_members"),12000);
        QVERIFY(!w.canDragVoice(peer));
        auto second=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL2");
        w.switchServer({{"url",second},{"displayName","Windows"},{"profileKey",QString::fromLatin1(DesktopProfile::randomKey())}},true,qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE2"));
        QTRY_COMPARE(w.api.server,QUrl(second));QString secondChannel=w.selected;
        QFile other(dir+"/other-server");QVERIFY(other.open(QIODevice::WriteOnly));other.close();
        QTRY_COMPARE_WITH_TIMEOUT(w.activeVoice,from,20000);
        QCOMPARE(w.api.server,QUrl(second));QCOMPARE(w.selected,secondChannel);
        QCOMPARE(w.callIdentity,identity);QCOMPARE(w.callOrigin,url);QVERIFY(w.muted && w.cameraMode && w.screenMode);
        QCOMPARE(w.ownInkSession,epoch);
        QFile end(dir+"/done");QVERIFY(end.open(QIODevice::WriteOnly));end.close();
        w.leaveCall();QTRY_VERIFY(!w.inCall);
    }
    void memberPresenceLegacyResponse(){
        for(const auto status:{404,200}){
            QTcpServer legacy;
            QVERIFY(legacy.listen(QHostAddress::LocalHost));
            int requests=0,failures=0;
            connect(&legacy,&QTcpServer::newConnection,&legacy,[&]{
                auto* peer=legacy.nextPendingConnection();
                connect(peer,&QIODevice::readyRead,peer,[&,peer]{
                    if(!peer->canReadLine())return;
                    peer->readAll();++requests;
                    peer->write(status==200?"HTTP/1.1 200 OK\r\n":"HTTP/1.1 404 Not Found\r\n");
                    peer->write("Content-Type: text/html\r\nContent-Length: 7\r\nConnection: close\r\n\r\n<html/>");
                    peer->disconnectFromHost();
                });
            });
            ServerApi api;api.server=QUrl(QString("http://127.0.0.1:%1").arg(legacy.serverPort()));
            api.token="fixture";api.memberPresenceLost=[&]{++failures;};
            const QJsonObject snapshot{{"onlineMembers",QJsonArray{}}};
            api.syncMemberPresence(snapshot);
            QTRY_COMPARE(failures,1);
            QCOMPARE(api.activeWorkspacePath(),"/api/workspace");
            for(int i=0;i<8;++i)api.syncMemberPresence(snapshot);
            QTest::qWait(100);
            QCOMPARE(requests,1);
            api.reset();api.syncMemberPresence({});
            QCOMPARE(api.activeWorkspacePath(),"/api/workspace");
        }
    }
    void memberPresenceCrossClient(){
        const auto dir=qEnvironmentVariable("NIMBO_QA_PRESENCE_DIR");
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL"),second=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL2");
        if(dir.isEmpty() || QUrl(url).host()!="127.0.0.1" || QUrl(second).host()!="127.0.0.1")
            QSKIP("Requires an isolated web observer and two local servers");
        QTemporaryDir profileDir;QVERIFY(profileDir.isValid());
        QSettings(profileDir.path()+"/desktop.ini",QSettings::IniFormat).setValue("membersExpanded",true);
        DesktopWindow w(profileDir.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1264,784);w.show();
        auto online=[&](QString name){
            for(int i=0;i<w.members->count();++i){
                auto* row=w.members->itemWidget(w.members->item(i));
                if(!row)continue;
                for(auto* label:row->findChildren<QLabel*>()){
                    if(label->text()==name || label->text().startsWith(name+" ")){
                        auto* avatar=row->findChild<QLabel*>("memberAvatar");
                        return avatar && !avatar->accessibleDescription().isEmpty();
                    }
                }
            }
            return false;
        };
        auto mark=[&](QString label,QByteArray value="ok"){
            QSaveFile f(dir+"/"+label);QVERIFY(f.open(QIODevice::WriteOnly));QCOMPARE(f.write(value),value.size());QVERIFY(f.commit());
        };
        auto marked=[&](QString label){return QFile::exists(dir+"/"+label);};
        class FirstPaint final:public QObject{
        public:
            std::function<void(QWidget*)> observe;
            bool eventFilter(QObject* obj,QEvent* event) override {
                if(event->type()==QEvent::Paint && obj->objectName()=="memberAvatar")observe(static_cast<QWidget*>(obj));
                return false;
            }
        } paints;
        bool first=false,wrong=false;
        paints.observe=[&](QWidget* avatar){
            if(first)return;
            for(auto* label:avatar->parentWidget()->findChildren<QLabel*>()){
                if(!label->text().startsWith("Desktop Observer"))continue;
                first=true;wrong=avatar->accessibleDescription().isEmpty();break;
            }
        };
        qApp->installEventFilter(&paints);
        w.address->setText(url);w.nickname->setText("Desktop Observer");
        w.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));w.loginButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.rooms.isEmpty(),10000);QVERIFY(!w.expandedMembers);w.setMemberPanel(true,false);
        QTRY_VERIFY_WITH_TIMEOUT(first,10000);QVERIFY(!wrong);QVERIFY(online("Desktop Observer"));QVERIFY(!w.inCall);
        QString invite;
        w.api.request("POST","/api/invitations",{{"seconds",600},{"singleUse",true}},
                      [&](QJsonObject data,QString){invite=data["code"].toString();});
        QTRY_VERIFY(!invite.isEmpty());mark("guest",invite.toUtf8());
        QTRY_VERIFY_WITH_TIMEOUT(marked("web-sees-win") && online("Web Observer"),20000);
        QVERIFY(w.members->grab().save(qEnvironmentVariable("NIMBO_QA_PRESENCE_OUTPUT")+"/windows-online.png"));
        mark("win-sees-web");
        QTRY_VERIFY_WITH_TIMEOUT(marked("web-disconnected") && !online("Web Observer"),25000);mark("win-sees-web-off");
        QTRY_VERIFY_WITH_TIMEOUT(online("Web Observer"),25000);mark("win-sees-web-back");
        // Break only this client's transport; the observer and both servers remain online.
        QTcpServer disconnectedEndpoint;QVERIFY(disconnectedEndpoint.listen(QHostAddress::LocalHost));
        connect(&disconnectedEndpoint,&QTcpServer::newConnection,&disconnectedEndpoint,[&]{
            auto* socket=disconnectedEndpoint.nextPendingConnection();socket->abort();socket->deleteLater();
        });
        w.api.server=QUrl(QString("http://127.0.0.1:%1").arg(disconnectedEndpoint.serverPort()));
        w.refresh();QTRY_VERIFY_WITH_TIMEOUT(w.workspaceFailed && !online("Desktop Observer") && !online("Web Observer"),10000);
        mark("win-disconnected");QTRY_VERIFY_WITH_TIMEOUT(marked("web-sees-win-offline"),20000);
        w.api.server=QUrl(url);w.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(online("Desktop Observer") && online("Web Observer"),15000);
        QTRY_VERIFY_WITH_TIMEOUT(marked("web-sees-win-recovered"),20000);
        const auto original=w.profile["servers"].toArray().first().toObject();
        first=false;wrong=false;
        w.switchServer(QJsonObject{{"url",second},{"displayName","Desktop Observer"}},true,qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE2"));
        QTRY_COMPARE_WITH_TIMEOUT(w.api.server,QUrl(second),10000);
        QTRY_VERIFY_WITH_TIMEOUT(online("Desktop Observer"),10000);QVERIFY(!w.inCall);
        mark("switched");
        QTRY_VERIFY_WITH_TIMEOUT(marked("web-sees-switch"),20000);
        first=false;wrong=false;w.switchServer(original);
        QTRY_COMPARE_WITH_TIMEOUT(w.api.server,QUrl(url),10000);
        QVERIFY(!w.expandedMembers);w.setMemberPanel(true,false);
        QTRY_VERIFY_WITH_TIMEOUT(first,10000);QVERIFY(!wrong);
        QTRY_VERIFY_WITH_TIMEOUT(marked("web-sees-return"),20000);
        w.close();mark("win-closed");
        QTRY_VERIFY_WITH_TIMEOUT(marked("web-sees-close"),20000);
    }
    void livePresenterInk(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1")QSKIP("Requires isolated server");
        QTemporaryDir hostDir,guestDir;
        DesktopWindow host(hostDir.path(),true),guest(guestDir.path(),true);
        auto login=[&](DesktopWindow& w,QString name,QString code){
            w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1264,784);w.show();
            w.address->setText(url);w.nickname->setText(name);w.password->setText(code);w.loginButton->click();
        };
        login(host,"Presenter",qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));QTRY_VERIFY(!host.rooms.isEmpty());
        QString invite;
        host.api.request("POST","/api/invitations",{{"seconds",600},{"singleUse",true}},
                         [&](QJsonObject data,QString){invite=data["code"].toString();});
        QTRY_VERIFY(!invite.isEmpty());login(guest,"Viewer",invite);QTRY_VERIFY(!guest.rooms.isEmpty());
        for(auto* w:{&host,&guest}){
            for(int i=0;i<w->channels->count();++i){
                if(w->channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice"){
                    w->channels->setCurrentRow(i);break;
                }
            }
            QVERIFY(w->kind=="voice");w->join();QTRY_VERIFY_WITH_TIMEOUT(w->inCall,12000);
        }
        auto sample=[](int cycle,const char* phase){
            PROCESS_MEMORY_COUNTERS_EX2 memory{};memory.cb=sizeof(memory);
            QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)));
            qInfo()<<"ink-memory"<<cycle<<phase<<"privateWS"<<qulonglong(memory.PrivateWorkingSetSize)
                   <<"privateBytes"<<qulonglong(memory.PrivateUsage);
        };
        auto* screen=QGuiApplication::primaryScreen();QVERIFY(screen);
        const auto track=host.callIdentity+"/screen";
        const bool physical=qEnvironmentVariableIsSet("NIMBO_TEST_MONITOR_INK");
        QWidget backdrop;
        if(physical){
            backdrop.setWindowFlags(Qt::Tool|Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint);
            backdrop.setAttribute(Qt::WA_ShowWithoutActivating);
            backdrop.setGeometry(QRect(screen->geometry().center()-QPoint(70,25),QSize(140,50)));
            backdrop.setStyleSheet("background:#202020");backdrop.show();
        }
        auto decodedYellow=[&]{
            const auto image=guest.trackFrames.value(track);
            if(image.isNull())return false;
            for(int dy=-3;dy<=3;++dy){
                const auto c=image.pixelColor(image.width()/2,image.height()/2+dy);
                if(c.red()>160 && c.green()>120 && c.blue()<130)return true;
            }
            return false;
        };
        sample(0,"call");
        for(int cycle=1;cycle<=5;++cycle){
            host.inkMonitor=screen->name();host.media->changeVideo(true,physical?3:1,{},screen->name(),{});
            QTRY_VERIFY(!host.ownInkSession.isEmpty());QVERIFY(!host.presenterInk);
            QTRY_VERIFY_WITH_TIMEOUT(guest.trackFrames.contains(track),9000);
            if(cycle==1 && qEnvironmentVariableIsSet("NIMBO_TEST_MOVE_INK")){
                const auto from=host.activeVoice,epoch=host.ownInkSession;
                QString to;
                for(auto value:host.rooms){
                    auto room=value.toObject();if(room["kind"]=="voice" && room["id"]!=from)to=room["id"].toString();
                }
                QVERIFY(!to.isEmpty());QTest::qWait(5500);
                host.requestVoiceMove(host.callIdentity,from,to);
                QTRY_COMPARE_WITH_TIMEOUT(host.activeVoice,to,12000);
                QCOMPARE(host.ownInkSession,epoch);
                QTRY_VERIFY_WITH_TIMEOUT(host.displayMove.identity.isEmpty(),12000);
                host.requestVoiceMove(guest.callIdentity,from,to);
                QTRY_COMPARE_WITH_TIMEOUT(guest.activeVoice,to,12000);
                QTRY_VERIFY_WITH_TIMEOUT(guest.trackFrames.contains(track),9000);
            }
            guest.viewTrack(track,"Presenter",false);
            QTRY_VERIFY(guest.viewer->findChild<QWidget*>("inkToolbar"));
            auto* tools=guest.viewer->findChild<QWidget*>("inkToolbar");
            QTRY_VERIFY(!tools->isHidden());
            auto* bar=static_cast<InkToolbar*>(tools);
            QPushButton* pen=nullptr;
            for(auto* b:bar->findChildren<QPushButton*>())if(b->accessibleName()==UiText::InkPen())pen=b;
            QVERIFY(pen);
            QTest::mouseClick(pen,Qt::LeftButton);QVERIFY(bar->expanded());
            auto* hint=guest.viewer->findChild<QLabel*>("inkHint");QVERIFY(hint);
            auto* surface=static_cast<StreamSurface*>(guest.viewer->findChild<QWidget*>("streamSurface"));
            QTRY_VERIFY(surface && surface->drawing && !hint->isVisible());const auto point=surface->inkArea().center();
            QTest::qWait(200);sample(cycle,"view");
            if(!qEnvironmentVariableIsSet("NIMBO_QA_PEN_CONTROL")){
            QTest::mousePress(surface,Qt::LeftButton,{},point-QPoint(35,0));
            QMouseEvent move(QEvent::MouseMove,point+QPoint(35,0),surface->mapToGlobal(point+QPoint(35,0)),
                             Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(surface,&move);
            QTRY_VERIFY(host.presenterInk && host.presenterInk->surface() && host.presenterInk->surface()->isVisible());
            const auto* presenter=host.presenterInk.get();
            QVERIFY(host.viewer==nullptr || !host.viewer->isVisible());
            QCOMPARE(presenter->strokes.size(),1);QVERIFY(!presenter->strokes.first().complete);
            QCOMPARE(presenter->strokes.first().author,guest.callIdentity);
            auto* canvas=presenter->surface();
            QVERIFY(canvas->windowFlags().testFlag(Qt::WindowTransparentForInput));
            QVERIFY(canvas->geometry().contains(screen->geometry().center()));
            QVERIFY(canvas->width()<screen->geometry().width()/3);
            const auto pix=canvas->grab(QRect(canvas->rect().center()-QPoint(12,12),QSize(24,24))).toImage();
            bool yellow=false;
            for(int y=0;y<pix.height();++y)for(int x=0;x<pix.width();++x){
                auto c=pix.pixelColor(x,y);if(c.alpha()>80 && c.red()>180 && c.blue()<130)yellow=true;
            }
            QVERIFY(yellow);QTest::mouseRelease(surface,Qt::LeftButton,{},point+QPoint(35,0));
            QTRY_VERIFY(host.presenterInk->strokes.first().complete);
            if(physical)QTRY_VERIFY_WITH_TIMEOUT(decodedYellow(),5000);
            sample(cycle,"ink");
            auto* undo=guest.viewer->findChildren<QShortcut*>().first();
            for(auto* shortcut:guest.viewer->findChildren<QShortcut*>())if(shortcut->key()==QKeySequence::Undo)undo=shortcut;
            QCOMPARE(undo->key(),QKeySequence(QKeySequence::Undo));
            if(cycle%2)undo->activated();else bar->onClear();
            QTRY_VERIFY(!host.presenterInk);
            if(physical)QTRY_VERIFY_WITH_TIMEOUT(!decodedYellow(),5000);
            }else QTest::qWait(200);
            sample(cycle,"cleared");guest.viewer->clear();
            host.media->changeVideo(true,0,{},{},{});
            QTRY_VERIFY(!host.presenterInk && host.ownInkSession.isEmpty());
            QTest::qWait(800);sample(cycle,"stopped");
        }
        QTest::qWait(5000);sample(5,"rest-in-call");
        host.leaveCall();guest.leaveCall();
        QTRY_VERIFY(!host.inCall && !guest.inCall);
    }
    void presenterInkOnProgram(){
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires native Windows display");
        QWidget program;program.resize(460,300);program.show();
        HWND handle=reinterpret_cast<HWND>(program.winId());
        PresenterInk controller(nullptr,handle);
        ScreenInk::Board board;board.session="share";
        QJsonArray points{QJsonArray{.4,.5},QJsonArray{.6,.5}};
        QVERIFY(board.apply("viewer",false,{{"session","share"},{"type","stroke"},{"id","test"},
                                             {"color",ScreenInk::colors.first()},{"points",points}}));
        controller.strokes=board.strokes;controller.position();
        QTRY_VERIFY(controller.surface() && controller.surface()->isVisible());
        auto* canvas=controller.surface();
        QVERIFY(canvas->windowFlags().testFlag(Qt::WindowTransparentForInput));
        RECT window{},ink{};
        QVERIFY(SUCCEEDED(DwmGetWindowAttribute(handle,DWMWA_EXTENDED_FRAME_BOUNDS,&window,sizeof(window))));
        QVERIFY(GetWindowRect(reinterpret_cast<HWND>(canvas->winId()),&ink));
        POINT center{(window.left+window.right)/2,(window.top+window.bottom)/2};
        QVERIFY(PtInRect(&ink,center));QVERIFY(ink.right-ink.left<window.right-window.left);
        controller.position();QVERIFY(canvas->isVisible());
        program.hide();controller.position();QVERIFY(!canvas->isVisible());
        controller.strokes.clear();controller.refresh();QVERIFY(!controller.surface());
    }
    void presenterPenOnMonitor(){
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires native Windows display");
        auto* monitor=QGuiApplication::primaryScreen();QVERIFY(monitor);
        for(int cycle=0;cycle<5;++cycle){
            auto overlay=std::make_unique<PresenterInk>(monitor,nullptr);
            QPointer<QObject> tracked=overlay.get();
            ScreenInk::Board board;board.session="sample";
            QVERIFY(board.apply("viewer",false,{{"session","sample"},{"type","stroke"},{"id","one"},
                {"color",ScreenInk::colors.first()},{"points",QJsonArray{QJsonArray{.4,.5},QJsonArray{.6,.5}}}}));
            overlay->strokes=board.strokes;overlay->refresh();
            auto* canvas=overlay->surface();QVERIFY(canvas && canvas->isVisible());
            auto handle=reinterpret_cast<HWND>(canvas->winId());
            DWORD affinity=99;QVERIFY(GetWindowDisplayAffinity(handle,&affinity));QCOMPARE(affinity,DWORD(WDA_NONE));
            auto screenshotHasMark=[&]{
                const auto center=monitor->geometry().center()-monitor->geometry().topLeft();
                const auto crop=monitor->grabWindow(0,center.x()-3,center.y()-3,7,7).toImage();
                for(int y=0;y<crop.height();++y)for(int x=0;x<crop.width();++x){
                    auto c=crop.pixelColor(x,y);if(c.red()>200 && c.green()>145 && c.blue()<100)return true;
                }
                return false;
            };
            QTRY_VERIFY(screenshotHasMark());
            overlay.reset();QVERIFY(tracked.isNull());QVERIFY(!IsWindow(handle));
        }
    }
    void screenInkSmoothing(){
        const QList<QPointF> points={{0,.5},{.1,.501},{.2,.499},{.3,.501},{.4,.5}};
        const auto path=ScreenInk::smoothPath(points);
        QCOMPARE(path.pointAtPercent(0),points.first());QCOMPARE(path.currentPosition(),points.last());
        for(int i=1;i<100;++i)QVERIFY(qAbs(path.pointAtPercent(i/100.).y()-.5)<.00065);
        const auto straight=ScreenInk::smoothPath({points.first(),points.last()});
        QCOMPARE(straight.elementCount(),2);
    }
    void screenInkProfileColor(){
        QTemporaryDir directory;QVERIFY(directory.isValid());
        auto open=[](DesktopWindow& w){
            QImage frame(320,180,QImage::Format_RGB32);frame.fill(Qt::black);
            w.callIdentity="presenter";w.ownInkSession="board";
            w.trackFrames.insert("presenter/screen",frame);
            w.viewTrack("presenter/screen","Presenter");
        };
        auto swatch=[](StreamViewer* viewer,const QString& color)->QPushButton*{
            for(auto* b:viewer->findChildren<QPushButton*>())if(b->accessibleName()==color)return b;
            return nullptr;
        };
        const QString violet="#b99aff",red="#ef7070",yellow=ScreenInk::colors.first();
        QJsonObject backup;
        {
            DesktopWindow first(directory.path(),true);
            first.profile={{"format","nimbo-profile"},{"version",1},{"name","First"},{"servers",QJsonArray{}}};
            first.saveLocal();open(first);
            QVERIFY(swatch(first.viewer,yellow)->isChecked());
            QVERIFY(!first.profile.contains("screenInkColor"));
            swatch(first.viewer,violet)->click();QCOMPARE(first.profile["screenInkColor"].toString(),violet);
            first.viewer->setMini(true);first.viewer->setMini(false);QVERIFY(swatch(first.viewer,violet)->isChecked());
            backup=DesktopProfile::open(DesktopProfile::seal(first.profile,"ink-test"),"ink-test");
            QCOMPARE(backup["screenInkColor"].toString(),violet);
        }
        DesktopWindow second(directory.path(),true);open(second);
        QVERIFY(swatch(second.viewer,violet)->isChecked());
        auto* surface=static_cast<StreamSurface*>(second.viewer->findChild<QWidget*>("streamSurface"));
        QCOMPARE(surface->inkColor,violet);
        const auto firstId=second.localId;
        second.profile={{"format","nimbo-profile"},{"version",1},{"name","Second"},{"servers",QJsonArray{}},{"screenInkColor","broken"}};
        second.localId.clear();second.saveLocal();open(second);
        QCOMPARE(surface->inkColor,yellow);QVERIFY(swatch(second.viewer,yellow)->isChecked());
        swatch(second.viewer,red)->click();QCOMPARE(surface->inkColor,red);
        QCOMPARE(Ui::byId(second.localProfiles,firstId)["profile"].toObject()["screenInkColor"].toString(),violet);
    }
    void screenInkSmallMarks(){
        auto unit=[](double x,double y){return QPointF(x/1920.,y/1080.);};
        const QTransform display=QTransform::fromScale(1920.,1080.);
        QList<QPointF> line,loop,arrow;
        for(int i=0;i<=80;++i){
            const double angle=i*2*std::acos(-1.)/80;
            line.append(unit(10+i*.4,16+.95*std::sin(angle*6)));
            const double radius=10+std::sin(angle*8);
            loop.append(unit(68+radius*std::cos(angle),16+radius*std::sin(angle)));
        }
        for(int i=0;i<=36;++i)arrow.append(unit(100+i*.5,30-i*.5));
        for(int i=1;i<=20;++i)arrow.append(unit(118-i*.5,12+i*.1));
        const auto smoothLine=display.map(ScreenInk::smoothPath(line));
        const auto smoothLoop=display.map(ScreenInk::smoothPath(loop));
        const auto smoothArrow=display.map(ScreenInk::smoothPath(arrow));
        double jitter=0.,smallest=20.,largest=0.,tipDistance=100.;
        for(int i=0;i<=200;++i){
            const double t=i/200.;
            jitter=qMax(jitter,qAbs(smoothLine.pointAtPercent(t).y()-16.));
            const auto r=QLineF(QPointF(68,16),smoothLoop.pointAtPercent(t)).length();
            smallest=qMin(smallest,r);largest=qMax(largest,r);
            tipDistance=qMin(tipDistance,QLineF(QPointF(118,12),smoothArrow.pointAtPercent(t)).length());
        }
        qInfo()<<"small ink: jitter"<<jitter<<"loop radius"<<smallest<<largest<<"arrow tip error"<<tipDistance;
        QVERIFY(jitter<.55);QVERIFY(smallest>8.8 && largest<10.8);QVERIFY(tipDistance<2.1);
        QCOMPARE(smoothArrow.pointAtPercent(0),display.map(arrow.first()));
        QCOMPARE(smoothArrow.currentPosition(),display.map(arrow.last()));
    }
    void screenInkUndo(){
        ScreenInk::Board board;board.session="current";
        auto draw=[&](QString who,QString id){return board.apply(who,who=="host",{
            {"type","stroke"},{"session","current"},{"id",id},{"color",ScreenInk::colors.first()},
            {"points",QJsonArray{QJsonArray{.2,.2},QJsonArray{.5,.4},QJsonArray{.8,.7}}}});};
        QVERIFY(draw("guest","1"));QVERIFY(draw("host","1"));QVERIFY(draw("guest","2"));QVERIFY(draw("other","3"));
        auto undo=QJsonObject{{"type","undo"},{"session","current"},{"author","other"}};
        QVERIFY(board.apply("guest",false,undo));QCOMPARE(board.strokes.size(),3);
        QCOMPARE(board.strokes[0].id,"1");QCOMPARE(board.strokes[1].author,"host");QCOMPARE(board.strokes[2].author,"other");
        QVERIFY(board.apply("host",true,undo));QVERIFY(!board.apply("host",true,undo));
        QVERIFY(board.apply("guest",false,undo));QVERIFY(!board.apply("guest",false,undo));
        QCOMPARE(board.strokes.size(),1);QCOMPARE(board.strokes[0].author,"other");
        QVERIFY(board.apply("host",true,{{"type","clear"},{"session","current"}}));QVERIFY(board.strokes.isEmpty());
    }
    void screenInkPresenterControls(){
        QWidget window;window.setAttribute(Qt::WA_DontShowOnScreen);window.resize(1000,700);window.show();
        StreamViewer viewer(&window,[]{},[&]{return window.rect();});
        QImage frame(320,180,QImage::Format_RGB32);frame.fill(Qt::black);
        viewer.open("host/screen","Presenter",frame,false,true,false);
        viewer.setInkTransport(true);viewer.setInkSession("first",false);
        auto* toolbar=static_cast<InkToolbar*>(viewer.findChild<QWidget*>("inkToolbar"));
        QVERIFY(toolbar);toolbar->setExpanded(true);
        QPushButton* erase=nullptr;
        for(auto* button:toolbar->findChildren<QPushButton*>())
            if(button->accessibleName()==UiText::InkClearAll())erase=button;
        QVERIFY(erase && erase->isEnabled());QCOMPARE(toolbar->findChildren<QPushButton*>().size(),8);
        QJsonObject sent;
        viewer.onInk=[&](QString destination,QJsonObject command){QCOMPARE(destination,"host");sent=command;};
        erase->click();QCOMPARE(sent["type"],"clear");QCOMPARE(sent["session"],"first");
    }
    void screenInkKeyboard(){
        QWidget window;window.resize(880,600);
        StreamViewer viewer(&window,[]{},[&]{return window.rect();});
        QImage image(320,180,QImage::Format_RGB32);image.fill(Qt::black);
        window.show();window.activateWindow();
        viewer.open("host/screen","Host",image,false,false,true);
        viewer.setInkTransport(true);viewer.setInkSession("board",true);
        auto* toolbar=static_cast<InkToolbar*>(viewer.findChild<QWidget*>("inkToolbar"));
        QVERIFY(toolbar);toolbar->setExpanded(true);
        auto* surface=viewer.findChild<QWidget*>("streamSurface");
        QStringList sent;viewer.onInk=[&](QString target,QJsonObject cmd){QCOMPARE(target,"host");sent<<cmd["type"].toString();};
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY(window.isActiveWindow() && surface->hasFocus());
        const auto point=static_cast<StreamSurface*>(surface)->inkArea().center();
        QTest::mousePress(surface,Qt::LeftButton,{},point);
        QTest::keyClick(surface,Qt::Key_Z,Qt::ControlModifier);
        QTest::mouseRelease(surface,Qt::LeftButton,{},point);
        QCOMPARE(sent,QStringList({"stroke","undo"}));
        QTest::keyClick(surface,Qt::Key_Z,Qt::ControlModifier);
        QCOMPARE(sent.size(),3);QCOMPARE(sent.last(),"undo");
        viewer.setMini(true);QTest::keyClick(&viewer,Qt::Key_Z,Qt::ControlModifier);QCOMPARE(sent.size(),3);
    }
    void screenSharePen(){
        QWidget window;window.setAttribute(Qt::WA_DontShowOnScreen);
        window.setStyleSheet("QWidget{background:#080808;color:#ededed}");window.resize(1024,720);
        StreamViewer viewer(&window,[]{},[&]{return window.rect();});
        QImage frame(640,360,QImage::Format_RGB32);frame.fill(QColor("#304050"));
        window.show();
        viewer.open("host/screen","Host",frame,false,false,false);
        viewer.setInkTransport(true);viewer.setInkSession("current");
        auto* surface=viewer.findChild<QWidget*>("streamSurface");QVERIFY(surface);
        QPushButton* pen=nullptr;
        for(auto* button:viewer.findChildren<QPushButton*>())if(button->accessibleName()==UiText::InkPen())pen=button;
        QVERIFY(pen);
        const auto corner=[&](QWidget* button){
            const auto pixels=viewer.grab().toImage();
            return pixels.pixelColor(button->mapTo(&viewer,QPoint(0,0))*pixels.devicePixelRatio());
        };
        QCOMPARE(corner(pen),QColor("#161616"));
        QJsonObject command;QString destination;
        viewer.onInk=[&](QString host,QJsonObject value){destination=host;command=value;};
        pen->click();QCoreApplication::processEvents();
        QPushButton* blue=nullptr;QPushButton* erase=nullptr;
        for(auto* button:viewer.findChildren<QPushButton*>()){
            if(button->accessibleName()=="#69b5ff")blue=button;
            if(button->accessibleName()==UiText::InkClearMine())erase=button;
        }
        QVERIFY(blue && erase);QCOMPARE(corner(blue),QColor("#161616"));blue->click();
        QTest::mouseClick(surface,Qt::LeftButton,{},QPoint(2,2));
        QVERIFY(command.isEmpty());
        QTest::mousePress(surface,Qt::LeftButton,{},surface->rect().center());
        QTest::mouseRelease(surface,Qt::LeftButton,{},surface->rect().center()+QPoint(40,0));
        QCOMPARE(destination,"host");QCOMPARE(command["session"].toString(),"current");
        QCOMPARE(command["color"].toString(),"#69b5ff");
        const auto start=command["points"].toArray().first().toArray();
        QVERIFY(qAbs(start[0].toDouble()-.5)<.01 && qAbs(start[1].toDouble()-.5)<.01);
        ScreenInk::Board board;board.session="current";
        QVERIFY(board.apply("viewer",false,command));
        QPainter painted(&frame);ScreenInk::paint(painted,frame.rect(),board.strokes);painted.end();
        viewer.setFrame(frame);
        if(const auto shot=qEnvironmentVariable("NIMBO_NATIVE_TEST_SCREENSHOT");!shot.isEmpty())
            QVERIFY(viewer.grab().save(QFileInfo(shot).absolutePath()+"/ink045-viewer.png"));
        QVERIFY(!board.apply("viewer",false,command));
        QVERIFY(board.apply("host",true,command));
        erase->click();QCOMPARE(command["type"].toString(),"clear");
        QJsonObject clear=command;clear["session"]="old";clear["author"]="host";
        QVERIFY(!board.apply("viewer",false,clear));
        clear["session"]="current";
        QVERIFY(board.apply("viewer",false,clear));QCOMPARE(board.strokes.size(),1);
        QCOMPARE(board.strokes.first().author,"host");
        QVERIFY(board.apply("host",true,clear));QVERIFY(board.strokes.isEmpty());
        auto* toolbar=viewer.findChild<QWidget*>("inkToolbar");QVERIFY(toolbar);
        QCOMPARE(blue->mapTo(&viewer,QPoint()).y()+blue->height()/2,pen->mapTo(&viewer,QPoint()).y()+pen->height()/2);
        QVERIFY(blue->mapTo(&viewer,QPoint()).x()<pen->mapTo(&viewer,QPoint()).x());
        const auto pencilPosition=pen->mapTo(&viewer,QPoint());
        pen->click();QCoreApplication::processEvents();
        QTRY_COMPARE(pen->mapTo(&viewer,QPoint()),pencilPosition);
        viewer.setMini(true);QVERIFY(!viewer.findChild<QWidget*>("inkToolbar"));
        viewer.setMini(false);toolbar=viewer.findChild<QWidget*>("inkToolbar");QVERIFY(toolbar);
        QPointer<QWidget> released=toolbar;viewer.clear();QVERIFY(released.isNull());
    }
    void profileCardHitArea(){
        QTemporaryDir dir; DesktopWindow win(dir.path(),true);
        win.profile={{"name","Tester"},{"servers",QJsonArray{QJsonObject{{"url","https://example.invalid:8443"},{"name","Server"},{"role","owner"}}}}};
        win.openLocalHome();win.show();QVERIFY(QTest::qWaitForWindowExposed(&win));
        auto* button=win.localHome->findChild<QPushButton*>("openSavedServer");QVERIFY(button);
        // Count only hits inside this button, without making an external server request.
        QObject::disconnect(button,&QPushButton::clicked,nullptr,nullptr);
        QSignalSpy clicks(button,&QPushButton::clicked);
        int expected=0;
        for(auto* label:button->findChildren<QLabel*>()){
            auto p=label->mapTo(button,label->rect().center());
            QCOMPARE(win.childAt(button->mapTo(&win,p)),button);
            QTest::mouseClick(button,Qt::LeftButton,Qt::NoModifier,p);
            QCOMPARE(clicks.size(),++expected);
        }
        QCOMPARE(expected,3);
        QTest::mouseClick(button,Qt::LeftButton,Qt::NoModifier,button->rect().bottomRight()-QPoint(2,2));
        QCOMPARE(clicks.size(),4);
    }
    void gameOverlayInWarcraft(){
        if(!qEnvironmentVariableIsSet("NIMBO_QA_OVER_WOW"))QSKIP("Requires an open WoW window");
        auto game=FindWindowW(nullptr,L"World of Warcraft");
        if(!game || !IsWindowVisible(game))QSKIP("WoW window unavailable");
        const auto previous=GetForegroundWindow();
        bool switched=false;
        auto restore=qScopeGuard([&]{if(switched && GetForegroundWindow()==game && previous)SetForegroundWindow(previous);});
        MONITORINFOEXW monitor{};monitor.cbSize=sizeof(monitor);
        QVERIFY(GetMonitorInfoW(MonitorFromWindow(game,MONITOR_DEFAULTTONEAREST),&monitor));
        QTemporaryDir profileDir;QVERIFY(profileDir.isValid());
        DesktopWindow win(profileDir.path());win.resize(1150,720);win.show();
        win.pages->setCurrentIndex(1);win.selfId="qa";win.self["name"]="Nimbo";
        QPixmap marker(64,64);marker.fill(QColor(247,33,181));
        win.avatars.insert("qa",marker);
        win.overlayPrefs.screen=QString::fromWCharArray(monitor.szDevice);
        win.overlayPrefs.position={50,50};win.overlayPrefs.opacity=100;
        win.openView("overlay");
        auto* toggle=win.detailPage->findChild<QCheckBox*>();QVERIFY(toggle);
        QTest::mouseClick(toggle,Qt::LeftButton);
        QVERIFY(win.previewingOverlay);
        win.inCall=true;win.callIdentity="qa";win.overlayLocalName="Nimbo";win.localSpeaking=true;
        win.callOrigin=win.api.server.toString();
        win.syncGameOverlay();
        if(GetForegroundWindow()!=game)switched=SetForegroundWindow(game);
        QElapsedTimer foregroundWait;foregroundWait.start();
        while(GetForegroundWindow()!=game && foregroundWait.elapsed()<60000)QTest::qWait(100);
        if(GetForegroundWindow()!=game)QSKIP("WoW did not receive foreground");
        QTRY_VERIFY(win.gameOverlay && win.gameOverlay->isVisible());
        auto visible=[&]{
            if(!win.gameOverlay)return false;
            const auto handle=reinterpret_cast<HWND>(win.gameOverlay->winId());
            const auto scale=GetDpiForWindow(handle)/96.;
            POINT p{qRound(18*scale),qRound(22*scale)};ClientToScreen(handle,&p);
            if(GetAncestor(WindowFromPoint(p),GA_ROOT)!=game)return false;
            auto dc=GetDC(nullptr);const auto color=GetPixel(dc,p.x,p.y);ReleaseDC(nullptr,dc);
            return color!=CLR_INVALID && abs(GetRValue(color)-247)<8 && abs(GetGValue(color)-33)<8 && abs(GetBValue(color)-181)<8;
        };
        QTRY_VERIFY_WITH_TIMEOUT(visible(),4000);
        if(qEnvironmentVariableIsSet("NIMBO_QA_WOW_SECOND_SCREEN")){
            HMONITOR second=nullptr;
            for(auto* screen:QGuiApplication::screens()){
                auto* native=screen->nativeInterface<QNativeInterface::QWindowsScreen>();
                if(native && native->handle()!=MonitorFromWindow(game,MONITOR_DEFAULTTONEAREST)){
                    second=native->handle();break;
                }
            }
            QVERIFY2(second,"Requires a second monitor");
            const auto settings=reinterpret_cast<HWND>(win.winId());
            MONITORINFO info{sizeof(info)};
            QVERIFY(GetMonitorInfoW(second,&info));
            QVERIFY(SetWindowPos(settings,HWND_TOPMOST,info.rcWork.left+30,info.rcWork.top+30,0,0,
                                 SWP_NOSIZE|SWP_SHOWWINDOW|SWP_NOACTIVATE));
            QTRY_COMPARE(MonitorFromWindow(settings,MONITOR_DEFAULTTONEAREST),second);
            if(!SetForegroundWindow(settings)){
                // Activate only our own QA window, on the other monitor.
                RECT frame{};QVERIFY(GetWindowRect(settings,&frame));
                POINT point{frame.left+90,frame.top+16};
                QCOMPARE(GetAncestor(WindowFromPoint(point),GA_ROOT),settings);
                POINT previousCursor{};QVERIFY(GetCursorPos(&previousCursor));
                QVERIFY(SetCursorPos(point.x,point.y));
                auto restoreCursor=qScopeGuard([&]{SetCursorPos(previousCursor.x,previousCursor.y);});
                INPUT click[2]{};click[0].type=click[1].type=INPUT_MOUSE;
                click[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;click[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
                QCOMPARE(SendInput(2,click,sizeof(INPUT)),2u);
                QTRY_COMPARE_WITH_TIMEOUT(GetForegroundWindow(),settings,1500);
            }
            QTRY_COMPARE_WITH_TIMEOUT(GetForegroundWindow(),settings,10000);
            for(int i=0;i<5;++i){QTest::qWait(1000);QVERIFY(GetForegroundWindow()==settings);QVERIFY(visible());}
        }else{
            for(int i=0;i<15;++i){QTest::qWait(1000);QVERIFY(GetForegroundWindow()==game);QVERIFY(visible());}
        }
    }
    void gameOverlayForegroundSwitch(){
        if(QGuiApplication::platformName()!="windows")QSKIP("Native Windows foreground events");
        const HWND previous=GetForegroundWindow();
        POINT originalCursor{};GetCursorPos(&originalCursor);
        const bool interactive=qEnvironmentVariableIsSet("NIMBO_QA_OVERLAY_FOCUS");
        QTemporaryDir dir;
        DesktopWindow win(dir.path(),true);
        win.show();
        win.inCall=true;win.callIdentity="solo";win.overlayLocalName="Player";
        win.overlayPrefs.enabled=true;
        win.syncGameOverlay();
        QVERIFY(win.overlayForeground);
        const auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=instance;
        wc.lpszClassName=L"GxWindowClass";
        QVERIFY(RegisterClassW(&wc));
        wc.lpszClassName=L"UnrealWindow";
        QVERIFY(RegisterClassW(&wc));
        const HWND wow=CreateWindowW(L"GxWindowClass",L"Nimbo QA",WS_OVERLAPPEDWINDOW,60,60,240,140,nullptr,nullptr,instance,nullptr);
        const HWND unreal=CreateWindowW(L"UnrealWindow",L"Nimbo QA",WS_OVERLAPPEDWINDOW,60,60,240,140,nullptr,nullptr,instance,nullptr);
        const auto cleanup=qScopeGuard([&]{
            DestroyWindow(wow);DestroyWindow(unreal);
            UnregisterClassW(L"GxWindowClass",instance);UnregisterClassW(L"UnrealWindow",instance);
            if(interactive){
                SetCursorPos(originalCursor.x,originalCursor.y);
                if(previous)SetForegroundWindow(previous);
            }
        });
        QVERIFY(wow && unreal);
        auto foreground=[&](HWND target){
            ShowWindow(target,SW_SHOWNOACTIVATE);
            if(!interactive){
                win.overlayForeground->observe(reinterpret_cast<WId>(target),
                    (target==wow || target==unreal)?reinterpret_cast<WId>(target):0);
                return;
            }
            // Windows may decline programmatic activation by a background test runner.
            // Click only the verified title bar of the test's own window.
            if(!SetForegroundWindow(target)){
                SetWindowPos(target,HWND_TOPMOST,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE);
                RECT rect{};QVERIFY(GetWindowRect(target,&rect));
                const POINT point{rect.left+65,rect.top+12};
                QCOMPARE(GetAncestor(WindowFromPoint(point),GA_ROOT),target);
                QVERIFY(SetCursorPos(point.x,point.y));
                INPUT click[2]{};click[0].type=click[1].type=INPUT_MOUSE;
                click[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;click[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
                QCOMPARE(SendInput(2,click,sizeof(INPUT)),2u);
                QTRY_VERIFY(GetForegroundWindow()==target);
                SetWindowPos(target,HWND_NOTOPMOST,0,0,0,0,SWP_NOACTIVATE|SWP_NOMOVE|SWP_NOSIZE);
            }
            QTRY_VERIFY(GetForegroundWindow()==target);
        };
        auto memorySample=[](const char* phase){
            PROCESS_MEMORY_COUNTERS_EX2 memory{};memory.cb=sizeof(memory);
            QVERIFY(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory)));
            qInfo()<<phase<<"privateWS"<<qulonglong(memory.PrivateWorkingSetSize);
        };
        memorySample("before");
        for(auto game:{wow,unreal,wow,unreal,wow}){
            foreground(game);
            QTRY_VERIFY(win.gameOverlay && win.gameOverlay->isVisible());
            memorySample("shown");
            QPointer<GameOverlay> old(win.gameOverlay.get());
            ShowWindow(game,SW_HIDE);
            foreground(reinterpret_cast<HWND>(win.winId()));
            QTRY_VERIFY(old.isNull() && !win.gameOverlay);
            win.updateLocalPerson();
            QVERIFY(!win.gameOverlay);
            memorySample("hidden");
        }
        win.overlayForeground->observe(reinterpret_cast<WId>(GetShellWindow()),0);
        QVERIFY(!win.gameOverlay);
        win.setCall(false);
        QVERIFY(!win.overlayForeground && !win.gameOverlay);
        memorySample("left");
    }
    void gameOverlayGameStartsDuringCall(){
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires Windows");
        QTemporaryDir dir;
        DesktopWindow win(dir.path(),true);
        // Cover any real game already running on the test monitor. The fixture
        // then starts the first visible game while this ordinary window keeps focus.
        win.show();
        const HWND ordinary=reinterpret_cast<HWND>(win.winId());
        MONITORINFO monitor{sizeof(monitor)};
        QVERIFY(GetMonitorInfoW(MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY),&monitor));
        const auto area=monitor.rcWork;
        QVERIFY(SetWindowPos(ordinary,HWND_TOPMOST,area.left,area.top,area.right-area.left,area.bottom-area.top,SWP_SHOWWINDOW));
        if(!SetForegroundWindow(ordinary) && GetForegroundWindow()!=ordinary){
            POINT point{area.left+120,area.top+18},previous{};
            QTRY_COMPARE(GetAncestor(WindowFromPoint(point),GA_ROOT),ordinary);
            QVERIFY(GetCursorPos(&previous));QVERIFY(SetCursorPos(point.x,point.y));
            auto restoreCursor=qScopeGuard([&]{SetCursorPos(previous.x,previous.y);});
            INPUT click[2]{};click[0].type=click[1].type=INPUT_MOUSE;
            click[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;click[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
            QCOMPARE(SendInput(2,click,sizeof(INPUT)),2u);
        }
        QTRY_COMPARE(GetForegroundWindow(),ordinary);
        QVERIFY(SetWindowPos(ordinary,HWND_NOTOPMOST,0,0,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_NOMOVE));
        win.inCall=true;win.callIdentity="solo";win.overlayLocalName="Player";
        win.overlayPrefs.enabled=true;
        win.syncGameOverlay();
        win.voiceControlTimer.start();
        const auto instance=GetModuleHandleW(nullptr);
        WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=instance;
        wc.lpszClassName=L"waApplication Window";
        QVERIFY(RegisterClassW(&wc));
        HWND game=CreateWindowW(wc.lpszClassName,L"Nimbo QA game",WS_POPUP,90,90,420,240,
                                nullptr,nullptr,instance,nullptr);
        auto cleanup=qScopeGuard([&]{
            if(game)DestroyWindow(game);
            UnregisterClassW(wc.lpszClassName,instance);
        });
        QVERIFY(game);
        // The game never asks for focus, even if the user switches ordinary apps.
        QVERIFY(SetWindowPos(game,HWND_TOPMOST,0,0,0,0,SWP_SHOWWINDOW|SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE));
        POINT sample{24,24};QVERIFY(ClientToScreen(game,&sample));
        QTRY_COMPARE(GetAncestor(WindowFromPoint(sample),GA_ROOT),game);
        const auto id=reinterpret_cast<WId>(game);
        QTRY_COMPARE_WITH_TIMEOUT(win.overlayForeground->gameWindow,id,4500);
        QVERIFY(win.gameOverlay && win.gameOverlay->isVisible());
        QVERIFY(GetForegroundWindow()!=game);
        QVERIFY(GetForegroundWindow()!=reinterpret_cast<HWND>(win.gameOverlay->winId()));
        QVERIFY(DestroyWindow(game));game=nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(win.overlayForeground->gameWindow!=id,4500);
        QVERIFY(!win.gameOverlay);
        win.setCall(false);QVERIFY(!win.overlayForeground && !win.gameOverlay);
    }
    void gameOverlayNicknameWidth(){
        QWidget parent;
        GameOverlay hud(parent);
        OverlayPreferences prefs; prefs.backgroundOpacity=70; prefs.opacity=100;
        hud.configure(prefs);
        QJsonObject local{{"identity","local"},{"name","he he"}};
        QJsonObject peer{{"identity","peer"},{"micKnown",true},{"mic",true}};
        auto nameWidth=[&](const QString& text){
            return 8+28+8+qCeil(QFontMetricsF(hud.font(),&hud).horizontalAdvance(text))+8;
        };
        auto showPeer=[&](QString name){peer["name"]=name;hud.setPeople(local,{peer});};
        const QString wide(25,'W');
        showPeer(wide);hud.show();
        QVERIFY(QTest::qWaitForWindowExposed(&hud));
        QCOMPARE(hud.width(),nameWidth(wide));
        showPeer(wide+"tail");QCOMPARE(hud.width(),nameWidth(wide+QChar(0x2026)));
        const QString graphemes=QString(24,'W')+QString::fromUtf8("👩‍💻");
        showPeer(graphemes);QCOMPARE(hud.width(),nameWidth(graphemes));
        showPeer(graphemes+"X");QCOMPARE(hud.width(),nameWidth(graphemes+QChar(0x2026)));
        QJsonArray crowd;
        for(int i=0;i<9;++i)crowd.append(QJsonObject{{"identity",QString::number(i)},{"name","A"}});
        crowd.append(peer);hud.setPeople(local,crowd);
        QCOMPARE(hud.width(),nameWidth("he he"));
        peer["speaking"]=true;
        crowd.replace(crowd.size()-1,peer);hud.setPeople(local,crowd);
        QCOMPARE(hud.width(),nameWidth(graphemes+QChar(0x2026)));
        const QString shortName=QString::fromUtf8("Десигнер");
        showPeer(shortName);QCOMPARE(hud.width(),nameWidth(shortName));
        auto microphone=[&](){
            const auto image=hud.grab().toImage();
            const qreal dpr=image.devicePixelRatio();
            return image.copy(qRound(23*dpr),qRound(59*dpr),qRound(15*dpr),qRound(15*dpr));
        };
        const auto openMic=microphone();
        peer["mic"]=false;hud.setPeople(local,{peer});
        const auto mutedMic=microphone();
        QVERIFY(mutedMic!=openMic);
        peer["micKnown"]=false;hud.setPeople(local,{peer});
        const auto unknownMic=microphone();
        QCOMPARE(unknownMic,openMic);
        peer["micKnown"]=true;hud.setPeople(local,{peer});QCOMPARE(microphone(),mutedMic);
        local["micKnown"]=true;local["mic"]=true;hud.setPeople(local,{peer});
        if(const auto shot=qEnvironmentVariable("NIMBO_QA_OVERLAY_NAMES");!shot.isEmpty()){
            ServerApi api;QHash<QString,QPixmap> portraits;
            hud.syncPortraits(&portraits,api);
            QVERIFY(hud.grab().save(shot));
        }
        hud.setPeople(local,{});QCOMPARE(hud.width(),nameWidth("he he"));
    }
    void gameOverlayLifecycle(){
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        UiText::setLanguage("ru");
        DesktopWindow win(dir.path(),true);
        UiText::setLanguage("ru");
        win.openView("overlay");
        auto* nav=win.findChild<QWidget*>("settingsNavPanel");
        QVERIFY(nav);
        auto tabIcon=[nav]{
            for(auto* button:nav->findChildren<QPushButton*>())
                if(button->text()==UiText::GameOverlay())return button->icon().pixmap(19,19);
            return QPixmap{};
        }();
        QVERIFY(!tabIcon.isNull());
        QCOMPARE(tabIcon.toImage(),Ui::icon("screen").pixmap(19,19).toImage());
        QVERIFY(tabIcon.toImage()!=Ui::icon("game").pixmap(19,19).toImage());
        QWidget settings;
        QVBoxLayout layout(&settings);
        win.renderOverlaySettings(&layout);
        auto* enabled=settings.findChild<QCheckBox*>();
        QVERIFY(enabled && !enabled->isChecked());
        auto hasTitle=[&](QString title){for(auto* l:settings.findChildren<QLabel*>())if(l->text()==title)return true;return false;};
        // Exercise widget layout even on offscreen CI. The native focus transition
        // is exercised independently by gameOverlayForegroundSwitch.
        auto selectSurface=[&](bool game){
            QVERIFY(win.overlayForeground);
            win.overlayForeground->window=win.winId();
            win.overlayForeground->game=game;
            win.syncGameOverlay();
        };
        QVERIFY(hasTitle(UiText::EnableGameOverlay()));
        enabled->setChecked(true);
        selectSurface(false);
        QVERIFY(hasTitle(UiText::DisableGameOverlay()));
        QVERIFY(win.gameOverlay && win.previewingOverlay);
        auto* slider=settings.findChild<QSlider*>("opacity");
        QVERIFY(slider);QCOMPARE(slider->minimum(),10);QCOMPARE(slider->maximum(),100);
        auto* background=settings.findChild<QSlider*>("backgroundOpacity");QVERIFY(background);
        QCOMPARE(background->minimum(),0);QCOMPARE(background->maximum(),100);QCOMPARE(background->value(),0);
        for(int width:{320,640}){
            settings.resize(width,550);layout.setGeometry(settings.rect());
            QCOMPARE(slider->y(),background->y());
            QCOMPARE(background->x()-slider->geometry().right()-1,16);
            QVERIFY(qAbs(slider->width()-background->width())<=1);
            for(auto* label:settings.findChildren<QLabel*>()){
                if(label->buddy()!=slider && label->buddy()!=background)continue;
                QVERIFY(label->height()>=label->heightForWidth(label->width()));
                QVERIFY(label->geometry().bottom()<slider->y());
            }
        }
        slider->setValue(10);
        auto* preview=settings.findChild<QPushButton*>();QVERIFY(preview);QCOMPARE(preview->text(),UiText::StopOverlayPreview());
        QVERIFY(win.gameOverlay && !win.inCall);
        auto samplePixel=[&](int x,int y){
            auto image=win.gameOverlay->grab().toImage();
            return image.pixelColor(qRound(x*image.devicePixelRatio()),qRound(y*image.devicePixelRatio()));
        };
        const auto faceAlpha=samplePixel(18,22).alpha();
        // The raster painter rounds constant opacity down during pixmap blending.
        QVERIFY2(qAbs(faceAlpha-26)<=2,qPrintable(QString::number(faceAlpha)));
        QCOMPARE(samplePixel(36,22).alpha(),0);
        background->setValue(50);
        QVERIFY(qAbs(samplePixel(36,22).alpha()-127)<=1);
        slider->setValue(100);
        QVERIFY(qAbs(samplePixel(36,22).alpha()-127)<=1);QCOMPARE(samplePixel(18,22).alpha(),255);
        background->setValue(100);QCOMPARE(samplePixel(36,22),QColor("#101010"));
        QCOMPARE(samplePixel(0,0).alpha(),0);
        background->setValue(0);
        preview->click();QVERIFY(!win.gameOverlay);QCOMPARE(preview->text(),UiText::TestGameOverlay());
        preview->click();selectSurface(false);QVERIFY(win.gameOverlay);win.openView("general");QVERIFY(!win.gameOverlay);
        slider->setValue(100);
        win.overlayLocalName="Local";
        win.api.server=QUrl("http://origin");
        QPixmap testPhoto(80,80);testPhoto.fill(QColor("#f43daa"));
        win.avatars.insert("self",testPhoto);
        win.callIdentity="self";
        win.callOrigin="http://origin";
        win.inCall=true;
        QWidget game(nullptr,Qt::FramelessWindowHint);
        game.setStyleSheet("background:#273951");
        game.setGeometry(QGuiApplication::primaryScreen()->availableGeometry());
        game.show(); game.raise(); game.activateWindow();
        QVERIFY(QTest::qWaitForWindowExposed(&game));
        const auto foreground=GetForegroundWindow();
        win.syncGameOverlay();
        selectSurface(true);
        QVERIFY(win.gameOverlay);
        auto* hud=win.gameOverlay.get();
        QVERIFY(QTest::qWaitForWindowExposed(hud));
        if (QGuiApplication::platformName()=="windows"){
            QCOMPARE(GetForegroundWindow(),foreground);
            const auto handle=reinterpret_cast<HWND>(hud->winId());
            const auto styles=GetWindowLongPtr(handle,GWL_EXSTYLE);
            QVERIFY(styles & WS_EX_TOPMOST);
            QVERIFY(styles & WS_EX_TRANSPARENT);
            RECT bounds{};QVERIFY(GetWindowRect(handle,&bounds));
            const auto scale=GetDpiForWindow(handle)/96.;
            POINT pt{bounds.left+qRound(18*scale),bounds.top+qRound(22*scale)};
            QCOMPARE(GetAncestor(WindowFromPoint(pt),GA_ROOT),reinterpret_cast<HWND>(game.winId()));
        }
        QCOMPARE(hud->windowOpacity(),1.);
        const int solo=hud->height();
        win.updateCallRoster({});
        // Browsing a different server must preserve the ongoing call's portrait.
        win.api.server=QUrl("http://elsewhere");
        QJsonObject peer{{"identity","peer"},{"name","Remote"},{"mic",true},{"micKnown",true}};
        win.updateCallRoster({peer});
        QVERIFY(hud->height()>solo);
        auto quiet=hud->grab().toImage();
        const auto scale=quiet.devicePixelRatio();
        auto localPixel=quiet.pixelColor(qRound(18*scale),qRound(22*scale));
        QVERIFY(localPixel.red()>160 && localPixel.red()<185 && localPixel.green()<55 && localPixel.blue()>110);
        QCOMPARE(localPixel.alpha(),255);
        QCOMPARE(quiet.pixelColor(qRound(36*scale),qRound(4*scale)).alpha(),0);
        peer["speaking"]=true;
        win.updateCallRoster({peer});
        auto speaking=hud->grab().toImage();
        QPoint sample(qRound(18*scale),qRound(51*scale));
        QCOMPARE(speaking.pixelColor(sample).alpha(),quiet.pixelColor(sample).alpha());
        QVERIFY(speaking.pixelColor(sample).lightness()>quiet.pixelColor(sample).lightness());
        const auto previewPath=qEnvironmentVariable("NIMBO_QA_OVERLAY_PREVIEW");
        if (!previewPath.isEmpty()){
            background->setValue(55);
            auto local=win.localPerson();local["name"]="Mira";
            peer["name"]="Alex";
            const QJsonObject third{{"identity","third"},{"name","Sasha"}};
            QPixmap photo(QCoreApplication::applicationDirPath()+"/assets/room-preview.png");
            QVERIFY(!photo.isNull());
            QHash<QString,QPixmap> samples{{"self",photo.copy(0,0,photo.width()/2,photo.height())}};
            hud->setPeople(local,{peer,third});
            hud->syncPortraits(&samples,win.callStateApi);
            QVERIFY(hud->grab().save(previewPath));
        }
        win.updateCallRoster({});
        QCOMPARE(hud->height(),solo);
        auto* placement=settings.findChild<QWidget*>("overlayPlacement");
        QVERIFY(placement);
        QTest::mouseClick(placement,Qt::LeftButton,{},placement->rect().bottomRight()-QPoint(2,2));
        QCOMPARE(win.overlayPrefs.position,QPoint(100,100));
        const auto available=hud->screen()->availableGeometry();
        QCOMPARE(hud->geometry().bottomRight(),available.bottomRight()-QPoint(8,8));
        auto nameWidth=[hud](const QString& text){
            return 8+28+8+qCeil(QFontMetricsF(hud->font(),hud).horizontalAdvance(text))+8;
        };
        QCOMPARE(hud->width(),nameWidth("Local"));
        QCOMPARE(hud->height(),8+28+8);
        win.overlayLocalName=QString(100,'W');win.syncGameOverlay();
        QCOMPARE(hud->width(),nameWidth(QString(25,'W')+QChar(0x2026)));
        QCOMPARE(hud->geometry().right(),available.right()-8);
        background->setValue(43);
        QTest::keyClick(placement,Qt::Key_Left);
        QCOMPARE(win.overlayPrefs.position,QPoint(95,100));
        QPointer<QWidget> old=hud;
        enabled->setChecked(false); QVERIFY(old.isNull());
        enabled->setChecked(true);selectSurface(true);QVERIFY(win.gameOverlay);
        win.setCall(false); QVERIFY(!win.gameOverlay);
        DesktopWindow reopened(dir.path(),true);
        QCOMPARE(reopened.overlayPrefs.position,QPoint(95,100));
        QCOMPARE(reopened.overlayPrefs.opacity,100);
        QCOMPARE(reopened.overlayPrefs.backgroundOpacity,43);
        QVERIFY(reopened.overlayPrefs.enabled && !reopened.gameOverlay);
    }
    void ownerUpdateFindsNewServerAfterLeavingSettings(){
        QTcpServer service;QVERIFY(service.listen(QHostAddress::LocalHost));
        bool checked=false,installed=false;
        int acceptances=0;
        connect(&service,&QTcpServer::newConnection,&service,[&]{
            auto* socket=service.nextPendingConnection();
            connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket]{
                auto request=socket->peek(socket->bytesAvailable());
                const auto end=request.indexOf("\r\n\r\n");
                if(end<0)return;
                const auto path=request.split(' ').value(1);
                QJsonObject state{{"installed","server-v1.0.0"},{"phase","current"}};
                if(path=="/api/server-update/check"){
                    checked=true;state["phase"]="checking";
                }else if(path=="/api/server-update" && request.startsWith("POST ")){
                    const auto body=QJsonDocument::fromJson(request.mid(end+4)).object();
                    if(body.isEmpty())return;
                    QCOMPARE(body["tag"].toString(),QString("server-v1.0.1"));
                    QVERIFY(checked);installed=true;++acceptances;state["phase"]="queued";
                }else if(checked && path=="/api/server-update"){
                    state["phase"]="available";state["available"]="server-v1.0.1";state["canInstall"]=true;
                }
                socket->readAll();
                const auto payload=QJsonDocument(state).toJson(QJsonDocument::Compact);
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(payload.size())+"\r\n\r\n"+payload);
                socket->disconnectFromHost();
            });
        });
        QTemporaryDir profile; DesktopWindow win(profile.path(),true);
        win.api.server=QUrl(QString("http://127.0.0.1:%1").arg(service.serverPort()));
        stageBadLocalRelease(win);
        QWidget viewport;
        auto* panel=new ServerUpdatesPanel(win.api,*win.updates,true,&viewport,{},[](auto){return QString();},[](auto,auto){});
        for(auto* button:panel->findChildren<QPushButton*>())if(button->text()==UiText::Update())button->click();
        QVERIFY(win.updates->coordinating());
        delete panel;
        win.api.reset();win.api.server=QUrl("http://127.0.0.1:1");
        QTRY_VERIFY(installed);
        QTRY_COMPARE(win.updates->message,UiText::Id::TheReleaseChecksumDoesNotMatch);
        QCOMPARE(acceptances,1);
    }
    void updateSurvivesSettingsAndCall_data(){
        QTest::addColumn<bool>("disconnectFirst");
        QTest::newRow("continuous")<<false;
        QTest::newRow("connection-interrupted")<<true;
    }
    void updateSurvivesSettingsAndCall(){
        QFETCH(bool,disconnectFirst);
        QTcpServer source;QVERIFY(source.listen(QHostAddress::LocalHost));
        int requests=0;
        connect(&source,&QTcpServer::newConnection,&source,[&]{
            auto* socket=source.nextPendingConnection();
            connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket]{
                if(socket->property("started").toBool()){socket->readAll();return;}
                socket->readAll();socket->setProperty("started",true);++requests;
                socket->setProperty("disconnectFirst",disconnectFirst && requests==1);
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1048576\r\nConnection: close\r\n\r\n");
                auto* chunks=new QTimer(socket);chunks->setInterval(100);
                connect(chunks,&QTimer::timeout,socket,[socket,chunks]{
                    socket->write(QByteArray(65536,'x'));
                    const int n=socket->property("chunks").toInt()+1;socket->setProperty("chunks",n);
                    if(n==3 && socket->property("disconnectFirst").toBool()){chunks->stop();socket->disconnectFromHost();return;}
                    if(n==16){chunks->stop();socket->disconnectFromHost();}
                });chunks->start();
            });
        });
        QTemporaryDir profile;DesktopWindow win(profile.path(),true);win.inCall=true;
        auto* update=win.updates;update->asset=QUrl(QString("http://127.0.0.1:%1/client.zip").arg(source.serverPort()));
        update->version="9.9.9";update->expected=1048576;update->digest=QString(64,'0');
        QWidget viewport;
        auto panel=[&]{return new ServerUpdatesPanel(win.api,*update,false,&viewport,{},[](const QJsonObject&){return QString();},[](const QString&,const QString&){});};
        auto* first=panel();
        for(auto* button:first->findChildren<QPushButton*>())if(button->text()==UiText::Update())button->click();
        QVERIFY(update->active());
        QTRY_VERIFY(update->downloadedBytes()>0);
        QVERIFY(first->findChild<QProgressBar*>("desktopUpdateProgressBar")->value()>0);
        delete first;
        const auto before=update->downloadedBytes();QTRY_VERIFY(update->downloadedBytes()>before);
        auto* reopened=panel();QVERIFY(!reopened->findChild<QWidget*>("desktopUpdateProgress")->isHidden());
        QVERIFY(reopened->findChild<QProgressBar*>("desktopUpdateProgressBar")->value()>0);
        if(const auto out=qEnvironmentVariable("NIMBO_UPDATE_SHOTS");!out.isEmpty() && !disconnectFirst){
            reopened->setStyleSheet(win.styleSheet());reopened->resize(620,210);reopened->show();QTest::qWait(100);
            QVERIFY(reopened->grab().save(out+"/update-progress-ru.png"));
            delete reopened;UiText::setLanguage("en");reopened=panel();reopened->setStyleSheet(win.styleSheet());reopened->resize(620,210);reopened->show();
            QVERIFY(reopened->grab().save(out+"/update-progress-en.png"));UiText::setLanguage("ru");
        }
        win.api.reset();win.api.server=QUrl("http://127.0.0.1:1");
        QTRY_VERIFY_WITH_TIMEOUT(!update->active(),7000);QCOMPARE(requests,disconnectFirst?2:1);
        QCOMPARE(update->received,qint64(1048576));QCOMPARE(update->message,UiText::Id::TheReleaseChecksumDoesNotMatch);
        QVERIFY(reopened->findChild<QWidget*>("desktopUpdateProgress")->isHidden());
        delete reopened;win.inCall=false;
    }
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::Russian)); }

    void interfaceLanguage() {
        QCOMPARE(UiText::resolveLanguage({}, {"ru-RU"}), "ru");
        QCOMPARE(UiText::resolveLanguage({}, {"de-DE","en-GB"}), "en");
        QCOMPARE(UiText::resolveLanguage("en", {"ru-RU"}), "en");
        QCOMPARE(UiText::resolveLanguage("invalid", {"de-DE"}), "en");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString name=QStringLiteral("Общие");
        {
            DesktopWindow win(directory.path());
            win.profile={{"format","nimbo-profile"},{"version",1},{"name",name},{"servers",QJsonArray{}}};
            win.nickname->setText(name);
            win.pages->setCurrentIndex(1);
            win.openView("general");
            auto* selector=win.findChild<QComboBox*>("profileLanguage");
            QVERIFY(selector);
            selector->setCurrentIndex(selector->findData("en"));
            QTRY_COMPARE(win.backButton->text(),QStringLiteral("Back to room"));
            QTRY_VERIFY(win.title->text().contains("General"));
            QCOMPARE(win.nickname->text(),name);
            QCOMPARE(win.profile["language"].toString(),"en");
            const int initialWidgets=win.findChildren<QWidget*>().size();
            for(int round=0;round<10;++round){
                for(const QString code:{"ru","en"}){
                    QPointer<QComboBox> previous=win.findChild<QComboBox*>("profileLanguage");
                    QVERIFY(previous);
                    previous->setCurrentIndex(previous->findData(code));
                    QCOMPARE(win.findChild<QComboBox*>("profileLanguage"),previous.data());
                    QCOMPARE(UiText::locale().language(),code=="ru"?QLocale::Russian:QLocale::English);
                    QCOMPARE(win.nickname->text(),name);
                }
            }
            QVERIFY(win.findChildren<QWidget*>().size()<=initialWidgets);
            const auto recovered=DesktopProfile::open(DesktopProfile::seal(win.profile,"language-qa"),"language-qa");
            QCOMPARE(recovered["language"].toString(),"en");
            QCOMPARE(recovered["name"].toString(),name);
            QCOMPARE(win.compose->placeholderText(),QStringLiteral("Write a message… @ to mention"));
            win.self["role"]="owner";
            for(const auto& tab:QList<QPair<QString,QString>>{
                    {"audio","Sound"},{"video","Video"},{"channels","Channels"},
                    {"roles","Members and roles"},{"keys","Keyboard shortcuts"},{"general","General"}}){
                win.openView(tab.first);
                QVERIFY2(win.title->accessibleName().contains(tab.second),qPrintable(tab.first));
                if(tab.first=="keys"){
                    bool microphone=false;
                    for(auto* label:win.detailPage->findChildren<QLabel*>())
                        if(label->isVisibleTo(win.detailPage) && label->text()=="Microphone")microphone=true;
                    QVERIFY(microphone);
                }
            }
        }
        {
            DesktopWindow win(directory.path());
            QCOMPARE(win.profile["language"].toString(),"en");
            QCOMPARE(win.loginButton->text(),"Sign in to Nimbo");
            win.pages->setCurrentIndex(1);
            win.openView("general");
            auto* selector=win.findChild<QComboBox*>("profileLanguage");
            QVERIFY(selector);
            QCOMPARE(selector->currentData().toString(),"en");
            selector->setCurrentIndex(selector->findData("system"));
            QTRY_VERIFY(win.title->text().contains(QStringLiteral("Общие")));
            QCOMPARE(win.nickname->text(),name);
            QCOMPARE(win.backButton->text(),QStringLiteral("К комнате"));
        }
    }

    void unreadUpdates(){
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QUrl origin("http://127.0.0.1:1");
        {
            DesktopWindow win(directory.path());
            win.profile={{"format","nimbo-profile"},{"version",1},{"name","Tester"},{"servers",QJsonArray{}}};
            win.saveLocal();
            win.self["role"]="owner";win.api.server=origin;
            win.syncUpdateContext();
            win.recordServerOffer({{"phase","available"},{"available","server-v2"},{"installed","server-v1"}});
            win.updates->version="1.0.0";win.updates->asset=QUrl("https://example.invalid/one");
            win.updates->refresh();
            QVERIFY(!win.settingsUpdateDot->isHidden());
            win.pages->setCurrentIndex(1);
            win.resize(1060,600);win.show();win.activateWindow();
            win.openView("general");
            auto* dot=win.detailPage->findChild<QLabel*>("availableUpdateDot");
            auto* scroll=win.detailPage->findChild<QScrollArea*>("settingsScroll");
            QVERIFY(dot && scroll);
            auto* section=win.detailPage->findChild<QWidget*>("settingsSection");
            auto* layout=qobject_cast<QBoxLayout*>(section->layout());
            // The unconfigured fixture has no storage stats. Fill the space occupied on a live owner server.
            layout->insertSpacing(0,700);
            scroll->verticalScrollBar()->setValue(0);
            QTest::qWait(100);
            QVERIFY(!scroll->viewport()->rect().contains(dot->mapTo(scroll->viewport(),dot->rect().center())));
            QVERIFY(!dot->isHidden());
            QVERIFY(!win.settingsUpdateDot->isHidden());
            auto colorAt=[](QWidget* widget,QPoint point){
                const auto image=widget->grab().toImage();
                return image.pixelColor(point*image.devicePixelRatio());
            };
            const QPoint badgeCenter=win.settingsUpdateDot->geometry().center();
            QCOMPARE(colorAt(win.settingsButton,badgeCenter),QColor("#64aaf0"));
            scroll->ensureWidgetVisible(dot);
            QTRY_VERIFY(win.settingsUpdateDot->isHidden());
            QVERIFY(!dot->isHidden());
            auto* heading=dot->parentWidget();
            QCOMPARE(colorAt(heading,dot->geometry().center()),QColor("#64aaf0"));
            QVERIFY(colorAt(win.settingsButton,badgeCenter)!=QColor("#64aaf0"));
            win.openView("room");
            win.updates->version="1.0.1";win.updates->refresh();
            QVERIFY(!win.settingsUpdateDot->isHidden());
        }
        {
            DesktopWindow win(directory.path());
            win.self["role"]="owner";win.api.server=origin;win.syncUpdateContext();
            win.recordServerOffer({{"phase","available"},{"available","server-v2"}});
            win.updates->version="1.0.0";win.updates->asset=origin;win.updates->refresh();
            QVERIFY(win.settingsUpdateDot->isHidden());
            win.recordServerOffer({{"phase","available"},{"available","server-v3"}});
            QVERIFY(!win.settingsUpdateDot->isHidden());
            win.recordServerOffer({{"phase","current"},{"installed","server-v3"}});
            QVERIFY(win.serverOffer.isEmpty());
            QVERIFY(win.settingsUpdateDot->isHidden());
            win.recordServerOffer({{"phase","available"},{"available","server-v4"}});
            win.self["role"]="member";win.syncUpdateContext();
            QVERIFY(win.settingsUpdateDot->isHidden());
            win.updates->asset.clear();win.updates->refresh();
            win.pages->setCurrentIndex(1);win.openView("general");
            QVERIFY(win.detailPage->findChild<QLabel*>("availableUpdateDot")->isHidden());
        }
    }

    void releaseManifest(){
        DesktopRelease release;
        QJsonObject valid{{"schema",1},{"platform","windows-x64"},{"version","0.3.24"},{"size",1234},{"sha256",QString(64,'a')}};
        QVERIFY(release.read(valid));
        QCOMPARE(release.archive().toString(),QStringLiteral("https://github.com/DiabloEN/Nimbo/releases/download/desktop-v0.3.24/Nimbo-Desktop-0.3.24-portable.zip"));
        for(const auto& version:{"web-0.4.4-67","../test","0.3.24-beta","0.3.24.1"}){
            auto bad=valid;bad["version"]=version;QVERIFY(!release.read(bad));
        }
        for(const auto& key:{"schema","platform","size","sha256"}){auto bad=valid;bad.remove(key);QVERIFY(!release.read(bad));}
    }
    void voicePlaybackLevels(){
        const int16_t left[]={12000,0},right[]={0,12000};
        QCOMPARE(AudioPcm::monoSample(left,2),int16_t(6000));
        QCOMPARE(AudioPcm::monoSample(right,2),int16_t(6000));
        for(auto [percent,gain]:{std::pair{0,0.f},{50,1.f},{100,2.f},{150,4.f},{200,8.f}}){
            AudioPcm::VoiceLevel level;
            QCOMPARE(AudioPcm::voiceGain(percent),gain);
            QCOMPARE(level.apply(.01f,gain),.01f*gain);
        }
        AudioPcm::VoiceLevel loud;
        float out=0;for(int i=0;i<4800;++i)out=loud.apply(.9f,8);
        QVERIFY(out>.70f && out<.81f);
    }
    void richChatDraft(){
        MessageInput editor;
        const QString text=QStringLiteral("ж😀я\n* пункт");
        editor.setDraft(text,"1332044");
        QCOMPARE(editor.formatMask(),QString("1332044"));
        editor.selectAll();editor.copy();
        MessageInput pasted;pasted.paste();
        QCOMPARE(pasted.draftText(),text);QCOMPARE(pasted.formatMask(),editor.formatMask());
        pasted.setDraft("plain",{});QVERIFY(pasted.formatMask().isEmpty());
        pasted.setDraft(QString(8100,'a'),QString(8100,'1'));QCOMPARE(pasted.formatMask().size(),8000);
        pasted.setDraft("*",{});QTest::keyClick(&pasted,Qt::Key_Space);QTest::keyClicks(&pasted,"one");
        QTest::keyClick(&pasted,Qt::Key_Return,Qt::ShiftModifier);QTest::keyClicks(&pasted,"two");
        QCOMPARE(pasted.toPlainText(),QString("• one\n• two"));QCOMPARE(pasted.draftText(),QString("* one\n* two"));QCOMPARE(pasted.formatMask(),QString("44000044"));
        pasted.setDraft("1.",{});QTest::keyClick(&pasted,Qt::Key_Space);QTest::keyClicks(&pasted,"one");
        QTest::keyClick(&pasted,Qt::Key_Return,Qt::ShiftModifier);
        QCOMPARE(pasted.draftText(),QString("1. one\n2. "));
        QTest::keyClick(&pasted,Qt::Key_Return,Qt::ShiftModifier);
        QCOMPARE(pasted.draftText(),QString("1. one\n"));
    }
    void chatSelectionSurvivesRefresh(){
        QTemporaryDir profile;
        DesktopWindow win(profile.path());win.resize(1000,720);win.show();
        win.pages->setCurrentIndex(1);win.messages->show();
        const QString url="https://example.com/long-link";
        win.lastMessages={QJsonObject{{"id","one"},{"name","User"},{"text",url}}};
        win.updateMessageRows();QCoreApplication::processEvents();
        QPointer<QTextBrowser> body=win.messages->findChild<QTextBrowser*>("messageBody");QVERIFY(body);
        const QPoint start(4,body->height()/2),end(80,start.y());
        QTest::mousePress(body->viewport(),Qt::LeftButton,{},start);QTest::mouseMove(body->viewport(),end);
        win.lastMessages.append(QJsonObject{{"id","two"},{"name","User"},{"text","next"}});
        win.updateMessageRows();QVERIFY(body);QTest::mouseRelease(body->viewport(),Qt::LeftButton,{},end);
        const auto selection=body->textCursor().selectedText();QVERIFY(!selection.isEmpty() && selection!=url && url.contains(selection));
        win.updateMessageRows();QCOMPARE(body->textCursor().selectedText(),selection);
        QTest::keyClick(body,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QApplication::clipboard()->text(),selection);
        for(int i=0;i<35;++i)win.lastMessages.append(QJsonObject{{"id",QString::number(i)},{"text","hello"}});
        win.updateMessageRows();win.messages->scrollToBottom();auto* bar=win.messages->verticalScrollBar();
        QVERIFY(bar->maximum()>0);
        auto* last=win.messages->itemWidget(win.messages->item(win.messages->count()-1));
        last->layout()->addWidget(new QLabel(QString("more\n").repeated(10)));win.relayoutChat();
        QCOMPARE(bar->value(),bar->maximum());
    }
    void linkCover(){
        QTcpServer server;QVERIFY(server.listen(QHostAddress::LocalHost));
        QImage image(320,180,QImage::Format_RGB32);image.fill(QColor("#2468ae"));
        QBuffer png;png.open(QIODevice::WriteOnly);QVERIFY(image.save(&png,"PNG"));
        const QByteArray payload=QJsonDocument(QJsonObject{{"title","Проверка обложки"},{"image","data:image/png;base64,"+QString::fromLatin1(png.data().toBase64())}}).toJson();
        int requests=0;
        connect(&server,&QTcpServer::newConnection,&server,[&]{
            auto* socket=server.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket]{
                socket->readAll();++requests;
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(payload.size())+"\r\n\r\n"+payload);socket->disconnectFromHost();
            });
        });
        ServerApi api;api.server=QUrl("http://127.0.0.1:"+QString::number(server.serverPort()));
        QWidget host;auto* layout=new QVBoxLayout(&host);host.resize(500,280);
        auto* card=new LinkCard(api,"room","message",LinkCard::firstLink("https://youtu.be/umogLehRxgc"),[]{});
        card->attach(layout);host.show();
        QTRY_VERIFY(card->accessibleName().contains("Проверка обложки"));
        QCOMPARE(card->size(),QSize(420,236));auto shot=card->grab().toImage().scaled(card->size());
        QCOMPARE(shot.pixelColor(60,170),image.pixelColor(30,100));
        QVERIFY(shot.pixelColor(195,118)!=image.pixelColor(30,100));
        QWidget staging;card->detach(&staging);card->attach(layout);QCoreApplication::processEvents();
        QCOMPARE(requests,1);QVERIFY(!card->findChild<QWidget*>());
        delete card;
        card=new LinkCard(api,"room","message",LinkCard::firstLink("https://youtu.be/umogLehRxgc"),[]{});
        card->attach(layout);
        QVERIFY(card->accessibleName().contains("Проверка обложки"));
        QCOMPARE(card->grab().toImage().scaled(card->size()).pixelColor(60,170),image.pixelColor(30,100));
        QCOMPARE(requests,1);
        if(qEnvironmentVariableIsSet("NIMBO_QA_ONLINE_YOUTUBE")){
            qInfo()<<"Online YouTube check begins";
            QTest::mouseClick(card,Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(card->findChild<QWidget*>(),4000);
            auto* player=static_cast<YoutubeSurface*>(card->findChild<QWidget*>());
            QPointer<YoutubeSurface> playing(player);
            QTRY_VERIFY_WITH_TIMEOUT(playing && playing->accessibleName()=="Видео YouTube воспроизводится",35000);
            HANDLE process=OpenProcess(SYNCHRONIZE,FALSE,playing->browserProcessId());QVERIFY(process);
            host.hide();QVERIFY(playing.isNull());
            QTRY_COMPARE_WITH_TIMEOUT(WaitForSingleObject(process,0),DWORD(WAIT_OBJECT_0),12000);CloseHandle(process);
        }
    }
    void youtubePauseReleasesRuntime(){
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires Windows compositor");
        QTemporaryDir fixture;QVERIFY(fixture.isValid());
        QFile shipped(QCoreApplication::applicationDirPath()+"/assets/player/video.html");
        QVERIFY(shipped.open(QIODevice::ReadOnly));QByteArray html=shipped.readAll();
        const QByteArray script="https://www.youtube.com/iframe_api";QVERIFY(html.contains(script));html.replace(script,"fixture.js");
        html.replace("'https://www.youtube-nocookie.com/embed/' + id + '?' + query","'about:blank'");
        QFile page(fixture.filePath("video.html"));QVERIFY(page.open(QIODevice::WriteOnly));page.write(html);page.close();
        QFile stub(fixture.filePath("fixture.js"));QVERIFY(stub.open(QIODevice::WriteOnly));
        stub.write("window.YT={PlayerState:{PLAYING:1,PAUSED:2},Player:class{constructor(_,o){"
                   "const frame=document.getElementById('player');"
                   "if(document.documentElement.scrollWidth!==innerWidth || document.documentElement.scrollHeight!==innerHeight || frame.offsetWidth!==innerWidth || frame.offsetHeight!==innerHeight || !frame.allow.includes('autoplay')){o.events.onError();return;}"
                   "document.body.style.background='#2468ae';frame.style.opacity=0;"
                   "o.events.onReady({target:{seekTo(t){if(t!==5)o.events.onError()},playVideo(){o.events.onStateChange({data:1});setTimeout(()=>o.events.onStateChange({data:2,target:{getCurrentTime:()=>12.8}}),3300)}}});"
                   "}}};onYouTubeIframeAPIReady();");stub.close();
        QScrollArea area;area.resize(560,375);auto* content=new QWidget;content->resize(500,1300);
        area.setWidget(content);QWidget card(content);card.setGeometry(12,70,420,236);area.show();
        auto* player=new YoutubeSurface(&card,"umogLehRxgc",5000,fixture.path());
        player->setGeometry(card.rect());int position=-1;QString error;QImage paused;
        player->finished=[&](int ms,QString e,QImage frame){position=ms;error=e;paused=frame;};
        QTRY_VERIFY_WITH_TIMEOUT(player->browserProcessId() || !error.isEmpty(),12000);
        QVERIFY2(error.isEmpty(),qPrintable(error));
        HANDLE process=OpenProcess(SYNCHRONIZE,FALSE,player->browserProcessId());QVERIFY(process);
        auto* host=area.findChild<QWidget*>("youtubeViewportHost",Qt::FindDirectChildrenOnly);QVERIFY(host);
        QTRY_VERIFY_WITH_TIMEOUT(host->isVisible(),8000);
        const HWND hwnd=reinterpret_cast<HWND>(host->winId());
        auto checkBounds=[&](int offset){
            area.verticalScrollBar()->setValue(offset);
            const QRect expected=QRect(player->mapTo(area.viewport(),QPoint()),player->size()).intersected(area.viewport()->rect());
            QCOMPARE(bool(IsWindowVisible(hwnd)),!expected.isEmpty());
            if(!expected.isEmpty()){
                RECT native{};QVERIFY(GetWindowRect(hwnd,&native));
                const auto global=area.viewport()->mapToGlobal(expected.topLeft());
                const auto root=area.viewport()->window();
                const auto relative=root->mapFromGlobal(global);
                POINT base{};ClientToScreen(reinterpret_cast<HWND>(root->winId()),&base);
                const auto dpr=host->devicePixelRatioF();
                QVERIFY(qAbs(native.left-base.x-qRound(relative.x()*dpr))<=1);
                QVERIFY(qAbs(native.top-base.y-qRound(relative.y()*dpr))<=1);
                QVERIFY(qAbs(native.bottom-native.top-qRound(expected.height()*dpr))<=1);
            }
        };
        checkBounds(0);checkBounds(145);checkBounds(550);checkBounds(0);
        QElapsedTimer elapsed;elapsed.start();QList<qint64> gaps;QTimer tick;tick.setTimerType(Qt::PreciseTimer);
        connect(&tick,&QTimer::timeout,&area,[&]{gaps<<elapsed.restart();area.verticalScrollBar()->setValue((gaps.size()*4)%290);});
        QEventLoop loop;tick.start(16);QTimer::singleShot(1200,&loop,&QEventLoop::quit);loop.exec();tick.stop();
        QVERIFY(gaps.size()>5);std::sort(gaps.begin(),gaps.end());qInfo()<<"Inline WebView scroll: timer intervals (ms) p95/max"<<gaps[gaps.size()*95/100]<<gaps.back()<<"screen Hz (Qt)"<<area.screen()->refreshRate();
        checkBounds(0);
        QTRY_COMPARE_WITH_TIMEOUT(position,12800,10000);QVERIFY(!paused.isNull());
        QCOMPARE(paused.pixelColor(paused.rect().center()),QColor("#2468ae"));delete player;
        QTRY_COMPARE_WITH_TIMEOUT(WaitForSingleObject(process,0),DWORD(WAIT_OBJECT_0),12000);CloseHandle(process);
    }
    void invitationListOrder(){
        ServerApi api;
        api.server=QUrl("https://chat.example");
        const auto entry=[](QString id,qint64 created,qint64 expires=0){
            return QJsonObject{{"id",id},{"code",id},{"createdAt",created},{"expiresAt",expires}};
        };
        const QJsonArray data={entry("legacy",0),entry("first",1000),entry("second",1000),
                               entry("newest",2000),entry("expired",3000,4000)};
        InvitationSettings settings(api,data,[]{});
        auto* list=settings.findChild<QScrollArea*>()->widget()->layout();
        const QStringList expected={"newest","second","first","legacy"};
        QCOMPARE(list->count(),expected.size());
        for(int i=0;i<expected.size();++i){
            auto* card=list->itemAt(i)->widget();
            const auto* link=card->findChild<QLineEdit*>("inviteLink");QVERIFY(link);
            QCOMPARE(link->text(),ServerLinks::invitation(api.server,expected[i]));
            QStringList labels;
            for(auto* field:card->findChildren<QLabel*>())labels<<field->text();
            QVERIFY(labels.join(" ").contains("Без срока"));
            QCOMPARE(labels.join(" ").contains("Создано "),expected[i]!="legacy");
        }
    }
    void shortInvitationCard(){
        ServerApi api;api.server=QUrl("https://chat.example:8443");
        const QString code="Ab7kQ2mX9pR4-_T6";
        const QJsonArray data{QJsonObject{{"id","old"},{"code",code},{"createdAt",1000}},
                              QJsonObject{{"id","new"},{"code",code},{"shortLink",true},{"createdAt",2000}}};
        InvitationSettings settings(api,data,[]{});
        const auto* list=settings.findChild<QScrollArea*>()->widget()->layout();
        QCOMPARE(list->count(),2);
        const auto url=api.server.toString();
        for(int i=0;i<2;++i){
            auto* card=list->itemAt(i)->widget();
            const auto* link=card->findChild<QLineEdit*>("inviteLink");QVERIFY(link);
            QCOMPARE(link->text(),url+(i==0?"/":"/#/invite/")+code);
        }
        QWidget previews;auto* column=new QVBoxLayout(&previews);
        for(const auto& link:{url+"/"+code,QString("https://other.example/")+code,
                              QString("https://other.example/")+code+"?ref=ignored"}){
            auto* card=new LinkCard(api,"room","test",LinkCard::firstLink(link),[]{});
            card->attach(column);
            if(link.startsWith(url)){QVERIFY(!card->isHidden());QCOMPARE(card->height(),96);}
            else QVERIFY(card->isHidden());
        }
        if(QGuiApplication::platformName()=="offscreen"){
            auto* card=list->itemAt(0)->widget();
            bool copied=false;
            for(auto* button:card->findChildren<QPushButton*>())if(button->text()==UiText::CopyInvitation()){
                button->click();QCOMPARE(QApplication::clipboard()->text(),url+"/"+code);copied=true;break;
            }
            QVERIFY(copied);
        }
    }
    void speakingIndicator(){
        for(bool camera:{false,true}){
            VoiceCard card(QSize(230,190),"Тестер",true,false,false,{},camera);
            auto sample=[&]{auto pix=card.grab();return pix.toImage().scaled(card.size());};
            if(camera){
                QImage asymmetric(320,180,QImage::Format_RGB32);asymmetric.fill(Qt::white);
                QPainter painter(&asymmetric);painter.fillRect(0,0,160,180,Qt::blue);painter.end();
                card.setFrame(asymmetric);
                for(bool own:{false,true}){
                    VoiceCard peer(QSize(230,190),"Тестер",own,false,false,{},true);peer.setFrame(asymmetric);
                    auto image=peer.grab().toImage().scaled(peer.size());
                    QCOMPARE(image.pixelColor(30,64),QColor(Qt::white));
                    QCOMPARE(image.pixelColor(210,64),QColor(Qt::blue));
                    QCOMPARE(image.pixelColor(115,10),QColor("#050505"));
                    peer.setMicrophone(false,true);
                    QVERIFY(peer.grab().toImage().scaled(peer.size())!=image);
                }
            }
            auto silent=sample();
            card.setMicrophone(true,false);
            auto speaking=sample();
            int x=card.width()-qRound(card.width()*.05)-14-(camera?3:0)+1,y=qRound(card.width()*.05)+(camera?11:8);
            for(int bar=0;bar<4;++bar){
                QCOMPARE(speaking.pixelColor(x+4*bar,y),QColor("#ccc"));
                QVERIFY(silent.pixelColor(x+4*bar,y)!=QColor("#ccc"));
            }
            QTest::qWait(160);QCOMPARE(sample(),speaking);
            card.setMicrophone(false,false);QCOMPARE(sample(),silent);
        }
    }

    void adaptiveCallGallery(){
        using namespace CallGallery;
        QCOMPARE(fit({1400,600},1).tile,QSize(1066,600));
        QCOMPARE(fit({828,740},1).tile,QSize(828,740));
        QCOMPARE(fit({828,740},4).tile,QSize(407,363));
        QCOMPARE(fillParticipants({574,633},1).tile,QSize(574,633));
        QCOMPARE(fillParticipants({1132,813},1).tile,QSize(1132,813));
        QCOMPARE(fillParticipants({1132,813},2).gap,8);
        QCOMPARE(fillParticipants({1132,631},2).gap,8);
        QCOMPARE(fillParticipants({1132,813},4).gap,8);
        QCOMPARE(fit({0,500},9).rows,0);
        QCOMPARE(fit({500,500},0).rows,0);
        for(const auto area:{QSize(1200,650),QSize(320,450),QSize(320,90),QSize(1900,850),QSize(620,250)}){
            for(int count:{1,2,3,5,9,25,100}){
                const auto layout=fit(area,count);
                QVERIFY(layout.tile.width()>0);
                QVERIFY(layout.columns*layout.tile.width()+(layout.columns-1)*layout.gap<=area.width());
                QVERIFY(layout.rows*layout.tile.height()+(layout.rows-1)*layout.gap<=area.height());
                QVERIFY(layout.tile.height()<=layout.tile.width());
                QVERIFY(layout.tile.height()+1>=layout.tile.width()*9./16.);
                for(int columns=1;columns<=count;++columns){
                    const int rows=(count+columns-1)/columns;
                    const auto proposed=qMin(double(area.width()-(columns-1)*layout.gap)/columns,double(area.height()-(rows-1)*layout.gap)/rows*16./9.);
                    QVERIFY(layout.tile.width()+1>proposed);
                }
                const auto filled=fillParticipants(area,count);
                QCOMPARE(filled.columns,layout.columns);QCOMPARE(filled.rows,layout.rows);
                QCOMPARE(filled.columns*filled.tile.width()+filled.extraWidth+(filled.columns-1)*filled.gap,area.width());
                QCOMPARE(filled.rows*filled.tile.height()+filled.extraHeight+(filled.rows-1)*filled.gap,area.height());
            }
        }
        const auto wide=split({1200,500},1);
        QVERIFY(!wide.stacked);QCOMPARE(wide.people.width()+wide.screens.width()+wide.gap,1200);
        QVERIFY(wide.screens.width()>wide.people.width());QCOMPARE(fit(wide.screens,1,true).tile,wide.screens);
        const auto narrow=split({620,700},1);
        QVERIFY(narrow.stacked);QCOMPARE(narrow.people.height()+narrow.screens.height()+narrow.gap,700);
        QVERIFY(narrow.screens.height()>narrow.people.height());
    }

    void chatText(){
        const QString linked=MessageText::links("Вот (https://example.org/a(b)). www.example.org!");
        QCOMPARE(linked.count("<a "),2);
        QVERIFY(linked.contains("https://example.org/a(b)</a>)."));
        QVERIFY(!MessageText::links("https://a:b@example.org xhttps://example.org a@www.example.org").contains("<a "));
        QVERIFY(MessageText::links("<img>").contains("&lt;img&gt;"));
        const QJsonObject member{{"id","self"},{"role","member"}};
        const QJsonObject mention{{"start",0},{"end",3},{"kind","member"},{"id","self"}};
        QVERIFY(MessageText::body("@Я! <em>",{mention},member).contains("#285b9d"));
        QVERIFY(MessageText::body("@Я! <em>",{mention},member).contains("&lt;em&gt;"));
    }
    void monitorFormats(){
        QAudioFormat stereo;
        stereo.setSampleRate(44100);stereo.setChannelCount(2);stereo.setSampleFormat(QAudioFormat::Float);
        float input[480];
        for(int i=0;i<480;++i)input[i]=float(i)/960;
        const auto deviceBlock=AudioPcm::playbackBlock(input,stereo);
        QCOMPARE(deviceBlock.size(),441*2*int(sizeof(float)));
        for(int i=0;i<441;++i){
            const auto l=AudioPcm::decode(deviceBlock.constData()+i*8,QAudioFormat::Float);
            const auto r=AudioPcm::decode(deviceBlock.constData()+i*8+4,QAudioFormat::Float);
            if(l!=r)QFAIL("The left and right headphone samples differ");
        }
        const auto mono=AudioPcm::captureBlock(deviceBlock.constData(),stereo);
        QCOMPARE(mono.size(),size_t(480));
        for(int i=0;i<480;++i)QVERIFY(std::abs(mono[i]/32768.f-input[i])<.002f);
    }
    void audioDenoisers(){for(bool gt:{false,true}){VoiceDenoiser denoise(gt);std::mt19937 rng(27);std::uniform_int_distribution<int> noise(-2200,2200);double before=0,after=0;for(int j=0;j<150;++j){std::vector<int16_t> block(480);for(auto& x:block){x=int16_t(noise(rng));if(j>70)before+=double(x)*x;}denoise.filter(block);if(j>70)for(auto x:block)after+=double(x)*x;}QVERIFY(after<before*.8);}}
    void cameraEffect(){
        QImage photo(QCoreApplication::applicationDirPath()+"/assets/room-preview.png");QVERIFY(!photo.isNull());
        auto original=photo.copy(0,0,photo.width()/2,photo.height()).scaled(320,320).convertToFormat(QImage::Format_RGBA8888);
        BackgroundBlur effect;auto changed=effect.apply(original,18);QCOMPARE(changed.size(),original.size());QVERIFY(changed!=original);
        if(auto dest=qEnvironmentVariable("NIMBO_NATIVE_TEST_SCREENSHOT");!dest.isEmpty())QVERIFY(changed.save(QFileInfo(dest).absolutePath()+"/camera-effect.png"));
    }
    void profileDownloadName_data() {
        QTest::addColumn<QString>("nickname");
        QTest::addColumn<QString>("expected");
        QTest::newRow("cyrillic") << QStringLiteral("Маша") << QStringLiteral("Маша.nimbo");
        QTest::newRow("emoji") << QStringLiteral("Mia 👩‍🎨 猫") << QStringLiteral("Mia 👩‍🎨 猫.nimbo");
        QTest::newRow("punctuation") << QStringLiteral("Ма:ша?..  ") << QStringLiteral("Маша.nimbo");
        QTest::newRow("controls") << QStringLiteral("X\x01\u0085/\\Y") << QStringLiteral("XY.nimbo");
        QTest::newRow("surrogates") << (QString(QChar(0xd800))+u'X'+QChar(0xdc00)) << QStringLiteral("X.nimbo");
        QTest::newRow("direction") << QStringLiteral("\ufeff 🐈\u202e\u2066 \ufeff") << QStringLiteral("🐈.nimbo");
        QTest::newRow("device") << QStringLiteral("CON") << QStringLiteral("profile.nimbo");
        QTest::newRow("device-number") << QStringLiteral("lpt².backup") << QStringLiteral("profile.nimbo");
        QTest::newRow("device-space") << QStringLiteral("AUX .old") << QStringLiteral("profile.nimbo");
        QTest::newRow("device-console") << QStringLiteral("CONOUT$.a") << QStringLiteral("profile.nimbo");
        QTest::newRow("safe-prefix") << QStringLiteral("CONstance") << QStringLiteral("CONstance.nimbo");
        QTest::newRow("no-stem") << QStringLiteral("<>?*...") << QStringLiteral("profile.nimbo");
        QTest::newRow("empty") << QString() << QStringLiteral("profile.nimbo");
    }
    void profileDownloadName() {
        QFETCH(QString,nickname);QFETCH(QString,expected);
        QCOMPARE(DesktopProfile::downloadName(nickname),expected);
    }
    void namedProfileExport() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        DesktopWindow win(directory.path(),true);
        const QString original=QStringLiteral("Ма:ша? 🎨");
        win.profile={{"format","nimbo-profile"},{"version",1},{"name",original},{"avatar",""},{"servers",QJsonArray{}}};
        const bool previous=QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restore=qScopeGuard([previous]{QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs,previous);});
        QString suggested;
        QTimer::singleShot(0,&win,[&]{
            auto* dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if(!dialog){if(auto* modal=qobject_cast<QDialog*>(QApplication::activeModalWidget()))modal->reject();return;}
            suggested=QFileInfo(dialog->selectedFiles().value(0)).fileName();
            if(suggested!=QStringLiteral("Маша 🎨.nimbo")){dialog->reject();return;}
            dialog->selectFile(directory.filePath(suggested));
            static_cast<QDialog*>(dialog)->accept();
        });
        const bool saved=win.exportProfile("fixture-password");
        QCOMPARE(suggested,QStringLiteral("Маша 🎨.nimbo"));QVERIFY(saved);
        QFile file(directory.filePath(suggested));QVERIFY(file.open(QIODevice::ReadOnly));
        const auto contents=file.readAll();
        QCOMPARE(QJsonDocument::fromJson(contents).object()["format"].toString(),QStringLiteral("nimbo-encrypted-profile"));
        QCOMPARE(DesktopProfile::open(contents,"fixture-password"),win.profile);
    }
    void profileExchange() {
        const auto fixture=qEnvironmentVariable("NIMBO_WEB_FIXTURE");
        if(fixture.isEmpty())QSKIP("Run test-native-desktop.py for independent WebCrypto fixture");
        QFile file(fixture);QVERIFY(file.open(QIODevice::ReadOnly)); const auto encrypted=file.readAll();
        QVERIFY_EXCEPTION_THROWN(DesktopProfile::open(encrypted,"wrong-password"),std::exception);
        const auto profile=DesktopProfile::open(encrypted,"native-fixture");
        QCOMPARE(profile["name"].toString(),QStringLiteral("Тестер"));
        QVERIFY(profile["hotkeys"].isObject());
        QFile out(fixture+".native");QVERIFY(out.open(QIODevice::WriteOnly));QVERIFY(out.write(DesktopProfile::seal(profile,"native-fixture"))>0);
        QCOMPARE(DesktopProfile::unprotect(DesktopProfile::protect("sample")),QByteArray("sample"));
        QVERIFY(DesktopProfile::origin("http://outside.example").isEmpty());
        QVERIFY(DesktopProfile::origin("https://name@outside.example").isEmpty());
    }
    void loginProfileImport(){
        const auto path=qEnvironmentVariable("NIMBO_WEB_FIXTURE");
        if(path.isEmpty())QSKIP("Run with a WebCrypto fixture");
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto encrypted=file.readAll();
        QTemporaryDir directory;QVERIFY(directory.isValid());
        DesktopWindow win(directory.path());win.setAttribute(Qt::WA_DontShowOnScreen);win.show();
        win.address->setText("http://127.0.0.1:1");
        auto malformed=QJsonDocument::fromJson(encrypted).object();malformed["iv"]="invalid";
        win.loadLoginFile(QJsonDocument(malformed).toJson());QVERIFY(win.loginImportBox->isHidden());
        win.loadLoginFile(encrypted);QVERIFY(win.loginImportBox->isVisible());QVERIFY(!win.unlockFile->isEnabled());
        for(auto* action:win.loginImportBox->findChildren<QPushButton*>())if(action->text()=="Отмена")action->click();
        QVERIFY(win.loginImportBox->isHidden());QVERIFY(win.pendingLoginFile.isEmpty());QVERIFY(win.localProfiles.isEmpty());
        win.loadLoginFile(encrypted);win.filePassword->setText("invalid-password");win.unlockFile->click();
        QTRY_VERIFY_WITH_TIMEOUT(win.loginImportBox->isEnabled(),10000);
        QVERIFY(win.loginStatus->text().contains("пароль"));QVERIFY(win.localProfiles.isEmpty());
        win.filePassword->setText("native-fixture");QTest::keyClick(win.filePassword,Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(win.localHome && win.pages->currentWidget()==win.localHome,10000);
        QCOMPARE(win.profile["name"].toString(),QStringLiteral("Тестер"));QCOMPARE(win.localProfiles.size(),1);
        QVERIFY(win.localStatus->text().contains("локальный профиль"));QVERIFY(win.api.token.isEmpty());
        const auto first=win.localId;const auto original=win.profile;
        win.showLogin();win.loadLoginFile(QJsonDocument(original).toJson());QCOMPARE(win.localId,first);QCOMPARE(win.localProfiles.size(),1);
        DesktopWindow reopened(directory.path());QCOMPARE(reopened.localId,first);QCOMPARE(reopened.profile,original);
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(!url.isEmpty()){
            auto unregistered=original;unregistered["servers"]=QJsonArray{QJsonObject{{"url",url},{"profileKey",QString::fromLatin1(DesktopProfile::randomKey())}}};
            win.showLogin();win.address->setText(url);win.loadLoginFile(QJsonDocument(unregistered).toJson());
            QTRY_VERIFY_WITH_TIMEOUT(win.loginButton->isVisible(),10000);QVERIFY(win.api.token.isEmpty());
            QVERIFY(!win.loginStatus->text().isEmpty());QCOMPARE(win.address->text(),url);QCOMPARE(win.localProfiles.size(),2);
        }
    }
    void switchLocalProfile(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL3");
        if(url.isEmpty())QSKIP("Run test-native-desktop.py with the isolated profile server");
        QTemporaryDir directory;QVERIFY(directory.isValid());
        DesktopWindow restored(directory.path(),true);restored.setAttribute(Qt::WA_DontShowOnScreen);restored.show();
        restored.address->setText(url);restored.nickname->setText("Тестер");
        restored.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE3"));restored.loginButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!restored.selfId.isEmpty(),7000);
        QString invite,error;
        restored.api.request("POST","/api/invitations",{{"seconds",3600},{"singleUse",false}},[&](auto data,QString issue){
            invite=data.value("code").toString();error=issue;
        });
        QTRY_VERIFY_WITH_TIMEOUT(!invite.isEmpty() || !error.isEmpty(),7000);QVERIFY2(error.isEmpty(),qPrintable(error));
        const QString currentId=restored.localId, currentMember=restored.selfId;
        const QUrl originalServer=restored.api.server;
        const auto previousToken=restored.api.token;
        auto blank=restored.profile;
        blank["name"]="Дополнительный профиль";blank["servers"]=QJsonArray{};
        bool merged=false;const auto added=restored.persistImport(blank,false,merged);
        QVERIFY(!added.isEmpty() && added!=currentId);QVERIFY(!merged);
        restored.openView("profile");
        auto* prompt=restored.pages->currentWidget()->findChild<QWidget*>("switchProfileForm");
        QVERIFY(prompt);QVERIFY(prompt->isHidden());
        auto* login=prompt->parentWidget()->findChild<QPushButton*>();
        for(auto* button:prompt->parentWidget()->findChildren<QPushButton*>())if(button->text()=="Войти")login=button;
        QVERIFY(login && login->text()=="Войти");login->click();
        QTRY_VERIFY_WITH_TIMEOUT(!prompt->isHidden(),7000);
        QCOMPARE(restored.localId,currentId);QCOMPARE(restored.api.token,previousToken);
        auto* code=prompt->findChild<QLineEdit*>();QVERIFY(code);
        code->setText("unregistered-test-invite");QTest::keyClick(code,Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(restored.pages->isEnabled() && !prompt->isHidden(),7000);
        QCOMPARE(restored.selfId,currentMember);
        QCOMPARE(originalServer.toString(),url);
        QVERIFY(!invite.isEmpty());code->setText(invite);QTest::keyClick(code,Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(restored.pages->isEnabled(),10000);
        QVERIFY2(restored.localId==added,qPrintable(restored.status->text()));QCOMPARE(restored.view,QString("profile"));
        QTRY_VERIFY_WITH_TIMEOUT(!restored.selfId.isEmpty() && restored.selfId!=currentMember,7000);
        QCOMPARE(restored.api.server,originalServer);
        restored.chooseProfile(currentId,{},[]{});
        QTRY_VERIFY_WITH_TIMEOUT(restored.pages->isEnabled(),10000);
        QVERIFY2(restored.localId==currentId,qPrintable(restored.status->text()));
        QTRY_COMPARE_WITH_TIMEOUT(restored.selfId,currentMember,7000);
    }
    void audioSelectRows(){
        QWidget panel;auto* column=new QVBoxLayout(&panel);
        auto* box=Ui::select("Шумоподавление");column->addWidget(box);
        box->addItems({"GTCRN","RNNoise","WebRTC","Выключено"});
        panel.resize(640,100);panel.show();box->setFocus();QTest::keyClick(box,Qt::Key_Down);
        auto* list=box->view();QTRY_VERIFY(list->isVisible());
        const int height=list->visualRect(list->model()->index(0,0)).height();QVERIFY(height>=35);
        for(int i=0;i<4;++i){
            auto r=list->visualRect(list->model()->index(i,0));QCOMPARE(r.height(),height);
            QCOMPARE(r.top(),i*height);QVERIFY(list->viewport()->rect().contains(r.center()));
        }
        QTest::keyClick(list,Qt::Key_End);QTest::keyClick(list,Qt::Key_Escape);
        QCOMPARE(box->currentText(),QString("GTCRN"));
        QTest::mouseClick(box,Qt::LeftButton);QTRY_VERIFY(list->isVisible());
        QTest::mouseClick(list->viewport(),Qt::LeftButton,Qt::NoModifier,list->visualRect(list->model()->index(1,0)).center());
        QCOMPARE(box->currentText(),QString("RNNoise"));
        QTest::keyClick(box,Qt::Key_Return);QTRY_VERIFY(list->isVisible());
        QTest::keyClick(list,Qt::Key_End);QTest::keyClick(list,Qt::Key_Return);
        QCOMPARE(box->currentText(),QString("Выключено"));
    }
    void chatSound(){
        QTemporaryDir directory;DesktopWindow win(directory.path(),true);
        const QJsonObject first{{"id","n1"},{"createdAt",80}};
        win.workspace["notifications"]=QJsonArray{first};
        win.updateChatSound(true);QVERIFY(win.callSounds.isEmpty());
        win.updateChatSound(false);QVERIFY(win.callSounds.isEmpty());
        win.workspace["notifications"]=QJsonArray{first,QJsonObject{{"id","n0"},{"createdAt",70}}};
        win.updateChatSound(false);QVERIFY(win.callSounds.isEmpty());
        win.workspace["notifications"]=QJsonArray{first,QJsonObject{{"id","n2"},{"createdAt",90}}};
        win.updateChatSound(false);
        QPointer<QSoundEffect> chime=win.callSounds.value("chat");QVERIFY(chime);
        QTRY_VERIFY_WITH_TIMEOUT(chime && chime->status()==QSoundEffect::Ready,4000);
        QTRY_VERIFY_WITH_TIMEOUT(!chime && !win.callSounds.contains("chat"),4000);
        win.chatSoundCooldown.invalidate();win.updateChatSound(false);QVERIFY(!win.chatSoundCooldown.isValid());
        win.api.server=QUrl("http://127.0.0.1");win.selfId="tester";
        QSettings(win.dataPath+"/desktop.ini",QSettings::IniFormat).setValue("notify/127.0.0.1/tester/general",true);
        win.workspace["chatActivity"]=QJsonObject{{"general",QJsonObject{{"id","m1"},{"createdAt",95}}}};
        win.updateChatSound(false);QVERIFY(win.chatSoundCooldown.isValid());
    }
    void callCuesReleasedDuringCall(){
        QTemporaryDir directory;DesktopWindow win(directory.path(),true);win.inCall=true;
        for(int cycle=0;cycle<3;++cycle){
            win.playCallCue("video-on");win.playCallCue("video-on");win.playCallCue("video-off");
            QPointer<QSoundEffect> on=win.callSounds.value("voice-video-on");
            QPointer<QSoundEffect> off=win.callSounds.value("voice-video-off");
            QVERIFY(on && off);
            QTRY_VERIFY_WITH_TIMEOUT(!on && !off && win.callSounds.isEmpty(),5000);
            QVERIFY(win.inCall);
        }
        win.inCall=false;
    }
    void interruptedVoiceJoin(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL4");
        if(url.isEmpty())QSKIP("Run test-native-desktop.py for an isolated server");
        QTemporaryDir directory;DesktopWindow win(directory.path(),true);
        win.setAttribute(Qt::WA_DontShowOnScreen);win.show();
        win.address->setText(url);win.nickname->setText("Тестер");win.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE4"));
        win.loginButton->click();QTRY_VERIFY_WITH_TIMEOUT(!win.rooms.isEmpty(),10000);
        QList<int> voices;
        for(int i=0;i<win.channels->count();++i)
            if(win.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice")voices.append(i);
        QVERIFY(voices.size()>=2);
        win.channels->setCurrentRow(voices[0]);QElapsedTimer feedback;feedback.start();
        win.join();QVERIFY(win.joining);QVERIFY(win.joinButton->isVisible());
        qInfo()<<"Join feedback (ms)"<<feedback.elapsed();
        const auto originalAttempt=win.voiceInviteGeneration;
        win.channels->setCurrentRow(voices[1]);win.join();
        auto target=win.selected;
        QCOMPARE(win.activeVoice,target);
        QVERIFY(win.joining && !win.leavingVoice && win.voiceInviteGeneration!=originalAttempt);
        QTRY_VERIFY_WITH_TIMEOUT(win.inCall && win.activeVoice==target,10000);
        QCOMPARE(win.roomPeople(target).size(),1);
        for(const int width:{946,1200,1201,1308,946}){
            win.resize(width,780);QCoreApplication::processEvents();
            QCOMPARE(win.findChild<QWidget*>("sidebar")->width(),242);
            const auto dockGeometry=win.dock->geometry();
            win.note("Не удалось открыть устройство. Выберите микрофон в настройках.");
            QCoreApplication::processEvents();QVERIFY(win.status->isVisible());QCOMPARE(win.dock->geometry(),dockGeometry);
            win.note({});QCoreApplication::processEvents();QCOMPARE(win.dock->geometry(),dockGeometry);
        }
        for(int i=0;i<3;++i){
            feedback.restart();win.joinButton->click();
            QVERIFY(!win.dock->isVisible());QVERIFY(win.emptyRoom->isEnabled());
            qInfo()<<"Leave feedback (ms)"<<feedback.elapsed();
            feedback.restart();win.emptyRoom->click();
            QVERIFY(!win.emptyRoom->isEnabled());
            QVERIFY(win.emptyRoom->text()!=QString("Подключаемся к разговору…") || feedback.elapsed()>=500);
            qInfo()<<"Rejoin feedback (ms)"<<feedback.elapsed();
            QTRY_VERIFY_WITH_TIMEOUT(win.inCall && !win.leavingVoice && win.dock->isVisible(),10000);
            qInfo()<<"Rejoin including media publication (ms)"<<feedback.elapsed();
            QCOMPARE(win.roomPeople(target).size(),1);
        }
        win.idleMediaTimer.setInterval(200);
        win.leaveCall();QTRY_VERIFY(!win.inCall);QTRY_VERIFY_WITH_TIMEOUT(!win.media,5000);
        win.join();QTRY_VERIFY_WITH_TIMEOUT(win.inCall,12000);
        QVERIFY(win.media);QCOMPARE(win.roomPeople(target).size(),1);
        win.leaveCall();QTRY_VERIFY_WITH_TIMEOUT(!win.media,6000);
        const auto mode=qEnvironmentVariable("NIMBO_QA_VOICE_MEMORY");
        if(!mode.isEmpty())voiceMemoryProbe(win,mode);
    }
    void localCameraAndRoomSwitches(){
        if(!qEnvironmentVariableIsSet("NIMBO_QA_LOCAL_DEVICES"))QSKIP("Requires a localhost room and actual devices");
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL5");QVERIFY(QUrl(url).host()=="127.0.0.1");
        QTemporaryDir localDir,remoteDir;DesktopWindow restored(localDir.path()),peer(remoteDir.path(),true);
        auto login=[&](DesktopWindow& w,QString name,QString code){
            w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1264,784);w.show();
            w.address->setText(url);w.nickname->setText(name);w.password->setText(code);w.loginButton->click();
        };
        login(restored,"Тестер",qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE5"));QTRY_VERIFY_WITH_TIMEOUT(!restored.rooms.isEmpty(),8000);
        QString invite;
        restored.api.request("POST","/api/invitations",{{"seconds",600},{"singleUse",true}},[&](auto data,QString){invite=data.value("code").toString();});
        QTRY_VERIFY_WITH_TIMEOUT(!invite.isEmpty(),5000);
        login(peer,"Собеседник",invite);QTRY_VERIFY_WITH_TIMEOUT(!peer.rooms.isEmpty(),8000);
        QStringList voices;for(auto entry:restored.rooms){auto room=entry.toObject();if(room["kind"]=="voice")voices<<room["id"].toString();}
        QVERIFY(voices.size()>=2);const QString originalRoom=voices[0],adjacent=voices[1];
        auto roomItem=[](DesktopWindow& w,const QString& id)->QListWidgetItem*{
            for(int i=0;i<w.channels->count();++i){auto* item=w.channels->item(i);if(item->data(Qt::UserRole).toJsonObject()["id"]==id)return item;}
            return nullptr;
        };
        auto selectRoom=[&](DesktopWindow& w,const QString& id){auto* item=roomItem(w,id);QVERIFY(item);w.channels->setCurrentItem(item);};
        QVERIFY(restored.api.server.host()=="127.0.0.1");
        QVERIFY(!restored.inCall && !peer.inCall);
        const auto mic=QMediaDevices::defaultAudioInput();
        const auto speaker=QMediaDevices::defaultAudioOutput();
        const auto camera=QMediaDevices::defaultVideoInput();
        qInfo()<<"Available default devices, microphone / output / camera:"<<!mic.isNull()<<!speaker.isNull()<<!camera.isNull();
        QVERIFY2(!mic.isNull()&&!speaker.isNull(),"No default microphone or output on this Windows host");

        restored.openView("room");selectRoom(restored,originalRoom);restored.join();
        QTRY_VERIFY_WITH_TIMEOUT(restored.inCall || !restored.joining,12000);
        QVERIFY2(restored.inCall,qPrintable(restored.status->text()));
        QSignalSpy actualFrames(restored.media.get(),&VoiceEvents::statistics);
        QTRY_VERIFY_WITH_TIMEOUT(!actualFrames.empty() && actualFrames.last()[0].toULongLong()>0,7000);
        for(const auto& room:{adjacent,originalRoom,adjacent,originalRoom}){
            auto* item=roomItem(restored,room);QVERIFY(item);
            restored.channels->scrollToItem(item);QCoreApplication::processEvents();
            item=roomItem(restored,room);QVERIFY(item);
            QTest::mouseClick(restored.channels->viewport(),Qt::LeftButton,Qt::NoModifier,restored.channels->visualItemRect(item).center());
            QTRY_VERIFY2_WITH_TIMEOUT(restored.inCall && !restored.leavingVoice && restored.activeVoice==room,qPrintable(restored.status->text()+" / selected="+restored.selected+" / active="+restored.activeVoice),12000);
        }
        restored.muteButton->click();QTRY_VERIFY(restored.muted);
        QSignalSpy switched(restored.media.get(),&VoiceEvents::audioDeviceSelected);
        restored.media->selectAudioDevice(true,mic.id());restored.media->selectAudioDevice(false,speaker.id());
        QTRY_COMPARE_WITH_TIMEOUT(switched.size(),2,8000);
        for(const auto& result:switched)QVERIFY2(result[2].toString().isEmpty(),qPrintable(result[2].toString()));
        QCOMPARE(restored.inputDevice,mic.id());QCOMPARE(restored.outputDevice,speaker.id());
        QVERIFY(restored.muted && restored.inCall);
        selectRoom(peer,originalRoom);peer.join();QTRY_VERIFY_WITH_TIMEOUT(peer.inCall,10000);
        const auto connection=restored.callIdentity;
        auto* worker=restored.media->workerContext();
        // Stop only the fixture's sink. The system default and other apps remain untouched.
        for(int cycle=0;cycle<3;++cycle){
            QPointer<QAudioSink> previous;
            bool stopped=false;
            QMetaObject::invokeMethod(worker,[&]{
                previous=worker->findChild<QAudioSink*>();
                if(previous){previous->stop();stopped=true;}
            },Qt::BlockingQueuedConnection);
            QVERIFY(stopped);
            auto resumed=[&]{
                bool ok=false;
                QMetaObject::invokeMethod(worker,[&]{
                    auto sinks=worker->findChildren<QAudioSink*>();
                    ok=previous.isNull() && sinks.size()==1 && sinks.first()->state()==QtAudio::ActiveState && sinks.first()->processedUSecs()>0;
                },Qt::BlockingQueuedConnection);
                return ok;
            };
            QTRY_VERIFY_WITH_TIMEOUT(resumed(),5000);
            QCOMPARE(restored.callIdentity,connection);QVERIFY(restored.inCall && restored.muted);
        }
        auto remoteSpeaking=[&]{
            for(int i=0;i<restored.channels->count();++i){
                const auto data=restored.channels->item(i)->data(Qt::UserRole+2).toJsonObject();
                if(data["identity"]==peer.callIdentity)return data["speaking"].toBool();
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(remoteSpeaking(),9000);
        peer.muteButton->click();QTRY_VERIFY(peer.muted);QTRY_VERIFY(!remoteSpeaking());
        if(!camera.isNull()){
            restored.media->changeVideo(false,2,camera.id(),{},{});
            const auto key=restored.callIdentity+"/camera";
            QTRY_VERIFY_WITH_TIMEOUT(!restored.trackFrames.value(key).isNull() || !restored.status->text().isEmpty(),15000);
            QVERIFY2(!restored.trackFrames.value(key).isNull(),qPrintable(restored.status->text()));
            qInfo()<<"Camera preview dimensions:"<<restored.trackFrames[key].size();
            QSignalSpy effectFailures(restored.media.get(),&VoiceEvents::effectFailed);
            for(bool effect:{false,true}){
                restored.updateCameraEffect(effect,20);
                QTest::qWait(750);
                int local=0,received=0;
                auto a=connect(restored.media.get(),&VoiceEvents::participantFrame,&restored,[&](QString id,bool screen,const QImage& frame){if(id.isEmpty()&&!screen&&!frame.isNull())++local;});
                auto b=connect(peer.media.get(),&VoiceEvents::participantFrame,&peer,[&](QString id,bool screen,const QImage& frame){if(id==restored.callIdentity&&!screen&&!frame.isNull())++received;});
                QElapsedTimer sample;sample.start();QTest::qWait(3000);
                const auto seconds=sample.elapsed()/1000.;
                disconnect(a);disconnect(b);
                qInfo()<<"Camera frames/s, blur / local / remote:"<<effect<<local/seconds<<received/seconds;
                QCOMPARE(effectFailures.count(),0);
                QVERIFY2(local/seconds>12 && received/seconds>12,"Camera preview regressed toward the old 10 fps limit");
            }
            restored.media->changeVideo(false,0,{},{},{});
            QTRY_VERIFY(!restored.trackFrames.contains(key));
        }
        peer.leaveCall();QTRY_VERIFY(!peer.inCall);
        restored.media->stop();QTRY_VERIFY(!restored.inCall);
    }
    void generalSettingsNavigation(){
        QTcpServer server;QVERIFY(server.listen(QHostAddress::LocalHost));
        QStringList requests;
        auto reply=[](QTcpSocket* socket,QJsonObject data){
            const auto body=QJsonDocument(data).toJson(QJsonDocument::Compact);
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(body.size())+"\r\n\r\n"+body);
            socket->disconnectFromHost();
        };
        connect(&server,&QTcpServer::newConnection,&server,[&]{
            auto* socket=server.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket]{
                if(!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))return;
                const auto request=socket->readAll();
                requests.append(QString::fromLatin1(request.split(' ').value(1)));
                if(request.startsWith("GET /api/server-update ")){
                    reply(socket,{{"phase","current"},{"installed","server-v1.2.3"}});return;
                }
                reply(socket,{});
            });
        });
        QTemporaryDir directory;DesktopWindow win(directory.path());
        win.setAttribute(Qt::WA_DontShowOnScreen);win.resize(1150,600);win.show();
        win.api.server=QUrl("http://127.0.0.1:"+QString::number(server.serverPort()));
        win.pages->setCurrentIndex(1);win.self["role"]="owner";win.openView("general");
        auto* releases=win.detailPage->findChild<QWidget*>("serverUpdates");QVERIFY(releases);
        auto releaseText=[&]{
            QStringList lines;
            for(auto* label:releases->findChildren<QLabel*>())if(label->isVisibleTo(releases))lines<<label->text();
            return lines.join('\n');
        };
        QTRY_VERIFY(releaseText().contains("server-v1.2.3"));
        win.updates->finish(UiText::Id::YouHaveTheLatestVersion);
        QCOMPARE(win.updates->status(),UiText::WindowsApp()+QCoreApplication::applicationVersion());
        QVERIFY(!releaseText().contains(UiText::YouHaveTheLatestVersion()));
        auto* scroll=win.detailPage->findChild<QScrollArea*>("settingsScroll");
        auto* nav=win.detailPage->findChild<QWidget*>("settingsNavPanel");
        QVERIFY(scroll && nav);
        QVERIFY(!win.detailPage->findChild<QWidget*>("antivirusSettings"));
        QVERIFY(!requests.contains("/api/antivirus"));
        auto* bar=scroll->verticalScrollBar();QTRY_VERIFY(bar->maximum()>0);
        const auto navAt=nav->mapTo(&win,QPoint());bar->setValue(bar->maximum());
        QCoreApplication::processEvents();QCOMPARE(nav->mapTo(&win,QPoint()),navAt);
        for(auto* tab:nav->findChildren<QPushButton*>())QVERIFY(!tab->visibleRegion().isEmpty());
        win.resize(730,600);QTRY_VERIFY(scroll->isAncestorOf(nav));
        win.resize(1150,600);QTRY_VERIFY(!scroll->isAncestorOf(nav));
        bar->setValue(bar->maximum());QTRY_COMPARE(nav->mapTo(&win,QPoint()),navAt);
    }
    void settingsParity(){
        const auto out=qEnvironmentVariable("NIMBO_SETTINGS_SHOTS");if(out.isEmpty())QSKIP("Use --settings-shots");
        QTemporaryDir directory;QVERIFY(directory.isValid());DesktopWindow win(directory.path());
        win.setAttribute(Qt::WA_DontShowOnScreen);win.resize(1264,784);win.show();
        auto login=[](DesktopWindow& w,QString code,QString name){
            w.address->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_URL"));
            w.findChild<QLineEdit*>("nickname")->setText(name);
            w.findChild<QLineEdit*>("accessCode")->setText(code);w.findChild<QPushButton*>("primary")->click();
        };
        login(win,qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"),"Владелец");QTRY_VERIFY(win.self["role"]=="owner");
        win.settingsButton->click();QCOMPARE(win.view,QString("general"));generalSettings(win);if(QTest::currentTestFailed())return;
        // Observe the same saved policy through a newly constructed settings page.
        win.openView("general");QLineEdit* field=nullptr;for(auto* e:win.detailPage->findChildren<QLineEdit*>())if(e->accessibleName().endsWith("MB"))field=e;
        QVERIFY(field);QTRY_COMPARE(field->text(),QString("819"));
        QString invite;win.api.request("POST","/api/invitations",{{"seconds",600},{"singleUse",true}},[&](QJsonObject data,QString){invite=data["code"].toString();});
        QTRY_VERIFY(!invite.isEmpty());QTemporaryDir guestDir;DesktopWindow peer(guestDir.path());
        peer.setAttribute(Qt::WA_DontShowOnScreen);peer.resize(1264,784);peer.show();login(peer,invite,"Участник");
        QTRY_VERIFY(!peer.selfId.isEmpty());QVERIFY(peer.self["role"]!="owner");
        for(int width:{1264,730}){
            peer.resize(width,784);peer.openView("general");QTest::qWait(250);
            QVERIFY(!peer.detailPage->findChild<QWidget*>("antivirusSettings"));QVERIFY(!peer.detailPage->findChild<QWidget*>("storageMeter"));
            QVERIFY(peer.grab().save(out+QString("/member-general-%1.png").arg(width)));
        }
    }
    void attachmentCompatibility(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(url.isEmpty())QSKIP("Requires an isolated API");
        QTemporaryDir directory;QVERIFY(directory.isValid());
        DesktopWindow win(directory.path());win.setAttribute(Qt::WA_DontShowOnScreen);win.show();
        win.findChild<QLineEdit*>("serverAddress")->setText(url);
        win.findChild<QLineEdit*>("nickname")->setText("Fixture");
        win.findChild<QLineEdit*>("accessCode")->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        win.findChild<QPushButton*>("primary")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!win.selected.isEmpty() && !win.api.token.isEmpty(),10000);
        auto selectTextChannel=[&]{
            for(int i=0;i<win.channels->count();++i){
                const auto room=win.channels->item(i)->data(Qt::UserRole).toJsonObject();
                if(room["kind"]=="text"){win.channels->setCurrentRow(i);return win.selected==room["id"].toString();}
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(selectTextChannel(),5000);
        const QString route="/api/channels/"+win.selected+"/files";
        bool done=false;QString error;
        win.api.request("PATCH",route,{{"enabled",true}},[&](auto,QString err){error=err;done=true;});
        QTRY_VERIFY_WITH_TIMEOUT(done,5000);QVERIFY2(error.isEmpty(),qPrintable(error));

        QFile archive(directory.filePath("example.zip"));QVERIFY(archive.open(QIODevice::WriteOnly));
        // Store-only ZIP containing hello.txt.
        archive.write(QByteArray::fromBase64("UEsDBBQAAAAAAAAAIVj3v4nfGQAAABkAAAAJAAAAaGVsbG8udHh0TmltYm8gYXR0YWNobWVudCBmaXh0dXJlClBLAQIUABQAAAAAAAAAIVj3v4nfGQAAABkAAAAJAAAAAAAAAAAAAACAAQAAAABoZWxsby50eHRQSwUGAAAAAAEAAQA3AAAAQAAAAAAA"));archive.close();
        const auto imagePath=directory.filePath("example.png");
        QImage image(32,24,QImage::Format_RGB32);image.fill(Qt::blue);QVERIFY(image.save(imagePath));
        const QStringList inputs{archive.fileName(),imagePath};
        win.attachFiles(inputs);QTRY_COMPARE(win.fileDrafts[win.selected].size(),2);
        win.sendButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!win.lastMessages.isEmpty() &&
            win.lastMessages.last().toObject()["attachments"].toArray().size()==2,10000);
        const auto files=win.lastMessages.last().toObject()["attachments"].toArray();
        for(int i=0;i<inputs.size();++i){
            const auto file=files.at(i).toObject();
            QCOMPARE(file["name"].toString(),QFileInfo(inputs[i]).fileName());
            QCOMPARE(file["size"].toInteger(),QFileInfo(inputs[i]).size());
            const QString dest=directory.filePath(QString("download-%1").arg(i));
            done=false;
            win.api.download("/api/files/"+file["id"].toString(),dest,[&](QString err){error=err;done=true;});
            QTRY_VERIFY_WITH_TIMEOUT(done,5000);QVERIFY2(error.isEmpty(),qPrintable(error));
            QFile actual(dest),original(inputs[i]);QVERIFY(actual.open(QIODevice::ReadOnly));
            QVERIFY(original.open(QIODevice::ReadOnly));QCOMPARE(actual.readAll(),original.readAll());
        }
        const auto renderLabels=[&](QJsonObject file){
            MessageRow row;win.attachmentActions(row,row.body,file,{file});
            QStringList labels;for(auto* label:row.findChildren<QLabel*>())labels.append(label->text());
            return labels;
        };
        auto historical=files.first().toObject();historical.remove("scanned");
        const auto labels=renderLabels(historical);
        QVERIFY(labels.contains("example.zip"));QVERIFY(labels.contains("0.1 "+QString::fromUtf8(UiText::Kb())));
        for(bool flag:{true,false}){historical["scanned"]=flag;QCOMPARE(renderLabels(historical),labels);}
        win.viewAttachments({files.at(1)},0);
        auto hasImage=[&]{
            if(!win.attachmentViewer)return false;
            for(auto* label:win.attachmentViewer->findChildren<QLabel*>()){
                auto pix=label->pixmap();
                if(!pix.isNull() && pix.toImage().pixelColor(pix.width()/2,pix.height()/2)==QColor(Qt::blue))return true;
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(hasImage(),6000);
    }
    void musicPresentation() {
        const auto out=qEnvironmentVariable("NIMBO_MUSIC_SHOTS");
        if(out.isEmpty())QSKIP("Isolated visual fixture required");
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QApplication::setStyle("Fusion");
        DesktopWindow win(directory.path(),true);
        win.resize(1264,784);win.show();
        win.pages->setCurrentIndex(1);
        win.api.server=QUrl("http://127.0.0.1:9");
        win.callOrigin=win.api.server.toString();
        win.activeVoice=win.selected="music-fixture";
        win.kind="voice";win.view="room";win.inCall=win.musicSupported=true;
        win.callIdentity="local.sample";win.selfId="local";
        win.self={{"name","Аня"},{"id","local"}};
        win.voiceRoomName="Гостиная";
        win.title->setText(win.voiceRoomName);
        win.serverTitle->setText("Свои люди");
        win.stage->show();win.messages->hide();win.composer->hide();
        win.refreshDock();win.refreshStage();
        QTest::qWait(150);
        QVERIFY(win.musicSourceButton->isVisible());
        QVERIFY(win.findChildren<QWidget*>("participantMusic").isEmpty());
        QVERIFY(win.grab().save(out+"/empty-voice.png"));

        const QJsonObject remote{{"identity","remote.sample"},{"name","Миша"},{"mic",true},{"micKnown",true}};
        win.liveRoster=QJsonArray{remote};
        auto playing=remote;playing["music"]=true;
        win.workspace["presence"]=QJsonObject{{win.activeVoice,QJsonObject{{"people",QJsonArray{playing}}}}};
        win.refreshStage();QTest::qWait(120);
        QVERIFY(win.findChild<QWidget*>("participantMusic"));
        QVERIFY(!win.stage->findChild<QSlider*>());
        QVERIFY(win.grab().save(out+"/music-available.png"));
        win.musicTarget="remote.sample";win.musicListening=win.musicReceivedOffer=true;
        win.musicVolume=65;
        win.refreshStage();QTest::qWait(120);
        auto* gain=win.stage->findChild<QSlider*>();
        QVERIFY(gain && gain->isEnabled());
        QCOMPARE(gain->value(),65);
        QVERIFY(win.grab().save(out+"/music-listening.png"));

        const auto first=qEnvironmentVariable("NIMBO_MUSIC_TEST_FIRST");
        const auto second=qEnvironmentVariable("NIMBO_MUSIC_TEST_SECOND");
        const auto volumes=qEnvironmentVariable("NIMBO_MUSIC_TEST_VOLUMES");
        const auto findSource=[](QDialog* dialog,const QString& name){
            for(auto* tile:dialog->findChildren<QPushButton*>("source"))
                if(tile->accessibleName()==name)return tile;
            return static_cast<QPushButton*>(nullptr);
        };
        auto verifyPicker=[&]{
            auto* dialog=win.findChild<QDialog*>("sharePicker");
            QVERIFY(dialog);
            QTRY_VERIFY_WITH_TIMEOUT(findSource(dialog,first),6500);
            QVERIFY(!findSource(dialog,second));
            const auto choices=dialog->findChildren<QPushButton*>("source");
            // The real picker can see other active playback sessions on the
            // machine. Only the dedicated player may appear in the evidence.
            auto* fixtureTile=findSource(dialog,first);
            auto* grid=qobject_cast<QGridLayout*>(fixtureTile->parentWidget()->layout());
            QVERIFY(grid);
            for(auto* tile:choices)if(tile!=fixtureTile)tile->hide();
            grid->removeWidget(fixtureTile);grid->addWidget(fixtureTile,0,0);
            grid->activate();
            QVERIFY(dialog->grab().save(out+"/music-applications.png"));
            for(auto* tile:choices)if(tile!=fixtureTile)tile->show();
            const auto* source=findSource(dialog,first);
            QVERIFY(source->accessibleName()==first);
            QFile firstGain(volumes+"/first"),secondGain(volumes+"/second");
            QVERIFY(firstGain.open(QIODevice::WriteOnly|QIODevice::Truncate));firstGain.write("0");firstGain.close();
            QVERIFY(secondGain.open(QIODevice::WriteOnly|QIODevice::Truncate));secondGain.write("100");secondGain.close();
            QTRY_VERIFY_WITH_TIMEOUT(findSource(dialog,second),6500);
            QTRY_VERIFY_WITH_TIMEOUT(!findSource(dialog,first),6500);
            QTest::mouseClick(findSource(dialog,second),Qt::LeftButton);
            dialog->findChild<QPushButton*>("confirm")->click();
            QVERIFY(!dialog->isVisible());
            QCOMPARE(dialog->result(),int(QDialog::Accepted));
        };
        QTimer::singleShot(100,&win,[&]{
            verifyPicker();
            if(auto* dialog=win.findChild<QDialog*>("sharePicker"))dialog->reject();
        });
        MusicApplication picked;
        chooseMusicApplication(&win,{},[&](MusicApplication source){picked=std::move(source);return true;});
        QVERIFY(picked.pid!=0);
        QFile firstGain(volumes+"/first");
        QVERIFY(firstGain.open(QIODevice::WriteOnly|QIODevice::Truncate));firstGain.write("100");firstGain.close();
        QTest::qWait(600);

        bool showedStopTile=false;
        auto verifyStopTile=[&]{
            auto* dialog=win.findChild<QDialog*>("sharePicker");
            QVERIFY(dialog);
            QTRY_VERIFY_WITH_TIMEOUT(findSource(dialog,first),6500);
            QTRY_VERIFY_WITH_TIMEOUT(findSource(dialog,second),6500);
            auto* stop=dialog->findChild<QPushButton*>("stopMusicSource");
            QVERIFY(stop);
            auto* grid=qobject_cast<QGridLayout*>(stop->parentWidget()->layout());
            QVERIFY(grid && grid->itemAtPosition(0,0)->widget()==stop);
            QCOMPARE(stop->iconSize(),QSize(24,24));
            for(auto* tile:dialog->findChildren<QPushButton*>("source"))
                if(tile!=findSource(dialog,first)&&tile!=findSource(dialog,second))tile->hide();
            QVERIFY(dialog->grab().save(out+"/music-stop.png"));
            stop->click();
            QCOMPARE(dialog->result(),int(QDialog::Accepted));
            showedStopTile=true;
        };
        QTimer::singleShot(100,&win,[&]{
            verifyStopTile();
            if(auto* dialog=win.findChild<QDialog*>("sharePicker"))dialog->reject();
        });
        bool stopped=false;
        chooseMusicApplication(&win,picked,[&](MusicApplication source){stopped=!source.pid;return true;});
        QVERIFY(stopped && showedStopTile);

        QVERIFY(firstGain.open(QIODevice::WriteOnly|QIODevice::Truncate));firstGain.write("0");firstGain.close();
        QTest::qWait(2500);
        bool openedAgain=false;
        QTimer escape;
        escape.setSingleShot(true);
        QObject::connect(&escape,&QTimer::timeout,&win,[&]{
            if(auto* dialog=win.findChild<QDialog*>("sharePicker")){openedAgain=true;dialog->reject();}
        });
        escape.start(1200);
        stopped=false;
        chooseMusicApplication(&win,picked,[&](MusicApplication source){stopped=!source.pid;return true;});
        QVERIFY(stopped && !openedAgain);
        win.inCall=false;
    }
    void musicListenersPresentation(){
        const auto out=qEnvironmentVariable("NIMBO_MUSIC_SHOTS");
        if(out.isEmpty())QSKIP("Isolated visual fixture required");
        QTemporaryDir directory;QVERIFY(directory.isValid());
        DesktopWindow win(directory.path(),true);
        win.resize(1150,760);win.show();win.pages->setCurrentIndex(1);
        win.api.server=QUrl("http://127.0.0.1:9");
        win.callOrigin=win.api.server.toString();win.activeVoice=win.selected="music-fixture";
        win.kind="voice";win.view="room";win.inCall=win.musicSupported=true;
        win.callIdentity="local.sample";win.selfId="local";win.self={{"name","Аня"},{"id","local"}};
        win.voiceRoomName="Гостиная";win.title->setText(win.voiceRoomName);win.serverTitle->setText("Свои люди");
        win.stage->show();win.messages->hide();win.composer->hide();
        win.liveRoster=QJsonArray{
            QJsonObject{{"identity","local.sample"},{"name","Аня"}},
            QJsonObject{{"identity","remote.one"},{"name","Борис"}},
            QJsonObject{{"identity","remote.two"},{"name","Вера"}}};
        win.refreshDock();win.refreshStage();
        QVERIFY(!win.musicListenersStrip);
        win.musicSending=true;win.refreshDock();win.refreshStage();
        QTRY_VERIFY(win.musicListenersStrip && win.musicListenersStrip->isVisible());
        auto* strip=win.musicListenersStrip.data();QVERIFY(strip);
        auto* card=strip->parentWidget();QVERIFY(card);
        const auto initialGeometry=card->geometry();
        auto* overflow=strip->findChild<QPushButton*>("musicListenersOverflow");QVERIFY(overflow);
        const auto shown=[&]{
            auto buttons=strip->findChildren<QPushButton*>("musicListenerAvatar");
            buttons.removeIf([](const QPushButton* button){return !button->isVisible();});
            return buttons;
        };
        QVERIFY(shown().isEmpty() && !overflow->isVisible());
        QCOMPARE(strip->accessibleName(),QString("Слушатели · 0"));
        QVERIFY(card->grab().save(out+"/music-listeners-empty.png"));

        const QStringList names={"Алиса","Борис","Вера","Глеб","Дина","Егор","Жанна","Зоя","Игорь","Кира","Лев","Маша"};
        const QList<QColor> colors={"#396080","#925452","#568466","#695596","#ab7544","#477d80"};
        QJsonObject allListeners;
        const auto portrait=[&](int i,const QColor& color){
            QPixmap image(52,52);image.fill(color);
            QPainter painter(&image);painter.setPen(Qt::white);
            auto font=painter.font();font.setPixelSize(28);painter.setFont(font);
            painter.drawText(image.rect(),Qt::AlignCenter,names[i].left(1));
            win.avatars[QString("peer%1").arg(i)]=image;
        };
        for(int i=0;i<names.size();++i){
            if(i!=5)portrait(i,colors[i%colors.size()]);
            allListeners.insert(QString("peer%1.session").arg(i),names[i]);
        }
        win.musicListeners={{"peer0.session",names.first()}};
        win.syncMusicListeners();
        QTRY_COMPARE(shown().size(),1);
        auto* avatar=shown().first();
        const int firstAvatarX=25;
        QCOMPARE(avatar->x(),firstAvatarX);
        QCOMPARE(avatar->accessibleName(),names.first());
        QVERIFY(avatar->toolTip().isEmpty());
        QVERIFY(!overflow->isVisible());
        const auto oldImage=avatar->grab().toImage();
        portrait(0,"#8a604f");win.syncMusicListeners();
        QCOMPARE(shown().first(),avatar);
        QVERIFY(avatar->grab().toImage()!=oldImage);
        QVERIFY(card->grab().save(out+"/music-listeners-one.png"));

        win.musicListeners.insert("peer1.session",names[1]);win.syncMusicListeners();
        auto two=shown();
        std::sort(two.begin(),two.end(),[](auto* a,auto* b){return a->x()<b->x();});
        QCOMPARE(two.size(),2);
        QCOMPARE(two[0]->x(),firstAvatarX);
        QCOMPARE(two[1]->x(),firstAvatarX+18);
        QVERIFY(card->grab().save(out+"/music-listeners-two.png"));

        const auto enterAvatar=[](QPushButton* button){
            const QPoint local(button->width()/2,button->height()/2);
            button->setAttribute(Qt::WA_UnderMouse);
            QEnterEvent enter(local,button->mapTo(button->window(),local),button->mapToGlobal(local));
            QCoreApplication::sendEvent(button,&enter);
        };
        const auto leaveAvatar=[](QPushButton* button){
            button->setAttribute(Qt::WA_UnderMouse,false);
            QEvent leave(QEvent::Leave);
            QCoreApplication::sendEvent(button,&leave);
        };
        const auto beforeHover=two[0]->grab().toImage();
        const auto maskBeforeHover=two[0]->mask();
        enterAvatar(two[0]);
        auto* nickname=strip->findChild<QLabel*>("musicListenerNickname");QVERIFY(nickname && nickname->isVisible());
        QCOMPARE(nickname->text(),names[0]);
        QCOMPARE(two[0]->grab().toImage(),beforeHover);
        QCOMPARE(two[0]->mask(),maskBeforeHover);
        const auto hintAt=card->mapFromGlobal(nickname->pos());
        QPixmap hoverShot(card->width(),qMax(card->height(),hintAt.y()+nickname->height())+3);
        hoverShot.fill(QColor("#080808"));
        QPainter hoverPainter(&hoverShot);
        hoverPainter.drawPixmap(0,0,card->grab());
        hoverPainter.setClipRegion(nickname->mask().translated(hintAt));
        hoverPainter.drawPixmap(hintAt,nickname->grab());
        hoverPainter.end();
        QVERIFY(hoverShot.save(out+"/music-listener-nickname.png"));
        leaveAvatar(two[0]);QVERIFY(!nickname->isVisible());
        enterAvatar(two[1]);QVERIFY(nickname->isVisible());
        QCOMPARE(nickname->text(),names[1]);
        enterAvatar(two[0]);leaveAvatar(two[1]);
        QVERIFY(nickname->isVisible());QCOMPARE(nickname->text(),names[0]);
        leaveAvatar(two[0]);QVERIFY(!nickname->isVisible());
        QApplication::setActiveWindow(&win);
        two[0]->setFocus(Qt::TabFocusReason);
        QTRY_VERIFY(two[0]->hasFocus());
        QTest::keyClick(two[0],Qt::Key_Tab);
        QVERIFY(two[1]->hasFocus());
        QVERIFY(nickname->isVisible());QCOMPARE(nickname->text(),names[1]);
        QTest::keyClick(two[1],Qt::Key_Escape);QVERIFY(!nickname->isVisible());
        QTest::keyClick(two[1],Qt::Key_Backtab,Qt::ShiftModifier);
        QVERIFY(two[0]->hasFocus());
        QVERIFY(nickname->isVisible());QCOMPARE(nickname->text(),names[0]);
        win.setFocus(Qt::OtherFocusReason);QVERIFY(!nickname->isVisible());

        allListeners.insert("peer0.second-device",names.first());
        win.musicListeners=allListeners;win.syncMusicListeners();
        QCOMPARE(win.musicListenersStrip.data(),strip);
        QCOMPARE(card->geometry(),initialGeometry);
        auto visible=shown();
        QVERIFY(visible.size()>1 && overflow->isVisible());
        std::sort(visible.begin(),visible.end(),[](auto* a,auto* b){return a->x()<b->x();});
        QCOMPARE(visible.first()->x(),firstAvatarX);
        QCOMPARE(overflow->x(),visible.last()->geometry().right()+6);
        QCOMPARE(overflow->text(),"+"+QString::number(names.size()-visible.size()));
        for(auto* button:visible)QVERIFY(names.contains(button->accessibleName()));
        QVERIFY(card->grab().save(out+"/music-listeners-overflow.png"));
        overflow->click();
        auto* popup=strip->findChild<QFrame*>("musicListenersPopup");QVERIFY(popup);
        QStringList hidden;
        for(auto* label:popup->findChildren<QLabel*>())hidden.append(label->text());
        QCOMPARE(hidden,names.mid(visible.size()));
        QVERIFY(popup->grab().save(out+"/music-listeners-popup.png"));
        QTest::keyClick(overflow,Qt::Key_Escape);
        QVERIFY(!popup->isVisible());
        const int wideCount=visible.size();
        card->setFixedWidth(142);
        visible=shown();
        QVERIFY(visible.size()<wideCount);
        QCOMPARE(overflow->text(),"+"+QString::number(names.size()-visible.size()));
        QFocusEvent focus(QEvent::FocusIn,Qt::TabFocusReason);QCoreApplication::sendEvent(overflow,&focus);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        popup=strip->findChild<QFrame*>("musicListenersPopup");QVERIFY(popup && popup->isVisible());
        QCOMPARE(popup->findChildren<QLabel*>().size(),names.size()-visible.size());
        QTest::keyClick(overflow,Qt::Key_Escape);
        win.musicListeners.remove("peer0.session");win.musicListeners.remove("peer0.second-device");
        win.syncMusicListeners();
        const auto remaining=shown();
        QVERIFY(std::none_of(remaining.cbegin(),remaining.cend(),[](const auto* button){return button->property("listenerId")=="peer0";}));
        win.musicSending=false;win.refreshStage();
        QVERIFY(!win.musicListenersStrip);
        win.inCall=false;
    }
    void musicListenersSwitch(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        const auto pid=qEnvironmentVariableIntValue("NIMBO_TEST_MUSIC_PLAYER");
        if(QUrl(url).host()!="127.0.0.1" || !pid)QSKIP("Isolated voice room and test audio process required");
        QTemporaryDir directory;QVERIFY(directory.isValid());
        DesktopWindow login(directory.path(),true);
        login.setAttribute(Qt::WA_DontShowOnScreen);login.show();
        login.address->setText(url);login.nickname->setText("Listener QA");
        login.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        login.loginButton->click();QTRY_VERIFY(!login.rooms.isEmpty());
        QString room;
        for(const auto& item:login.rooms){
            if(item.toObject()["kind"]=="voice"){room=item.toObject()["id"].toString();break;}
        }
        QVERIFY(!room.isEmpty());
        QJsonObject ticket;
        QString issue;
        bool ready=false;
        const auto request=[&](const QString& path,const QJsonObject& body){
            ready=false;
            login.api.request("POST",path,body,[&](QJsonObject data,QString error){ticket=data;issue=error;ready=true;});
        };
        MediaSession first,second,listener;
        struct Peer { MediaSession* session; QString identity,url,token; };
        Peer peers[]={{&first,{}, {}, {}},{&second,{}, {}, {}},{&listener,{}, {}, {}}};
        for(auto& peer:peers){
            request("/api/join?annotations=1",{{"room",room},{"name","Listener QA"}});
            QTRY_VERIFY_WITH_TIMEOUT(ready,4000);QVERIFY2(issue.isEmpty(),qPrintable(issue));
            MediaOptions options;
            options.synthetic=true;options.annotationData=true;options.url=ticket["url"].toString();options.token=ticket["token"].toString();
            peer.identity=ticket["identity"].toString();
            QSignalSpy state(peer.session,&VoiceEvents::connectedChanged);
            peer.session->start(options);QTRY_VERIFY_WITH_TIMEOUT(!state.isEmpty() && state.last().first().toBool(),12000);
            request("/api/voice-music",{{"room",room},{"identity",peer.identity},{"name","Listener QA"}});
            QTRY_VERIFY_WITH_TIMEOUT(ready,4000);QVERIFY2(issue.isEmpty(),qPrintable(issue));
            peer.url=ticket["url"].toString();peer.token=ticket["token"].toString();
        }
        QJsonObject a,b;
        connect(&first,&VoiceEvents::musicListenersChanged,this,[&](const QJsonObject& listeners){a=listeners;});
        connect(&second,&VoiceEvents::musicListenersChanged,this,[&](const QJsonObject& listeners){b=listeners;});
        QJsonArray options;
        connect(&listener,&VoiceEvents::musicStreamsChanged,this,[&](const QJsonArray& offers){options=offers;});
        first.setMusicProcess(peers[0].url,peers[0].token,pid,{},false,100);
        QTRY_VERIFY_WITH_TIMEOUT(first.activeMusicResources()>=4,8000);
        second.setMusicProcess(peers[1].url,peers[1].token,0,{},true,100);
        QTRY_VERIFY_WITH_TIMEOUT(second.activeMusicResources()>=1,8000);
        second.setMusicStream(peers[0].identity);
        listener.setMusicProcess(peers[2].url,peers[2].token,0,{},true,100);
        QTRY_COMPARE_WITH_TIMEOUT(options.size(),1,10000);
        listener.setMusicStream(peers[0].identity);
        QTRY_COMPARE_WITH_TIMEOUT(a.size(),2,12000);
        QVERIFY(a.contains(peers[1].identity) && a.contains(peers[2].identity));
        second.setMusicProcess({}, {},pid,{},true,100);
        QTRY_VERIFY_WITH_TIMEOUT(second.activeMusicResources()>=5,8000);
        QTRY_COMPARE_WITH_TIMEOUT(options.size(),2,8000);
        listener.setMusicStream(peers[1].identity);
        QTRY_COMPARE_WITH_TIMEOUT(a.size(),1,12000);
        QTRY_COMPARE_WITH_TIMEOUT(b.size(),1,12000);
        QVERIFY(a.contains(peers[1].identity) && b.contains(peers[2].identity));
        listener.stop();
        QTRY_VERIFY_WITH_TIMEOUT(b.isEmpty(),10000);
        second.setMusicProcess({}, {},0,{},false,100);
        QTRY_VERIFY_WITH_TIMEOUT(a.isEmpty(),10000);
        first.stop();second.stop();
    }
    void sendQualityReadout(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1")QSKIP("Requires isolated media server");
        QTemporaryDir dirA,dirB;
        DesktopWindow owner(dirA.path(),true),guest(dirB.path(),true);
        auto join=[&](DesktopWindow& client,const QString& name,const QString& code){
            client.resize(1264,784);client.show();client.address->setText(url);
            client.nickname->setText(name);client.password->setText(code);client.loginButton->click();
            QTRY_VERIFY(!client.rooms.isEmpty());client.openView("room");
            for(int i=0;i<client.channels->count();++i)
                if(client.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice"){
                    client.channels->setCurrentRow(i);break;
                }
            client.join();QTRY_VERIFY_WITH_TIMEOUT(client.inCall,12000);
        };
        join(owner,"Quality sender",qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        QVERIFY(owner.inCall);
        QString code;
        owner.api.request("POST","/api/invitations",{{"seconds",3600},{"singleUse",false}},
            [&](QJsonObject result,QString){code=result["code"].toString();});
        QTRY_VERIFY(!code.isEmpty());
        join(guest,"Quality receiver",code);QVERIFY(guest.inCall);
        auto* quality=owner.sendQuality;
        const QString automatic=UiText::Auto();
        const QString actual=automatic+" (360p)";
        QCOMPARE(quality->currentText(),automatic);QVERIFY(!quality->isVisible());
        owner.media->changeVideo(true,1,{},{},{});
        QTRY_COMPARE(owner.screenMode,1);
        QCOMPARE(quality->currentText(),automatic);
        QVERIFY(quality->isVisible());
        QTRY_COMPARE_WITH_TIMEOUT(guest.trackFrames.value(owner.callIdentity+"/screen").height(),360,12000);
        QTRY_COMPARE_WITH_TIMEOUT(quality->currentText(),actual,12000);
        QCOMPARE(quality->currentData(Ui::SelectSecondaryTextRole).toString(),QString("(360p)"));
        QVERIFY(quality->toolTip().contains(QString(UiText::ScreenSharing())));
        QCOMPARE(quality->currentData().toInt(),1080);
        const QSize fullSize=quality->size();
        const auto shots=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        if(!shots.isEmpty())owner.dock->grab().save(shots+"/quality.png");
        quality->setCurrentIndex(2);QCOMPARE(quality->currentText(),QString("720p"));
        QCOMPARE(quality->itemText(0),automatic);QCOMPARE(quality->size(),fullSize);
        quality->setCurrentIndex(0);QCOMPARE(quality->currentText(),actual);
        owner.media->changeVideo(false,1,{},{},{});
        QTRY_COMPARE(owner.cameraMode,1);QCOMPARE(quality->currentText(),automatic);
        QTRY_COMPARE_WITH_TIMEOUT(guest.trackFrames.value(owner.callIdentity+"/camera").height(),360,12000);
        QTRY_COMPARE_WITH_TIMEOUT(quality->currentText(),actual,12000);
        QVERIFY(quality->toolTip().contains(QString(UiText::Camera())));
        owner.media->changeVideo(false,0,{},{},{});
        QTRY_COMPARE(owner.cameraMode,0);QCOMPARE(quality->currentText(),automatic);
        QTRY_COMPARE_WITH_TIMEOUT(quality->currentText(),actual,12000);
        QVERIFY(quality->toolTip().contains(QString(UiText::ScreenSharing())));
        owner.resize(980,784);
        for(int i=0;i<owner.channels->count();++i)
            if(owner.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="text"){
                owner.channels->setCurrentRow(i);break;
            }
        QTRY_COMPARE(quality->size(),QSize(54,42));
        QCOMPARE(quality->currentText(),actual);QCOMPARE(owner.width(),980);
        if(!shots.isEmpty())owner.dock->grab().save(shots+"/quality-small.png");
        QVERIFY(quality->isVisible());QVERIFY(owner.joinButton->isVisible());
        owner.media->changeVideo(true,0,{},{},{});
        QTRY_COMPARE(owner.screenMode,0);QCOMPARE(quality->currentText(),automatic);QVERIFY(!quality->isVisible());
        guest.leaveCall();owner.leaveCall();QTRY_VERIFY(!owner.inCall && !guest.inCall);
    }
    void screenAudienceAndStage(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1")QSKIP("Requires isolated media server");
        QTemporaryDir dirA,dirB;
        DesktopWindow owner(dirA.path(),true),guest(dirB.path(),true);
        auto join=[&](DesktopWindow& client,const QString& name,const QString& code){
            if(qEnvironmentVariableIsSet("NIMBO_QA_CAPTURE_WINDOW"))client.setAttribute(Qt::WA_DontShowOnScreen);
            client.resize(1264,784);client.show();client.address->setText(url);
            client.nickname->setText(name);client.password->setText(code);client.loginButton->click();
            QTRY_VERIFY(!client.rooms.isEmpty());client.openView("room");
            for(int i=0;i<client.channels->count();++i)
                if(client.channels->item(i)->data(Qt::UserRole).toJsonObject()["kind"]=="voice"){
                    client.channels->setCurrentRow(i);break;
                }
            client.join();QTRY_VERIFY_WITH_TIMEOUT(client.inCall,12000);
        };
        join(owner,"Presenter",qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        QVERIFY(owner.inCall);
        QString code;
        owner.api.request("POST","/api/invitations",{{"seconds",3600},{"singleUse",false}},
            [&](QJsonObject result,QString){code=result["code"].toString();});
        QTRY_VERIFY(!code.isEmpty());
        join(guest,"Viewer",code);QVERIFY(guest.inCall);
        QTRY_VERIFY(owner.inkTransport && guest.inkTransport);
        QVERIFY(owner.screenViewers.isEmpty());
        const auto key=owner.callIdentity+"/screen";
        if(qEnvironmentVariableIsSet("NIMBO_QA_CAPTURE_WINDOW")){
            // Exercise only a disposable window. Never pick a monitor or an existing app.
            const auto label="Nimbo capture "+QUuid::createUuid().toString(QUuid::WithoutBraces);
            int unexpected=0;
            QObject observer;
            connect(guest.media.get(),&VoiceEvents::participantFrame,&observer,[&](const QString& id,bool screen,const QImage& frame){
                if(id!=owner.callIdentity || !screen || frame.isNull())return;
                const auto c=frame.pixelColor(frame.width()/2,frame.height()/2);
                if(!(c.green()>150 && c.red()<85 && c.blue()<120) && c.value()>24)++unexpected;
            });
            for(bool force:{false,true}){
                QProcess child;
                child.start(QCoreApplication::applicationFilePath(),{"--capture-target",label});
                auto cleanup=qScopeGuard([&]{if(child.state()!=QProcess::NotRunning){child.kill();child.waitForFinished(3000);}});
                QVERIFY(child.waitForStarted(3000));QVERIFY(child.waitForReadyRead(6000));
                QCOMPARE(child.readLine().trimmed(),QByteArray("painted"));
                QCapturableWindow target;
                for(const auto& candidate:QWindowCapture::capturableWindows())
                    if(candidate.description()==label){target=candidate;break;}
                QVERIFY(target.isValid());
                owner.media->changeVideo(true,4,{},{},target);
                QTRY_COMPARE_WITH_TIMEOUT(owner.screenMode,4,5000);
                QTRY_VERIFY_WITH_TIMEOUT(guest.trackFrames.contains(key),12000);
                const auto image=guest.trackFrames.value(key);
                QVERIFY(image.pixelColor(image.width()/2,image.height()/2).green()>150);
                guest.viewTrack(key,label);
                owner.media->setScreenAudio(true);
                QTest::qWait(400);
                qInfo()<<"window audio resources before close"<<owner.media->activeScreenAudioResources();
                if(force)child.kill();else child.terminate();
                QTRY_COMPARE_WITH_TIMEOUT(child.state(),QProcess::NotRunning,4000);
                QTRY_COMPARE_WITH_TIMEOUT(owner.screenMode,0,4000);
                QTRY_VERIFY_WITH_TIMEOUT(!guest.trackFrames.contains(key) && !guest.viewer->isVisible(),6000);
                QCOMPARE(owner.media->activeScreenAudioResources(),0);
                QCOMPARE(owner.media->activeEncoderQueues(),0);
                QVERIFY(owner.inCall && guest.inCall);
                QCOMPARE(unexpected,0);
            }
            guest.leaveCall();owner.leaveCall();QTRY_VERIFY(!owner.inCall && !guest.inCall);return;
        }
        owner.media->changeVideo(true,1,{},{},{});
        QTRY_VERIFY_WITH_TIMEOUT(guest.trackFrames.contains(key),12000);
        QTRY_VERIFY(guest.visibleScreens().contains(owner.callIdentity));
        QTRY_VERIFY_WITH_TIMEOUT(owner.screenViewers.contains(guest.callIdentity),8000);
        // Synthetic mode deliberately omits the local preview. Use the decoded remote frame to exercise the tile.
        owner.frameArrived({},true,guest.trackFrames.value(key));
        QTRY_VERIFY(owner.screenViewersStrip && owner.screenViewersStrip->isVisible());
        QCOMPARE(owner.screenViewersStrip->findChildren<QPushButton*>("musicListenerAvatar").size(),1);
        guest.viewTrack(key,"Presenter");
        QTRY_VERIFY(guest.viewer && guest.viewer->isVisible());
        QVERIFY(!guest.viewer->isWindow());
        QTRY_COMPARE(guest.viewer->geometry(),QRect(guest.stage->mapTo(&guest,QPoint()),guest.stage->size()));
        QVERIFY(!guest.viewer->geometry().intersects(QRect(guest.dock->mapTo(&guest,QPoint()),guest.dock->size())));
        for(bool visible:{true,false,true}){
            guest.setMemberPanel(visible,true);
            QTRY_COMPARE(guest.rosterProgress,visible?1.:0.);
            QTRY_COMPARE(guest.viewer->geometry(),QRect(guest.stage->mapTo(&guest,QPoint()),guest.stage->size()));
        }
        guest.setMemberPanel(false,false);
        QTRY_COMPARE(guest.viewer->geometry(),QRect(guest.stage->mapTo(&guest,QPoint()),guest.stage->size()));
        const auto out=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        if(!out.isEmpty()){
            QVERIFY(owner.grab().save(out+"/audience.png"));
            QVERIFY(guest.grab().save(out+"/stage.png"));
        }
        guest.hide();QTRY_VERIFY_WITH_TIMEOUT(owner.screenViewers.isEmpty(),5000);
        guest.show();QTRY_VERIFY_WITH_TIMEOUT(owner.screenViewers.size()==1,5000);
        owner.media->changeVideo(true,0,{},{},{});
        QTRY_VERIFY(owner.screenViewers.isEmpty());
        QTRY_VERIFY(!guest.trackFrames.contains(key) && !guest.viewer->isVisible());
        QVERIFY(owner.inCall && guest.inCall);
        guest.leaveCall();owner.leaveCall();
        QTRY_VERIFY(!owner.inCall && !guest.inCall);
    }
    void remoteCameraViewer() {
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(url.isEmpty())QSKIP("Isolated LiveKit and Nimbo server required");
        QTemporaryDir receiverDir,senderDir;
        QVERIFY(receiverDir.isValid() && senderDir.isValid());
        DesktopWindow receiver(receiverDir.path(),true),sender(senderDir.path(),true);
        receiver.resize(1264,784);receiver.show();
        sender.setAttribute(Qt::WA_DontShowOnScreen);sender.show();
        const auto signIn=[&](DesktopWindow& client,const QString& name,const QString& code){
            client.address->setText(url);client.nickname->setText(name);
            client.password->setText(code);client.loginButton->click();
        };
        signIn(receiver,"Camera receiver",qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        QTRY_VERIFY_WITH_TIMEOUT(!receiver.rooms.isEmpty(),10000);
        QString invite,error;
        receiver.api.request("POST","/api/invitations",{{"seconds",3600},{"singleUse",false}},
            [&](QJsonObject result,QString issue){invite=result.value("code").toString();error=issue;});
        QTRY_VERIFY_WITH_TIMEOUT(!invite.isEmpty() || !error.isEmpty(),5000);
        QVERIFY2(error.isEmpty(),qPrintable(error));
        signIn(sender,"Camera sender",invite);
        QTRY_VERIFY_WITH_TIMEOUT(!sender.rooms.isEmpty(),10000);
        const auto select=[&](DesktopWindow& client,const QString& kind){
            for(int i=0;i<client.channels->count();++i)
                if(client.channels->item(i)->data(Qt::UserRole).toJsonObject().value("kind")==kind){
                    client.channels->setCurrentRow(i);
                    return;
                }
            QFAIL("Missing test channel");
        };
        receiver.openView("room");sender.openView("room");
        select(receiver,"voice");select(sender,"voice");receiver.join();sender.join();
        QTRY_VERIFY_WITH_TIMEOUT(receiver.inCall && sender.inCall,20000);
        QCOMPARE(receiver.activeVoice,sender.activeVoice);
        QTRY_COMPARE_WITH_TIMEOUT(receiver.liveRoster.size(),1,7000);
        QCOMPARE(receiver.view,QString("room"));
        QCOMPARE(receiver.selected,receiver.activeVoice);
        receiver.activateWindow();
        QTRY_VERIFY(receiver.isActiveWindow());
        const auto track=sender.callIdentity+"/camera",ownTrack=receiver.callIdentity+"/camera";
        const auto cameraButton=[&]()->QPushButton*{
            const auto card=receiver.frameHosts.value(track);
            return card?card->findChild<QPushButton*>("cameraCardExpand"):nullptr;
        };
        sender.media->changeVideo(false,1,{},{},{});
        QTRY_VERIFY_WITH_TIMEOUT(receiver.trackFrames.contains(track),10000);
        QTRY_VERIFY(cameraButton());
        QVERIFY(!receiver.frameHosts.value(ownTrack)->findChild<QPushButton*>("cameraCardExpand"));
        QCOMPARE(cameraButton()->geometry(),QRect(cameraButton()->parentWidget()->width()-42,10,32,32));
        QCOMPARE(cameraButton()->accessibleName(),QString("Развернуть камеру: Camera sender"));
        QTest::mouseClick(cameraButton(),Qt::LeftButton);
        QTRY_VERIFY(receiver.viewer && receiver.viewer->isVisible());
        auto* viewer=receiver.viewer;
        auto* surface=static_cast<StreamSurface*>(viewer->findChild<QWidget*>("streamSurface"));
        QVERIFY(surface);
        QCOMPARE(viewer->track,track);
        QVERIFY(viewer->width()>cameraButton()->parentWidget()->width());
        QCOMPARE(viewer->accessibleName(),QString("Просмотр камеры"));
        QCOMPARE(viewer->findChildren<QPushButton*>().count(),3);
        for(auto* button:viewer->findChildren<QPushButton*>())
            QCOMPARE(button->isVisible(),button->accessibleName()=="Закрыть просмотр камеры");
        const auto initialFrame=surface->frame.cacheKey();
        QTRY_VERIFY(!surface->frame.isNull() && surface->frame.cacheKey()!=initialFrame);
        const auto output=qEnvironmentVariable("NIMBO_QA_CAMERA_VIEWER_OUTPUT");
        if(!output.isEmpty())QVERIFY(viewer->grab().save(output+"/camera-viewer-ru.png"));
        QTest::keyClick(viewer,Qt::Key_Escape);
        QTRY_VERIFY(!viewer->isVisible() && surface->frame.isNull() && cameraButton()->hasFocus());
        QVERIFY(receiver.inCall && sender.inCall && receiver.trackFrames.contains(track));
        if(!output.isEmpty())QVERIFY(receiver.grab().save(output+"/camera-card-ru.png"));

        receiver.resize(850,receiver.height());
        receiver.profile["language"]="en";receiver.applyProfileLanguage();receiver.refreshStage();
        QTRY_VERIFY(cameraButton());
        QCOMPARE(cameraButton()->accessibleName(),QString("Expand camera: Camera sender"));
        QTest::keyClick(cameraButton(),Qt::Key_Space);
        QTRY_VERIFY(viewer->isVisible());
        QCOMPARE(viewer->accessibleName(),QString("Camera viewer"));
        QPushButton* close=nullptr;
        for(auto* button:viewer->findChildren<QPushButton*>())
            if(button->accessibleName()=="Close camera viewer")close=button;
        QVERIFY(close && close->isVisible());
        if(!output.isEmpty())QVERIFY(viewer->grab().save(output+"/camera-viewer-en.png"));
        QTest::mouseClick(close,Qt::LeftButton);
        QTRY_VERIFY(!viewer->isVisible() && cameraButton()->hasFocus());

        QTest::mouseClick(cameraButton(),Qt::LeftButton);
        QTRY_VERIFY(viewer->isVisible());
        sender.media->changeVideo(false,0,{},{},{});
        QTRY_VERIFY_WITH_TIMEOUT(!viewer->isVisible() && surface->frame.isNull()
                                 && !cameraButton() && !receiver.trackFrames.contains(track),10000);
        QVERIFY(receiver.inCall && sender.inCall);
        sender.media->changeVideo(false,1,{},{},{});
        QTRY_VERIFY_WITH_TIMEOUT(cameraButton(),10000);
        QVERIFY(!viewer->isVisible());
        QTest::mouseClick(cameraButton(),Qt::LeftButton);
        QTRY_VERIFY(viewer->isVisible());
        select(receiver,"text");
        QTRY_VERIFY(!viewer->isVisible() && surface->frame.isNull());
        QVERIFY(receiver.inCall && sender.inCall);
        select(receiver,"voice");
        QTRY_VERIFY(cameraButton());
        QTest::mouseClick(cameraButton(),Qt::LeftButton);
        QTRY_VERIFY(viewer->isVisible());
        sender.leaveCall();
        QTRY_VERIFY_WITH_TIMEOUT(!viewer->isVisible() && surface->frame.isNull() && !cameraButton(),10000);
        QVERIFY(receiver.inCall);
        receiver.leaveCall();
        QTRY_VERIFY(!receiver.inCall && !sender.inCall);
        UiText::setLanguage("ru");
    }

    void channelEditorUnified(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");if(url.isEmpty())QSKIP("Isolated server required");
        QTemporaryDir directory;DesktopWindow win(directory.path(),true);win.setAttribute(Qt::WA_DontShowOnScreen);win.show();
        win.address->setText(url);win.nickname->setText("Channel QA");win.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));win.loginButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!win.rooms.isEmpty(),10000);
        if(win.workspace["voiceChat"].toBool()){
            const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
            win.resize(1150,780);win.openView("channels");
            const auto voice=std::find_if(win.rooms.constBegin(),win.rooms.constEnd(),[](const QJsonValue& v){return v.toObject()["kind"]=="voice";});
            QVERIFY(voice!=win.rooms.constEnd());
            const auto title=(*voice).toObject()["name"].toString();
            const auto button=[&](QString label)->QPushButton*{
                for(auto* b:win.findChildren<QPushButton*>())if(b->isVisibleTo(&win)&&b->accessibleName()==label)return b;
                return nullptr;
            };
            QTest::qWait(180);
            if(!dir.isEmpty())win.grab().save(dir+"/channels-before.png");
            QTRY_VERIFY_WITH_TIMEOUT(button("Изменить "+title),3000);
            auto* edit=button("Изменить "+title);
            const auto before=edit->parentWidget()->geometry();
            QCOMPARE(win.networkDot->size(),QSize(10,10));
            edit->click();QTest::qWait(120);
            auto* save=button("Сохранить канал");QVERIFY(save);
            auto* row=save->parentWidget()->parentWidget();
            QCOMPARE(row->objectName(),QString("channelEntry"));
            auto* editor=row->findChild<QLineEdit*>();QVERIFY(editor);
            for(int width:{1150,1440,1051,980,730,1150}){
                if(width==730)editor->setText(QString(60,QChar('W')));
                else editor->setText(title);
                win.resize(width,780);QTest::qWait(80);
                if(!dir.isEmpty())win.grab().save(dir+"/channels-edit-"+QString::number(width)+".png");
                if(width==1150)QCOMPARE(row->geometry(),before);
                for(auto* widget:row->findChildren<QWidget*>()){
                    if(!widget->isVisibleTo(row)||!dynamic_cast<QAbstractButton*>(widget))continue;
                    QVERIFY(row->rect().contains(QRect(widget->mapTo(row,QPoint()),widget->size())));
                }
                if(width>=1150)QCOMPARE(row->height(),52);
                const auto pixel=editor->mapTo(row,QPoint(-2,editor->height()/2));
                const auto shot=row->grab();
                QCOMPARE(shot.toImage().pixelColor(pixel*shot.devicePixelRatio()),QColor("#171717"));
            }
            auto* cancel=button("Отменить изменения канала");QVERIFY(cancel);cancel->click();
            const auto firstId=win.workspace["sectionOrder"].toArray().first().toString();
            const auto section=Ui::byId(win.workspace["sections"].toArray(),firstId)["name"].toString();
            QTRY_VERIFY_WITH_TIMEOUT(button("Изменить секцию "+section),2000);
            auto* rename=button("Изменить секцию "+section);
            auto* block=rename->parentWidget()->parentWidget()->parentWidget();
            const auto firstTop=block->findChild<QWidget*>("channelEntry")->mapTo(&win,QPoint()).y();
            rename->click();
            QTRY_VERIFY_WITH_TIMEOUT(button("Сохранить название секции"),2000);
            auto* accept=button("Сохранить название секции");
            auto* input=accept->parentWidget()->findChild<QLineEdit*>();QVERIFY(input);
            input->clear();accept->click();
            QTRY_VERIFY_WITH_TIMEOUT(button("Изменить секцию Без названия 1"),5000);
            auto* blank=button("Изменить секцию Без названия 1");
            QVERIFY(blank->text().isEmpty());
            QTest::qWait(100);
            if(!dir.isEmpty())win.grab().save(dir+"/channels-blank.png");
            auto* blankBlock=blank->parentWidget()->parentWidget()->parentWidget();
            QCOMPARE(blankBlock->findChild<QWidget*>("channelEntry")->mapTo(&win,QPoint()).y(),firstTop);
            blank->click();QTRY_VERIFY_WITH_TIMEOUT(button("Сохранить название секции"),2000);
            accept=button("Сохранить название секции");
            input=accept->parentWidget()->findChild<QLineEdit*>();QVERIFY(input);
            QVERIFY(input->text().isEmpty());input->setText(section);accept->click();
            QTRY_VERIFY_WITH_TIMEOUT(button("Изменить секцию "+section),5000);
        }
        channelChanges(win);
    }
    void recentRoleColorSaved(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1")QSKIP("Isolated server required");
        QTemporaryDir root;
        auto window=std::make_unique<DesktopWindow>(root.path(),true);
        auto& w=*window;w.resize(1360,820);w.show();
        w.address->setText(url);w.nickname->setText("Атлас");
        w.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));w.loginButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.rooms.isEmpty(),10000);
        const auto path=root.path()+"/desktop.ini";
        const auto edit=QString(UiText::EditRole())+Ui::byId(w.workspace["roles"].toArray(),"owner")["name"].toString();
        auto open=[&]{
            w.openView("roles");QTest::qWait(180);
            QPushButton* editRole=nullptr;
            for(auto* button:w.findChildren<QPushButton*>())if(button->isVisible()&&button->accessibleName()==edit)editRole=button;
            QVERIFY(editRole);editRole->click();QTest::qWait(120);
            auto* row=w.findChild<QWidget*>("roleColorPanel");QVERIFY(row);
            row->findChild<QPushButton*>()->click();
        };
        open();
        auto* popup=w.findChild<QFrame*>("rolePicker");QVERIFY(popup&&popup->isVisible());
        auto* hex=popup->findChild<QLineEdit*>();QVERIFY(hex);
        const auto savedColor=Ui::byId(w.workspace["roles"].toArray(),"owner")["color"].toString();
        const QStringList defaults{"#ff9999","#ffb680","#ffda76","#b6ea86","#72dfb5",
                                   "#70d9ee","#84baff","#a6a5ff","#d5a0ff","#fa9dcb"};
        const auto colors=[&]{
            QStringList result;
            for(auto* chip:popup->findChildren<QPushButton*>("roleColorChip"))
                result.append(chip->toolTip());
            return result;
        };
        QCOMPARE(colors(),defaults);
        const auto chips=popup->findChildren<QPushButton*>("roleColorChip");
        QCOMPARE(chips.size(),10);
        auto* reset=popup->findChild<QPushButton*>("roleDefaultColor");QVERIFY(reset);
        QCOMPARE(reset->y(),chips.first()->y());
        QVERIFY(reset->x()>chips.last()->x());
        QVERIFY(chips.first()->y()>popup->findChild<QWidget*>("roleSpectrum")->geometry().bottom());
        QVERIFY(chips.first()->geometry().bottom()<hex->y());
        for(auto* chip:chips){QCOMPARE(chip->y(),chips.first()->y());QVERIFY(Ui::validRoleColor(chip->toolTip()));}
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        if(!dir.isEmpty())QVERIFY(popup->grab().save(dir+"/palette-initial.png"));
        QTest::mouseClick(chips.first(),Qt::LeftButton);
        QTest::keyClick(hex,Qt::Key_Escape);
        QVERIFY(RoleColors::recent(path).isEmpty());
        w.findChild<QWidget*>("roleColorPanel")->findChild<QPushButton*>()->click();
        hex->selectAll();QTest::keyClicks(hex,"aaccff");
        QCOMPARE(Ui::byId(w.workspace["roles"].toArray(),"owner")["color"].toString(),savedColor);
        QCOMPARE(RoleColors::recent(path),QStringList{});
        if(!dir.isEmpty())QVERIFY(w.grab().save(dir+"/role-live-preview.png"));
        QTest::keyClick(hex,Qt::Key_Return);
        QVERIFY(!popup->isVisible());QCOMPARE(RoleColors::recent(path),QStringList{"#aaccff"});
        QCOMPARE(Ui::byId(w.workspace["roles"].toArray(),"owner")["color"].toString(),savedColor);
        QPushButton* save=nullptr;
        for(auto* button:w.findChildren<QPushButton*>())if(button->isVisible()&&button->text()==UiText::Save())save=button;
        QVERIFY(save&&save->isEnabled());save->click();
        QTRY_COMPARE(Ui::byId(w.workspace["roles"].toArray(),"owner")["color"].toString(),QString("#aaccff"));
        QCOMPARE(RoleColors::recent(path),QStringList{"#aaccff"});
        w.openView("room");QTest::qWait(120);open();
        popup=w.findChild<QFrame*>("rolePicker");QVERIFY(popup&&popup->isVisible());
        QCOMPARE(colors().first(),QString("#aaccff"));QCOMPARE(colors().size(),10);
        if(!dir.isEmpty())w.grab().save(dir+"/saved-color.png");
        auto* row=w.findChild<QWidget*>("roleColorPanel");QVERIFY(row);
        QCOMPARE(row->height(),34);
        qInfo()<<"color row"<<row->geometry()<<"card"<<row->parentWidget()->geometry();
        QVERIFY(row->parentWidget()->height()>=row->y()+row->height()+12);
        auto* field=row->findChild<QLineEdit*>();QVERIFY(field);
        QTest::keyClick(popup->findChild<QLineEdit*>(),Qt::Key_Escape);
        field->setFocus();field->selectAll();QTest::keyClicks(field,"#bbeeaa");
        QCOMPARE(RoleColors::recent(path),QStringList{"#aaccff"});
        save=nullptr;
        for(auto* button:w.findChildren<QPushButton*>())if(button->isVisible()&&button->text()==UiText::Save())save=button;
        QVERIFY(save&&save->isEnabled());save->click();
        QTRY_COMPARE(Ui::byId(w.workspace["roles"].toArray(),"owner")["color"].toString(),QString("#bbeeaa"));
        QCOMPARE(RoleColors::recent(path),(QStringList{"#bbeeaa","#aaccff"}));
        w.openView("room");QTest::qWait(120);open();
        popup=w.findChild<QFrame*>("rolePicker");QVERIFY(popup&&popup->isVisible());
        QCOMPARE(colors().mid(0,2),(QStringList{"#bbeeaa","#aaccff"}));
        reset=popup->findChild<QPushButton*>("roleDefaultColor");QVERIFY(reset);
        QTest::mouseClick(reset,Qt::LeftButton);
        QVERIFY(w.findChild<QWidget*>("roleColorPanel")->findChild<QLineEdit*>()->text().isEmpty());
        QCOMPARE(RoleColors::recent(path),(QStringList{"#bbeeaa","#aaccff"}));
        QVERIFY(!popup->isVisible());
        window.reset();
        QProcess restart;
        auto env=QProcessEnvironment::systemEnvironment();env.insert("NIMBO_QA_ROLE_RESTART",root.path());
        restart.setProcessEnvironment(env);
        const auto report=dir.isEmpty()?root.path()+"/role-restart.txt":dir+"/role-restart.txt";
        restart.start(QCoreApplication::applicationFilePath(),{"rolePaletteAfterRestart","-o",report+",txt"});
        QVERIFY(restart.waitForStarted(5000));
        QTRY_COMPARE_WITH_TIMEOUT(restart.state(),QProcess::NotRunning,20000);
        QFile result(report);QVERIFY(result.open(QIODevice::ReadOnly));
        QVERIFY2(restart.exitStatus()==QProcess::NormalExit&&restart.exitCode()==0,result.readAll().constData());
    }
    void rolePaletteAfterRestart(){
        const auto path=qEnvironmentVariable("NIMBO_QA_ROLE_RESTART");
        if(path.isEmpty())QSKIP("Run from recentRoleColorSaved");
        const auto ini=path+"/desktop.ini";
        QCOMPARE(RoleColors::recent(ini),(QStringList{"#bbeeaa","#aaccff"}));
        DesktopWindow w(path,true);w.resize(1360,820);w.show();
        if(w.pages->currentWidget()==w.localHome && w.switchTarget.isEmpty()){
            auto* server=w.localHome->findChild<QPushButton*>("openSavedServer");QVERIFY(server);server->click();
        }
        QTRY_VERIFY_WITH_TIMEOUT(!w.rooms.isEmpty(),10000);
        w.openView("roles");QTest::qWait(180);
        const auto edit=QString(UiText::EditRole())+Ui::byId(w.workspace["roles"].toArray(),"owner")["name"].toString();
        QPushButton* button=nullptr;
        for(auto* candidate:w.findChildren<QPushButton*>())if(candidate->isVisible()&&candidate->accessibleName()==edit)button=candidate;
        QVERIFY(button);button->click();QTest::qWait(120);
        auto* row=w.findChild<QWidget*>("roleColorPanel");QVERIFY(row);row->findChild<QPushButton*>()->click();
        auto* popup=w.findChild<QFrame*>("rolePicker");QVERIFY(popup&&popup->isVisible());
        const auto chips=popup->findChildren<QPushButton*>("roleColorChip");QCOMPARE(chips.size(),10);
        QCOMPARE(chips[0]->toolTip(),QString("#bbeeaa"));QCOMPARE(chips[1]->toolTip(),QString("#aaccff"));
        QCOMPARE(row->findChild<QLineEdit*>()->text(),QString("#bbeeaa"));
    }
    void channelRoleLifecycle(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(QUrl(url).host()!="127.0.0.1")QSKIP("Isolated server required");
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        QTemporaryDir a,b;DesktopWindow owner(a.path(),true),guest(b.path(),true);
        const auto login=[&](DesktopWindow& w,QString user,QString code){
            w.resize(1440,900);w.show();w.address->setText(url);w.nickname->setText(user);
            w.password->setText(code);w.loginButton->click();QTRY_VERIFY_WITH_TIMEOUT(!w.rooms.isEmpty(),10000);
        };
        login(owner,"Атлас",qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        if(!owner.workspace["channelVisibility"].toBool())QSKIP("Not supported by prior server");
        QString code;owner.api.request("POST","/api/invitations",{{"seconds",3600},{"singleUse",false}},
            [&](QJsonObject data,QString){code=data["code"].toString();});
        QTRY_VERIFY(!code.isEmpty());login(guest,"Луна",code);QVERIFY(!guest.selfId.isEmpty());
        owner.refresh();QTRY_VERIFY(!Ui::byId(owner.workspace["members"].toArray(),guest.selfId).isEmpty());
        QJsonObject channel;
        for(const auto v:owner.rooms)if(v.toObject()["kind"]=="voice"){channel=v.toObject();break;}
        const auto id=channel["id"].toString();QVERIFY(!id.isEmpty());
        const auto findButton=[&](QString name)->QPushButton*{
            for(auto* btn:owner.findChildren<QPushButton*>())if(btn->isVisibleTo(&owner)&&btn->accessibleName()==name)return btn;
            return nullptr;
        };
        owner.openView("channels");
        const auto edit=QString(UiText::Edit2())+channel["name"].toString();
        QTRY_VERIFY(findButton(edit));findButton(edit)->click();QTest::qWait(200);
        auto* trigger=findButton(UiText::WhoCanView());QVERIFY(trigger);trigger->click();
        QCheckBox* choice=nullptr;
        for(auto* c:owner.findChildren<QCheckBox*>())
            if(c->isVisibleTo(&owner)&&c->property("visibility").toBool()&&c->property("roleId").toString()=="moderator")choice=c;
        QVERIFY(choice);choice->click();QTest::qWait(100);
        if(!dir.isEmpty())owner.grab().save(dir+"/access.png");
        QTest::keyClick(choice,Qt::Key_Escape);
        auto* save=findButton(UiText::SaveChannel());QVERIFY(save);save->click();
        QTRY_COMPARE(Ui::byId(owner.rooms,id)["viewRoleIds"].toArray(),QJsonArray{"moderator"});
        QCOMPARE(Ui::byId(owner.rooms,id)["posting"],channel["posting"]);
        guest.refresh();QTRY_VERIFY_WITH_TIMEOUT(Ui::byId(guest.rooms,id).isEmpty(),10000);
        owner.openView("room");owner.setMemberPanel(true,false);
        auto memberRow=[](DesktopWindow& window,const QString& id)->QListWidgetItem*{
            for(int i=0;i<window.members->count();++i)if(window.members->item(i)->data(Qt::UserRole)==id)return window.members->item(i);
            return nullptr;
        };
        auto ownerClickGuest=[&]{
            auto* row=memberRow(owner,guest.selfId);QVERIFY(row);
            QTest::mouseClick(owner.members->viewport(),Qt::LeftButton,Qt::NoModifier,owner.members->visualItemRect(row).center());
        };
        ownerClickGuest();
        QPointer<QFrame> panel=owner.findChild<QFrame*>("participantMenu");QVERIFY(panel);
        QVERIFY(!panel->isWindow());QCOMPARE(panel->window(),&owner);
        QTest::qWait(350);QVERIFY(panel&&panel->isVisible());
        owner.refresh();QTest::qWait(350);QVERIFY(panel&&panel->isVisible());
        auto* add=panel->findChild<QPushButton*>("addMemberRole");QVERIFY(add);QTest::mouseClick(add,Qt::LeftButton);
        auto* choices=panel->findChild<QFrame*>("participantRoleChoices");QVERIFY(choices&&choices->isVisible());
        QVERIFY(!choices->isWindow());QCOMPARE(choices->window(),&owner);
        QTest::qWait(300);QVERIFY(panel&&panel->isVisible()&&choices->isVisible());
        QVERIFY(panel->rect().contains(QRect(choices->mapTo(panel,QPoint()),choices->size())));
        QPushButton* act=nullptr;for(auto* i:choices->findChildren<QPushButton*>())if(i->property("roleId")=="moderator")act=i;
        QVERIFY(act);QTest::mouseClick(act,Qt::LeftButton);
        QTRY_VERIFY(Ui::byId(owner.workspace["members"].toArray(),guest.selfId)["roleIds"].toArray().contains("moderator"));
        QTRY_VERIFY(panel&&panel->isVisible());
        panel->close();QTRY_VERIFY(!owner.findChild<QFrame*>("participantMenu"));
        guest.refresh();QTRY_VERIFY_WITH_TIMEOUT(!Ui::byId(guest.rooms,id).isEmpty(),10000);
        for(int i=0;i<guest.channels->count();++i)if(guest.channels->item(i)->data(Qt::UserRole).toJsonObject()["id"]==id)guest.channels->setCurrentRow(i);
        guest.join();QTRY_VERIFY_WITH_TIMEOUT(guest.inCall,12000);QCOMPARE(guest.activeVoice,id);
        guest.compose->setPlainText("Local test draft");QVERIFY(guest.drafts.contains(id));
        QTest::qWait(180);if(!dir.isEmpty())guest.channels->grab().save(dir+"/restricted-channel.png");
        guest.setMemberPanel(true,false);
        auto* ownRow=memberRow(guest,guest.selfId);QVERIFY(ownRow);
        QTest::mouseClick(guest.members->viewport(),Qt::LeftButton,Qt::NoModifier,guest.members->visualItemRect(ownRow).center());
        auto* ownCard=guest.findChild<QFrame*>("participantMenu");QVERIFY(ownCard&&ownCard->isVisible());
        QVERIFY(!ownCard->findChild<QPushButton*>("addMemberRole"));
        QVERIFY(!ownCard->findChild<QPushButton*>("removeMemberRole"));
        QVERIFY(!ownCard->findChild<QSlider*>());
        ownCard->close();QTRY_VERIFY(!guest.findChild<QFrame*>("participantMenu"));
        ownerClickGuest();
        auto* remove=owner.findChild<QPushButton*>("removeMemberRole");QVERIFY(remove);remove->click();
        QTRY_VERIFY(!Ui::byId(owner.workspace["members"].toArray(),guest.selfId)["roleIds"].toArray().contains("moderator"));
        guest.refresh();QTRY_VERIFY_WITH_TIMEOUT(Ui::byId(guest.rooms,id).isEmpty(),10000);
        QTRY_VERIFY_WITH_TIMEOUT(!guest.inCall,12000);QVERIFY(guest.selected!=id);QVERIFY(!guest.drafts.contains(id));
    }
    void roleColumnsAndOverlay(){
        QTemporaryDir root;DesktopWindow w(root.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(2200,920);w.show();
        w.pages->setCurrentIndex(1);w.openView("room");
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        const QJsonObject me{{"id","atlas"},{"name","Атлас"},{"role","owner"}};
        const QJsonObject guest{{"id","luna"},{"name","Луна"},{"role","member"},{"roleIds",QJsonArray{"studio","sky"}}};
        const QJsonArray roles{QJsonObject{{"id","owner"},{"name","Владелец"},{"color","#aaaaff"}},
            QJsonObject{{"id","member"},{"name","Участник"},{"color",""}},
            QJsonObject{{"id","studio"},{"name","Студия"},{"color","#74dbb7"}},
            QJsonObject{{"id","sky"},{"name","Художник"},{"color","#f5c4aa"}},
            QJsonObject{{"id","moderator"},{"name","Модератор"},{"color","#e5d2fa"}}};
        w.renderWorkspace({{"name","Тихая гавань"},{"selfId","atlas"},{"members",QJsonArray{me,guest}},
                           {"roles",roles},{"onlineMembers",QJsonArray{"luna"}},{"voiceChat",true}});
        w.openView("roles");QTest::qWait(250);
        auto* a=w.findChild<QWidget*>("roleDefinitions");auto* b=w.findChild<QWidget*>("roleMembers");QVERIFY(a&&b);
        auto* search=b->findChild<QLineEdit*>();QVERIFY(search);
        if(!dir.isEmpty())w.findChild<QWidget*>("roleColumns")->grab().save(dir+"/role-columns.png");
        QCOMPARE(a->y(),b->y());QVERIFY(b->x()>=a->width());
        search->setText("Луна");w.resize(1150,820);QTest::qWait(200);
        QVERIFY(b->y()>=a->height());QCOMPARE(search->text(),QString("Луна"));
        w.resize(2220,920);QTest::qWait(150);QCOMPARE(a->y(),b->y());QCOMPARE(search->text(),QString("Луна"));
        w.openView("room");w.setMemberPanel(true,false);QTest::qWait(90);
        auto memberRow=[&](QString id)->QListWidgetItem*{
            for(int i=0;i<w.members->count();++i)if(w.members->item(i)->data(Qt::UserRole)==id)return w.members->item(i);
            return nullptr;
        };
        auto* item=memberRow("luna");QVERIFY(item);
        auto* row=w.members->itemWidget(item);QVERIFY(row);
        auto* avatar=row->findChild<QLabel*>("memberAvatar");QVERIFY(avatar);
        QTest::mouseClick(row,Qt::LeftButton,Qt::NoModifier,avatar->mapTo(row,avatar->rect().center()));
        QTest::qWait(90);
        auto* panel=w.findChild<QFrame*>("participantMenu");QVERIFY(panel);
        QVERIFY(!panel->isWindow());QCOMPARE(panel->window(),&w);
        QPointer<QFrame> firstPanel=panel;QTest::qWait(350);
        QVERIFY(firstPanel&&firstPanel->isVisible());
        QTest::mouseClick(panel,Qt::LeftButton,Qt::NoModifier,QPoint(8,8));
        QVERIFY(firstPanel&&firstPanel->isVisible());
        QCOMPARE(panel->findChildren<QWidget*>("participantRole").size(),2);
        QCOMPARE(panel->findChildren<QPushButton*>("removeMemberRole").size(),2);
        QVERIFY(panel->findChild<QPushButton*>("addMemberRole"));
        auto* roleArea=panel->findChild<QScrollArea*>("participantRoles");QVERIFY(roleArea);
        const auto shot=panel->grab();
        const auto blank=roleArea->mapTo(panel,QPoint(roleArea->width()-5,10));
        QCOMPARE(shot.toImage().pixelColor(blank*shot.devicePixelRatio()),QColor("#252525"));
        if(!dir.isEmpty())QVERIFY(panel->grab().save(dir+"/member-left-click.png"));
        QTest::keyClick(panel,Qt::Key_Escape);QTRY_VERIFY(!w.findChild<QFrame*>("participantMenu"));
        QLabel* nickname=nullptr;
        for(auto* label:row->findChildren<QLabel*>())if(label->text()=="Луна")nickname=label;
        QVERIFY(nickname);
        QTest::mouseClick(row,Qt::LeftButton,Qt::NoModifier,nickname->mapTo(row,nickname->rect().center()));
        QTRY_VERIFY(w.findChild<QFrame*>("participantMenu"));
        w.findChild<QFrame*>("participantMenu")->close();QTRY_VERIFY(!w.findChild<QFrame*>("participantMenu"));
        auto rect=w.members->visualItemRect(item);
        QTest::mouseClick(w.members->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(rect.right()-3,rect.center().y()));
        QTRY_VERIFY(w.findChild<QFrame*>("participantMenu"));
        w.findChild<QFrame*>("participantMenu")->close();QTRY_VERIFY(!w.findChild<QFrame*>("participantMenu"));
        w.members->setCurrentItem(item);w.members->setFocus();
        QTest::keyClick(w.members,Qt::Key_Return);
        QTRY_VERIFY(w.findChild<QFrame*>("participantMenu"));
        w.findChild<QFrame*>("participantMenu")->close();QTRY_VERIFY(!w.findChild<QFrame*>("participantMenu"));
        QContextMenuEvent context(QContextMenuEvent::Mouse,rect.center(),w.members->viewport()->mapToGlobal(rect.center()));
        QApplication::sendEvent(w.members->viewport(),&context);
        QTRY_VERIFY(w.findChild<QFrame*>("participantMenu"));
        QPointer<QFrame> rightPanel=w.findChild<QFrame*>("participantMenu");QTest::qWait(350);
        QVERIFY(rightPanel&&rightPanel->isVisible()&&!rightPanel->isWindow());QCOMPARE(rightPanel->window(),&w);
        auto refreshed=w.workspace;
        auto roster=refreshed["members"].toArray();
        roster.append(QJsonObject{{"id","visitor"},{"name","Гость"},{"role","member"}});
        refreshed["members"]=roster;refreshed["onlineMembers"]=QJsonArray{"luna","visitor"};
        w.renderWorkspace(refreshed);QTest::qWait(350);
        QVERIFY(rightPanel&&rightPanel->isVisible());
        QTest::mouseMove(rightPanel,rightPanel->rect().center());QTest::qWait(150);QVERIFY(rightPanel&&rightPanel->isVisible());
        QTest::mouseClick(w.members->viewport(),Qt::LeftButton,Qt::NoModifier,QPoint(5,w.members->viewport()->height()-3));
        QTRY_VERIFY(!w.findChild<QFrame*>("participantMenu"));
        auto* visitor=memberRow("visitor");QVERIFY(visitor);
        QTest::mouseClick(w.members->viewport(),Qt::LeftButton,Qt::NoModifier,w.members->visualItemRect(visitor).center());
        QTRY_VERIFY(w.findChild<QFrame*>("participantMenu"));
        roster.removeLast();refreshed["members"]=roster;
        w.renderWorkspace(refreshed);QTRY_VERIFY(!w.findChild<QFrame*>("participantMenu"));
        item=memberRow("luna");QVERIFY(item);
        w.self=guest;w.selfId="luna";
        auto* atlas=memberRow("atlas");QVERIFY(atlas);
        QTest::mouseClick(w.members->viewport(),Qt::LeftButton,Qt::NoModifier,w.members->visualItemRect(atlas).center());
        panel=w.findChild<QFrame*>("participantMenu");QVERIFY(panel);
        QVERIFY(!panel->findChild<QPushButton*>("removeMemberRole"));QVERIFY(!panel->findChild<QPushButton*>("addMemberRole"));
        panel->close();QTRY_VERIFY(!w.findChild<QFrame*>("participantMenu"));
        QTest::mouseClick(w.members->viewport(),Qt::LeftButton,Qt::NoModifier,w.members->visualItemRect(item).center());
        panel=w.findChild<QFrame*>("participantMenu");QVERIFY(panel);
        QVERIFY(!panel->findChild<QPushButton*>("removeMemberRole"));QVERIFY(!panel->findChild<QPushButton*>("addMemberRole"));
        QVERIFY(!panel->findChild<QSlider*>());
        QCOMPARE(panel->findChildren<QWidget*>("participantRole").size(),2);
        w.self=me;w.selfId="atlas";w.openView("overlay");QTRY_VERIFY(!w.findChild<QFrame*>("participantMenu"));QTest::qWait(200);
        auto* background=w.findChild<QSlider*>("backgroundOpacity");auto* people=w.findChild<QSlider*>("opacity");
        QVERIFY(background&&people);people->setValue(100);
        for(int n:{0,21,100}){
            background->setValue(n);QCOMPARE(w.overlayPrefs.backgroundOpacity,n);
            const auto pic=background->grab();const auto image=pic.toImage();
            const auto sample=image.pixelColor(image.width()*3/4,image.height()/2);
            QCOMPARE(sample,n==100?QColor("#66aaf0"):QColor("#626262"));
            if(n==21&&!dir.isEmpty())w.findChild<QWidget*>("settingsSection")->grab().save(dir+"/opacity.png");
        }
        w.setMemberPanel(false,false);
        QTest::mouseClick(w.memberToggle,Qt::LeftButton);QVERIFY(w.expandedMembers);
        QTest::mouseClick(w.memberToggle,Qt::LeftButton);QVERIFY(!w.expandedMembers);
        QVERIFY(!w.memberToggle->isChecked());QCOMPARE(w.memberToggle->focusPolicy(),Qt::TabFocus);
    }
    void callChatSpacing(){
        QTemporaryDir root;DesktopWindow w(root.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1142,780);w.show();
        w.pages->setCurrentIndex(1);w.openView("room");
        const QJsonObject me{{"id","atlas"},{"name","Атлас"},{"role","owner"}};
        const QJsonObject other{{"id","luna"},{"name","Луна"},{"role","member"},{"nicknameColor","#ceafff"}};
        const QJsonObject room{{"id","talk"},{"name","Разговорная"},{"kind","voice"},{"icon","chat"}};
        w.callOrigin=w.api.server.toString();w.activeVoice="talk";w.callIdentity="atlas.demo";w.inCall=true;
        w.renderWorkspace({{"name","Тихая гавань"},{"selfId","atlas"},{"members",QJsonArray{me,other}},
                           {"channels",QJsonArray{room}},{"voiceChat",true}});
        w.serverSwitch->show();
        const QStringList lines={"Какой эскиз оставим?","Мне нравится вечерний.",
                                 "Согласна. Давай добавим немного света в окне маяка и посмотрим вместе.",
                                 "Сейчас покажу!"};
        for(int i=0;i<lines.size();++i){
            const auto user=i%2?me:other;
            w.lastMessages.append(QJsonObject{{"id",QString::number(i+1)},{"authorId",user["id"]},{"name",user["name"]},
                {"createdAt",1797872400000LL+i*60000},{"text",lines[i]}});
        }
        w.updateMessageRows();w.refreshDock();
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        for(int width:{1142,1440,980}){
            w.resize(width,780);QTest::qWait(200);w.refreshStage();w.relayoutChat();QTest::qWait(100);
            auto* tile=w.frameHosts.value(w.callIdentity+"/camera").data();QVERIFY(tile);
            const int above=tile->mapTo(&w,QPoint()).y()-w.titleIcon->mapTo(&w,QPoint(0,w.titleIcon->height())).y();
            const int below=w.dock->mapTo(&w,QPoint()).y()-tile->mapTo(&w,QPoint(0,tile->height())).y();
            auto* row=w.messages->itemWidget(w.messages->item(0));QVERIFY(row);
            auto* pic=row->findChild<QLabel*>("messageAvatar");auto* body=row->findChild<QTextBrowser*>("messageBody");
            QVERIFY(pic&&body);const auto rect=w.messages->visualItemRect(w.messages->item(0));
            qInfo()<<"window"<<width<<"gaps"<<above<<below<<"tile"<<tile->size()<<"row"<<rect<<"avatar"<<pic->geometry()<<"text"<<body->geometry();
            if(!dir.isEmpty()){
                const auto base=dir+"/call-"+QString::number(width);
                QVERIFY(w.grab().save(base+".png"));
                QVERIFY(w.chatPane->grab(QRect(0,0,w.chatPane->width(),345)).save(base+"-chat.png"));
            }
            QCOMPARE(w.emptyRoom->parentWidget()->layout()->contentsMargins().bottom()+w.callLayout->spacing(),8);
            const int stageHeight=static_cast<QScrollArea*>(w.stage)->viewport()->height();
            const int availableHeight=stageHeight-w.emptyRoom->parentWidget()->layout()->contentsMargins().bottom();
            QVERIFY(qAbs(below-8-qMax(0,availableHeight-tile->height())/2)<=1);
            QCOMPARE(pic->height(),34);
            QVERIFY(body->y()-pic->y()<=20);QVERIFY(rect.height()>=47&&rect.height()<=55);
            QVERIFY(w.messages->visualItemRect(w.messages->item(2)).height()>rect.height());
            QEnterEvent hover(QPointF(10,10),QPointF(10,10),QPointF(10,10));QApplication::sendEvent(row,&hover);
            auto* actions=row->findChild<QWidget*>("messageActions");QVERIFY(actions);
            if(!dir.isEmpty())w.chatPane->grab(QRect(0,0,w.chatPane->width(),170)).save(dir+"/hover-"+QString::number(width)+".png");
            QVERIFY(actions->geometry().bottom()<body->y());
            QEvent leave(QEvent::Leave);QApplication::sendEvent(row,&leave);
        }
        w.inCall=false;w.activeVoice.clear();w.openChannelChat("talk");QTest::qWait(100);
        QVERIFY(!w.callPane->isVisible());QCOMPARE(w.header->height(),62);
        QVERIFY(w.messages->visualItemRect(w.messages->item(0)).height()>=47 &&
                w.messages->visualItemRect(w.messages->item(0)).height()<=55);
    }
    void messageRowParity(){
        QTemporaryDir root;QVERIFY(root.isValid());DesktopWindow w(root.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1440,900);w.show();
        w.pages->setCurrentIndex(1);w.openView("room");
        const QJsonObject me{{"id","atlas"},{"name","Атлас"},{"role","owner"}};
        const QJsonObject other{{"id","luna"},{"name","Луна"},{"role","member"},{"nicknameColor","#ceafff"}};
        const QJsonObject textRoom{{"id","general"},{"name","Общий"},{"kind","text"},{"icon","hash"}};
        const QJsonObject voiceRoom{{"id","talk"},{"name","Разговорная"},{"kind","voice"},{"icon","chat"}};
        w.renderWorkspace({{"name","Тихая гавань"},{"selfId","atlas"},{"members",QJsonArray{me,other}},
                           {"channels",QJsonArray{textRoom,voiceRoom}},{"voiceChat",true}});
        const auto longUrl=QString("https://example.invalid/notes?token=")+QString(210,'a');
        const QJsonObject first{{"id","1"},{"authorId","luna"},{"name","Луна"},{"createdAt",1797872400000LL},{"text","Добрый вечер!"}};
        const QJsonArray history{first,
            QJsonObject{{"id","2"},{"authorId","luna"},{"name","Луна"},{"createdAt",1797872460000LL},{"text",longUrl}},
            QJsonObject{{"id","3"},{"authorId","atlas"},{"name","Атлас"},{"createdAt",1797872520000LL},
                        {"text","Согласен."},{"replyTo","1"},{"reply",first},{"reactions",QJsonObject{{"☕",QJsonArray{"luna"}}}}},
            QJsonObject{{"id","4"},{"authorId","luna"},{"name","Луна"},{"createdAt",1797872580000LL},{"text","До встречи."}}};
        QList<int> reference;
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        for(int mode=0;mode<3;++mode){
            w.inCall=mode==2;w.activeVoice=mode==2?"talk":QString();w.callOrigin=w.api.server.toString();w.callIdentity="atlas.demo";
            w.openChannelChat(mode==0?"general":"talk");
            w.refreshDock();w.lastMessages=history;
            w.outbox.clear();w.outboxOrder={"pending"};
            w.outbox.insert("pending",{w.selected,{},{{"text","Отправляется"}},{},25});
            w.updateMessageRows();QTest::qWait(150);w.relayoutChat();
            QCOMPARE(w.chatPane->property("splitChat").toBool(),mode==2);
            QCOMPARE(w.messages->count(),5);
            auto* row=dynamic_cast<MessageRow*>(w.messages->itemWidget(w.messages->item(0)));QVERIFY(row);
            QCOMPARE(row->layout()->contentsMargins(),QMargins(6,6,6,7));
            QCOMPARE(row->body->spacing(),1);
            QCOMPARE(row->portrait->size(),QSize(34,34));
            auto* body=row->findChild<QTextBrowser*>("messageBody");QVERIFY(body);
            const auto name=row->heading->itemAt(1)->widget();QVERIFY(name);
            QVERIFY(name->styleSheet().contains("#ceafff"));
            const QList<int> measurements{row->height(),row->portrait->x(),row->portrait->y(),body->x(),body->y(),name->y()};
            if(reference.isEmpty())reference=measurements;else QCOMPARE(measurements,reference);
            auto* longRow=dynamic_cast<MessageRow*>(w.messages->itemWidget(w.messages->item(1)));QVERIFY(longRow);
            auto* link=longRow->findChild<QTextBrowser*>("messageBody");QVERIFY(link&&link->wordWrapMode()==QTextOption::WrapAtWordBoundaryOrAnywhere);
            QCOMPARE(link->toPlainText(),longUrl);QVERIFY(link->geometry().right()<longRow->width());
            if(mode==2)QVERIFY(link->height()>120);
            auto* reply=dynamic_cast<MessageRow*>(w.messages->itemWidget(w.messages->item(2)));QVERIFY(reply);
            QVERIFY(reply->findChild<QWidget*>("quotedMessage"));
            const auto reactions=reply->findChildren<QPushButton*>();
            QVERIFY(std::any_of(reactions.begin(),reactions.end(),
                [](QPushButton* button){return button->text().contains("☕");}));
            auto* pending=dynamic_cast<MessageRow*>(w.messages->itemWidget(w.messages->item(4)));QVERIFY(pending);
            QCOMPARE(pending->layout()->contentsMargins(),QMargins(6,6,6,12));
            QCOMPARE(pending->portrait->size(),QSize(34,34));QVERIFY(pending->findChild<QLabel*>("upload-pending"));
            const QString label=mode==0?"text":mode==1?"voice-full":"voice-side";
            qInfo()<<label<<"row/portrait/body/name"<<measurements<<"long row"<<longRow->size();
            if(!dir.isEmpty())QVERIFY(w.grab().save(dir+"/message-"+label+".png"));
            QEnterEvent hover(QPointF(10,10),QPointF(10,10),QPointF(10,10));QApplication::sendEvent(row,&hover);
            auto* actions=row->findChild<QWidget*>("messageActions");QVERIFY(actions);
            for(auto* action:actions->findChildren<QPushButton*>())QCOMPARE(action->size(),QSize(22,22));
            QVERIFY(actions->geometry().bottom()<body->y());
            QEvent leave(QEvent::Leave);QApplication::sendEvent(row,&leave);
        }
        w.inCall=false;w.activeVoice.clear();
    }
    void universalLinkPreviews(){
        const QString product="https://catalog.example.org/cars/ford_focus_2018_97000_km_1234567890?context="+QString(180,'a')+"+%2B%2F&ref=demo#TailVisible9";
        const QString missing="https://catalog.example.org/cars/missing_listing_1234567890";
        const QString news="http://news.example.org/articles/public_news";
        const QString imageOnly="https://catalog.example.org/cars/image_only_1234567890";
        const QString privateLink="https://example.org/api/attachments/private";
        const QString credential="https://example.org/path?access_token=synthetic";
        const QString invitation="https://other.example/Ab7kQ2mX9pR4-_T6";
        const QJsonObject metadata{{"siteName","Учебный каталог"},{"title","Ford Focus 2018, 97 000 км"},
                                  {"price","965 000 RUB"},{"description","Контрольные данные объявления"}};
        QCOMPARE(LinkCard::fallbackTitle(QUrl(missing)),QString("Missing listing"));
        QCOMPARE(LinkCard::kind(LinkCard::firstLink(news),{}),LinkCard::Kind::External);
        for(const auto& hidden:{privateLink,credential,invitation,QString("http://127.0.0.1/private"),
                                QString("https://example.org/account/reset"),QString("https://example.org/path?custom_token=synthetic"),
                                QString("https://example.org/path?state=synthetic"),QString("https://example.org/path#access_token=synthetic")})
            QCOMPARE(LinkCard::kind(LinkCard::firstLink(hidden),{}),LinkCard::Kind::None);
        QCOMPARE(LinkCard::kind(LinkCard::firstLink("https://example.org/#/invite/Ab7kQ2mX9pR4-_T6"),{}),LinkCard::Kind::Local);

        QImage photo(320,180,QImage::Format_RGB32);photo.fill(QColor("#476d85"));
        {QPainter p(&photo);p.fillRect(0,115,320,65,QColor("#a6c2cd"));p.setBrush(QColor("#dce6ec"));p.setPen(Qt::NoPen);
         p.drawRoundedRect(54,88,212,53,14,14);p.drawRoundedRect(102,62,112,52,14,14);p.setBrush(QColor("#25323b"));p.drawEllipse(80,123,38,38);p.drawEllipse(208,123,38,38);}
        QBuffer png;png.open(QIODevice::WriteOnly);QVERIFY(photo.save(&png,"PNG"));
        QBuffer jpeg;jpeg.open(QIODevice::WriteOnly);QVERIFY(photo.save(&jpeg,"JPEG",90));
        QJsonObject enriched=metadata;enriched["image"]="data:image/png;base64,"+QString::fromLatin1(png.data().toBase64());
        const QJsonObject onlyPhoto{{"image","data:image/jpeg;base64,"+QString::fromLatin1(jpeg.data().toBase64())},{"fallback",true}};
        const auto photoPixels=[](QWidget* card){
            const auto image=card->grab().toImage().convertToFormat(QImage::Format_RGB32);int count=0;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
                const auto p=image.pixel(x,y);if(qAbs(qRed(p)-71)<12&&qAbs(qGreen(p)-109)<12&&qAbs(qBlue(p)-133)<12)++count;
            }
            return count;
        };
        QTcpServer mock;QVERIFY(mock.listen(QHostAddress::LocalHost));QHash<QString,int> requests;
        connect(&mock,&QTcpServer::newConnection,&mock,[&]{
            auto* socket=mock.nextPendingConnection();
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket]{
                auto bytes=socket->property("request").toByteArray()+socket->readAll();socket->setProperty("request",bytes);
                if(!bytes.contains("\r\n\r\n")||socket->property("answered").toBool())return;
                socket->setProperty("answered",true);
                const auto request=QUrl::fromEncoded("http://localhost"+bytes.split(' ').value(1));
                const auto source=QUrlQuery(request).queryItemValue("url",QUrl::FullyDecoded);
                QJsonObject reply;QByteArray status="200 OK";
                if(request.path()=="/api/link-preview"){
                    ++requests[source];
                    if(source==product)reply=enriched;
                    else if(source==news)reply={{"siteName","Новости"},{"title","Публичная новость"},{"description","Пример HTTP"},{"imageReason","PREVIEW_IMAGE_METADATA_MISSING"}};
                    else if(source==missing)status="403 Forbidden";
                    else if(source==imageOnly)reply=onlyPhoto;
                }
                const auto payload=QJsonDocument(reply).toJson(QJsonDocument::Compact);
                const auto send=[socket,status,payload]{socket->write("HTTP/1.1 "+status+"\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "+QByteArray::number(payload.size())+"\r\n\r\n"+payload);socket->disconnectFromHost();};
                if(source==product||source==imageOnly)QTimer::singleShot(700,socket,send);else send();
            });
        });
        const QUrl apiOrigin("http://127.0.0.1:"+QString::number(mock.serverPort()));
        const QString overLimit="https://example.org/one https://example.org/two https://example.org/three https://example.org/four https://example.org/five";
        const QString mixed="Сравни "+missing+" и "+news+". Повтор: "+missing+". [Фото]("+imageOnly+")";
        const QString blocked=privateLink+" "+credential+" "+invitation;
        QTemporaryDir root;QVERIFY(root.isValid());DesktopWindow w(root.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1440,900);w.show();
        w.pages->setCurrentIndex(1);w.openView("room");
        const QJsonObject me{{"id","atlas"},{"name","Атлас"},{"role","owner"}};
        const QJsonObject other{{"id","luna"},{"name","Луна"},{"role","member"}};
        const QJsonObject textRoom{{"id","general"},{"name","Общий"},{"kind","text"},{"icon","hash"}};
        const QJsonObject voiceRoom{{"id","talk"},{"name","Разговорная"},{"kind","voice"},{"icon","chat"}};
        w.renderWorkspace({{"name","Тихая гавань"},{"selfId","atlas"},{"members",QJsonArray{me,other}},
                           {"channels",QJsonArray{textRoom,voiceRoom}},{"voiceChat",true}});
        const QJsonArray history{
            QJsonObject{{"id","p"},{"authorId","luna"},{"name","Луна"},{"createdAt",1797872400000LL},{"text",product}},
            QJsonObject{{"id","m"},{"authorId","luna"},{"name","Луна"},{"createdAt",1797872460000LL},{"text",mixed}},
            QJsonObject{{"id","l"},{"authorId","atlas"},{"name","Атлас"},{"createdAt",1797872520000LL},{"text",overLimit}},
            QJsonObject{{"id","b"},{"authorId","atlas"},{"name","Атлас"},{"createdAt",1797872580000LL},{"text",blocked}}};
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        for(int mode=0;mode<2;++mode){
            w.api.server=QUrl();w.inCall=mode==1;w.activeVoice=mode==1?"talk":QString();w.callIdentity="atlas.demo";
            w.openChannelChat(mode==0?"general":"talk");w.refreshDock();w.api.server=apiOrigin;
            w.lastMessages=history;w.updateMessageRows();w.messages->scrollToTop();w.relayoutChat();QTest::qWait(100);w.grab();
            QCOMPARE(w.messages->count(),4);
            auto* first=w.messages->itemWidget(w.messages->item(0));QVERIFY(first);
            auto* linkBody=first->findChild<QTextBrowser*>("messageBody");QVERIFY(linkBody);
            QCOMPARE(linkBody->wordWrapMode(),QTextOption::WrapAtWordBoundaryOrAnywhere);
            const auto caption=linkBody->toPlainText();QVERIFY(caption.endsWith(QChar(0x2026)));
            QVERIFY(product.startsWith(caption.chopped(1)));QVERIFY(caption.startsWith("https://catalog.example.org/"));
            if(mode==0)QCOMPARE(caption,product.left(product.indexOf('?')+1)+QChar(0x2026));
            QCOMPARE(linkBody->toolTip(),product);QCOMPARE(linkBody->accessibleName(),product);
            QCOMPARE(linkBody->document()->firstBlock().layout()->lineCount(),1);QCOMPARE(linkBody->height(),21);
            QTextCursor anchor(linkBody->document());anchor.setPosition(1);
            QCOMPARE(QUrl(anchor.charFormat().anchorHref()).toEncoded(),QUrl(product).toEncoded());
            QCOMPARE(anchor.charFormat().foreground().color(),QColor("#888888"));QVERIFY(anchor.charFormat().fontUnderline());
            QTextCursor tail(linkBody->document());tail.setPosition(int(caption.size()-1));
            const auto lastCharacter=linkBody->cursorRect(tail);tail.movePosition(QTextCursor::End);
            const auto end=linkBody->cursorRect(tail);
            qInfo()<<"URL layout mode"<<mode<<"caption characters"<<caption.size()<<"body"<<linkBody->size()<<"viewport"<<linkBody->viewport()->size()<<"document"<<linkBody->document()->size()<<"tail"<<lastCharacter;
            QVERIFY(linkBody->viewport()->rect().contains(lastCharacter.center()));
            QVERIFY(linkBody->viewport()->rect().adjusted(0,0,1,0).contains(end.center()));
            QVERIFY(end.x()<=qMin(600,linkBody->viewport()->width()));
            const auto area=QRect(lastCharacter.x()-2,lastCharacter.y(),qMax(12,end.x()-lastCharacter.x()+3),lastCharacter.height()).intersected(linkBody->viewport()->rect());
            const auto grayPixels=[&](int min,int max){
                const auto image=linkBody->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);int count=0;
                for(int y=area.top();y<=area.bottom();++y)for(int x=area.left();x<=area.right();++x){
                    const auto p=image.pixel(x,y);if(qAbs(qRed(p)-qBlue(p))<=8&&qAbs(qRed(p)-qGreen(p))<=8&&qRed(p)>=min&&qRed(p)<=max)++count;
                }return count;
            };
            const int tailPixels=grayPixels(100,136);
            QVERIFY2(tailPixels>0,"The last URL character was not painted in the viewport");
            auto* car=static_cast<LinkCard*>(first->findChild<QWidget*>("linkPreview"));QVERIFY(car);
            const int initialHeight=car->height();
            const int initialTop=w.messages->visualItemRect(w.messages->item(0)).top();
            QCOMPARE(photoPixels(car),0);
            // Capture the actual link signal without opening an external browser during the test.
            QObject::disconnect(linkBody,&QTextBrowser::anchorClicked,linkBody,nullptr);
            QSignalSpy clicked(linkBody,&QTextBrowser::anchorClicked);
            QTextCursor firstChar(linkBody->document());firstChar.setPosition(1);
            const auto point=linkBody->cursorRect(firstChar).center()+QPoint(2,0);
            QMouseEvent move(QEvent::MouseMove,point,linkBody->viewport()->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(linkBody->viewport(),&move);
            QCOMPARE(linkBody->extraSelections().size(),1);
            QCOMPARE(linkBody->extraSelections().first().format.foreground().color(),QColor("#dddddd"));
            QCOMPARE(linkBody->extraSelections().first().cursor.selectedText(),caption);
            QTRY_VERIFY_WITH_TIMEOUT(grayPixels(185,221)>0,1000);
            QHelpEvent help(QEvent::ToolTip,point,linkBody->viewport()->mapToGlobal(point));
            QApplication::sendEvent(linkBody->viewport(),&help);QCOMPARE(QToolTip::text(),product);
            if(!dir.isEmpty())QVERIFY(w.grab().save(dir+(mode==0?"/link-full-hover.png":"/link-side-hover.png")));
            QEvent leaveLink(QEvent::Leave);QApplication::sendEvent(linkBody->viewport(),&leaveLink);
            QTRY_COMPARE(grayPixels(185,221),0);
            // Offscreen windows do not receive OS focus; use the same Qt focus
            // event delivered when Tab enters a real chat row.
            QFocusEvent keyboardFocus(QEvent::FocusIn,Qt::TabFocusReason);QApplication::sendEvent(linkBody,&keyboardFocus);
            QTRY_VERIFY_WITH_TIMEOUT(!linkBody->extraSelections().isEmpty(),1500);
            QCOMPARE(linkBody->extraSelections().first().format.foreground().color(),QColor("#dddddd"));
            QCOMPARE(linkBody->extraSelections().first().cursor.selectedText(),caption);
            QCOMPARE(QToolTip::text(),product);
            QVERIFY(grayPixels(185,221)>0);
            if(!dir.isEmpty())QVERIFY(w.grab().save(dir+(mode==0?"/link-full-focus.png":"/link-side-focus.png")));
            QTest::keyClick(linkBody,Qt::Key_Return);
            QCOMPARE(clicked.size(),1);QCOMPARE(clicked.takeFirst().first().toUrl().toEncoded(),QUrl(product).toEncoded());
            QFocusEvent keyboardBlur(QEvent::FocusOut,Qt::TabFocusReason);QApplication::sendEvent(linkBody,&keyboardBlur);
            QTRY_COMPARE(grayPixels(185,221),0);
            QTest::mouseClick(linkBody->viewport(),Qt::LeftButton,{},point);
            QCOMPARE(clicked.size(),1);QCOMPARE(clicked.first().first().toUrl().toEncoded(),QUrl(product).toEncoded());
            QEvent visitedLeave(QEvent::Leave);QApplication::sendEvent(linkBody->viewport(),&visitedLeave);
            QCOMPARE(anchor.charFormat().foreground().color(),QColor("#888888"));
            QVERIFY(grayPixels(100,136)>0);QCOMPARE(grayPixels(185,221),0);
            QTRY_VERIFY_WITH_TIMEOUT(car->accessibleName().contains("965 000 RUB"),4000);
            QVERIFY(car->accessibleName().contains("Учебный каталог")&&car->accessibleName().contains("Ford Focus"));
            QVERIFY(initialHeight==68||initialHeight==96);QCOMPARE(car->height(),96);
            QTRY_VERIFY(photoPixels(car)>80);
            QCOMPARE(w.messages->visualItemRect(w.messages->item(0)).top(),initialTop);
            auto* second=w.messages->itemWidget(w.messages->item(1));const auto previews=second->findChildren<QWidget*>("linkPreview");
            QCOMPARE(previews.size(),3);QCOMPARE(second->findChild<QTextBrowser*>("messageBody")->toPlainText(),mixed);
            w.messages->scrollToItem(w.messages->item(1));w.grab();
            QTRY_VERIFY_WITH_TIMEOUT(previews[1]->accessibleName().contains("Публичная новость"),4000);
            QCOMPARE(previews[1]->property("previewImageReason").toString(),QString("PREVIEW_IMAGE_METADATA_MISSING"));
            QVERIFY(previews[0]->accessibleName().contains("Missing listing"));QCOMPARE(previews[0]->height(),68);
            QTRY_VERIFY_WITH_TIMEOUT(photoPixels(previews[2])>80,4000);QVERIFY(previews[2]->accessibleName().contains("Image only"));
            QVERIFY(previews[2]->property("previewTitleFallback").toBool());QVERIFY(previews[2]->property("previewImageReason").toString().isEmpty());
            auto* third=w.messages->itemWidget(w.messages->item(2));QCOMPARE(third->findChildren<QWidget*>("linkPreview").size(),4);
            QCOMPARE(third->findChild<QTextBrowser*>("messageBody")->toPlainText(),overLimit);
            auto* fourth=w.messages->itemWidget(w.messages->item(3));QVERIFY(fourth->findChildren<QWidget*>("linkPreview").isEmpty());
            if(QGuiApplication::platformName()=="offscreen"){
                linkBody->selectAll();linkBody->copy();QCOMPARE(QApplication::clipboard()->text(),product);
                auto cursor=linkBody->textCursor();cursor.clearSelection();linkBody->setTextCursor(cursor);
                auto* copyLink=linkBody->findChild<QAction*>("copyMessageLink");QVERIFY(copyLink);
                bool menuVerified=false;
                QTimer::singleShot(10,linkBody,[&]{
                    auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());
                    if(!menu)return;
                    menuVerified=menu->actions().contains(copyLink);if(menuVerified)copyLink->trigger();menu->close();
                });
                QTimer::singleShot(1000,linkBody,[]{if(auto* popup=QApplication::activePopupWidget())popup->close();});
                QApplication::clipboard()->clear();
                QContextMenuEvent context(QContextMenuEvent::Mouse,point,linkBody->viewport()->mapToGlobal(point));
                QApplication::sendEvent(linkBody->viewport(),&context);
                QVERIFY(menuVerified);QCOMPARE(QApplication::clipboard()->text(),product);
                auto* action=car->findChild<QAction*>("copyOriginalLink");QVERIFY(action);action->trigger();
                QCOMPARE(QApplication::clipboard()->text(),product);
            }
            w.messages->scrollToTop();w.grab();
            for(auto* card:w.messages->findChildren<QWidget*>("linkPreview")){
                const auto right=card->mapTo(w.messages->viewport(),QPoint(card->width(),0)).x();
                QVERIFY2(right<=w.messages->viewport()->width(),qPrintable(QString("Card right %1, viewport %2").arg(right).arg(w.messages->viewport()->width())));
            }
            if(!dir.isEmpty())QVERIFY(w.grab().save(dir+(mode==0?"/link-full.png":"/link-side.png")));
            const int fetched=requests.value(product),failed=requests.value(missing);
            w.lastMessages={};w.updateMessageRows();w.lastMessages=history;w.updateMessageRows();w.messages->scrollToTop();w.grab();QTest::qWait(150);
            auto* cachedCar=w.messages->itemWidget(w.messages->item(0))->findChild<QWidget*>("linkPreview");QVERIFY(cachedCar);
            QTRY_VERIFY(photoPixels(cachedCar)>80);
            QCOMPARE(requests.value(product),fetched);QCOMPARE(requests.value(missing),failed);
            QVERIFY(requests.value(product)>0);qInfo()<<"mode"<<mode<<"cards"<<1+3+4<<"painted URL tail pixels"<<tailPixels<<"late and cached images verified";
        }
        QCOMPARE(requests.value(product),2);QCOMPARE(requests.value(missing),2);QCOMPARE(requests.value(news),2);
        QCOMPARE(requests.value(privateLink),0);QCOMPARE(requests.value(credential),0);QCOMPARE(requests.value(invitation),0);
        w.lastMessages={};w.updateMessageRows();QCOMPARE(w.messages->count(),0);
        QTRY_VERIFY(w.messages->findChildren<QWidget*>("linkPreview").isEmpty());
        w.api.reset();w.inCall=false;w.activeVoice.clear();w.openChannelChat("talk");
        // Standalone short links and long paths without a query also adapt to
        // the actual column width and restore their longer caption on resize.
        const QString shortUrl="https://example.org/help";
        MessageBody shortBody(shortUrl);shortBody.setHtml(MessageText::body(shortUrl,{},{}));
        shortBody.setStandaloneLink(shortUrl,QUrl(shortUrl),{});shortBody.fitWidth(250);
        QCOMPARE(shortBody.toPlainText(),shortUrl);QVERIFY(shortBody.toolTip().isEmpty());
        const QString longPath="https://example.org/catalog/"+QString(180,'w');
        MessageBody pathBody(longPath);pathBody.setHtml(MessageText::body(longPath,{},{}));pathBody.setStandaloneLink(longPath,QUrl(longPath),{});
        pathBody.fitWidth(1076);const auto wide=pathBody.toPlainText();QVERIFY(wide.endsWith(QChar(0x2026)));QVERIFY(wide.size()>40);
        pathBody.fitWidth(250);QVERIFY(pathBody.toPlainText().size()<wide.size());
        pathBody.fitWidth(1076);QCOMPARE(pathBody.toPlainText(),wide);QCOMPARE(pathBody.toolTip(),longPath);
    }
    void fullUrlMessageActions(){
        const auto origin=QUrl(qEnvironmentVariable("NIMBO_NATIVE_TEST_URL"));
        if(origin.isEmpty())QSKIP("Disposable server required");
        QTemporaryDir profile;QVERIFY(profile.isValid());DesktopWindow w(profile.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1440,900);w.show();
        w.nickname->setText("QA Full URL");w.password->setText(ServerLinks::invitation(origin,qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE")));
        w.loginButton->click();QTRY_VERIFY_WITH_TIMEOUT(!w.selfId.isEmpty(),10000);
        QString channel;
        for(const auto& value:w.workspace["channels"].toArray())if(value.toObject()["kind"]=="text"){channel=value.toObject()["id"].toString();break;}
        QVERIFY(!channel.isEmpty());w.openChannelChat(channel);
        const QString source="https://example.invalid/item?token="+QString(180,'a')+"#TailVisible9";
        bool sent=false;QString error;
        w.api.request("POST","/api/messages",{{"channel",channel},{"clientId",QString::fromLatin1(DesktopProfile::randomKey())},{"text",source},{"format",QString(source.size(),'1')}},
            [&](QJsonObject,QString issue){error=issue;sent=true;});
        QTRY_VERIFY(sent);QVERIFY2(error.isEmpty(),qPrintable(error));w.loadMessages();
        QTRY_VERIFY_WITH_TIMEOUT(!w.lastMessages.isEmpty(),7000);
        QTRY_VERIFY(w.messages->findChild<QTextBrowser*>("messageBody"));
        QCOMPARE(w.messages->findChild<QTextBrowser*>("messageBody")->toPlainText(),source);
        messageActions(w);if(QTest::currentTestFailed())return;
        longChatReactions(w);if(QTest::currentTestFailed())return;
        auto* list=w.messages;auto* bar=list->verticalScrollBar();
        const int before=bar->value();auto* item=list->itemAt(10,70);QVERIFY(item);
        auto* row=list->itemWidget(item);QVERIFY(row);auto* body=row->findChild<QTextBrowser*>("messageBody");QVERIFY(body);
        const QPoint pos(12,10);
        QWheelEvent wheel(pos,body->viewport()->mapToGlobal(pos),QPoint(),QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(body->viewport(),&wheel);QTRY_VERIFY(bar->value()>before);
    }
    void liveLinkPreviewChannels(){
        const auto origin=QUrl(qEnvironmentVariable("NIMBO_NATIVE_TEST_URL"));
        if(origin.isEmpty())QSKIP("Disposable server required");
        const bool modern=qEnvironmentVariableIsSet("NIMBO_QA_EXPECT_LINK_PREVIEWS");
        QTemporaryDir profile;QVERIFY(profile.isValid());DesktopWindow w(profile.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1440,900);w.show();
        w.nickname->setText("QA Link Preview");w.password->setText(ServerLinks::invitation(origin,qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE")));
        w.loginButton->click();QTRY_VERIFY_WITH_TIMEOUT(!w.selfId.isEmpty(),10000);
        const QStringList sources{"https://example.org/","http://example.com/"};
        QString textChannel,voiceChannel;
        for(const auto& value:w.workspace["channels"].toArray()){
            const auto room=value.toObject();
            if(room["kind"]=="text"&&textChannel.isEmpty())textChannel=room["id"].toString();
            if(room["kind"]=="voice"&&voiceChannel.isEmpty())voiceChannel=room["id"].toString();
        }
        QVERIFY(!textChannel.isEmpty()&&!voiceChannel.isEmpty());
        const QStringList rooms{textChannel,voiceChannel};
        for(int i=0;i<rooms.size();++i){
            const auto channel=rooms[i],source=sources[i];
            w.openChannelChat(channel);QVERIFY(w.conversationAvailable());
            bool ready=false;QString error,id;
            w.api.request("POST","/api/messages",{{"channel",channel},{"clientId",QString::fromLatin1(DesktopProfile::randomKey())},{"text",source}},
                [&](QJsonObject data,QString err){id=data["id"].toString();error=err;ready=true;});
            QTRY_VERIFY(ready);QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(!id.isEmpty());
            const auto encode=[](const QString& value){return QString::fromLatin1(QUrl::toPercentEncoding(value));};
            const auto path="/api/link-preview?url="+encode(source)+"&channel="+encode(channel)+"&message="+encode(id);
            QJsonObject response;ready=false;
            w.api.request("GET",path,{},[&](QJsonObject data,QString err){response=data;error=err;ready=true;});
            QTRY_VERIFY_WITH_TIMEOUT(ready,20000);
            if(modern){QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(!response["title"].toString().isEmpty());QVERIFY(!response["siteName"].toString().isEmpty());}
            qInfo()<<(i==0?"text HTTPS":"voice HTTP")<<"server data"<<!response["title"].toString().isEmpty()
                   <<"fallback"<<response["fallback"].toBool()<<"reason"<<response["reason"].toString()<<"request error"<<!error.isEmpty();
            w.loadMessages();QTRY_VERIFY_WITH_TIMEOUT(!Ui::byId(w.lastMessages,id).isEmpty(),10000);
            auto card=[&]()->QWidget*{
                for(int j=0;j<w.messages->count();++j)if(w.messages->item(j)->data(Qt::UserRole).toJsonObject()["id"]==id)
                    return w.messages->itemWidget(w.messages->item(j))->findChild<QWidget*>("linkPreview");
                return nullptr;
            };
            QTRY_VERIFY(card());w.messages->scrollToBottom();w.grab();
            QTRY_VERIFY(card()&&!card()->isHidden()&&card()->height()>=68);
            if(!response["title"].toString().isEmpty())QTRY_VERIFY_WITH_TIMEOUT(card()&&card()->accessibleName().contains(response["title"].toString().simplified().left(140)),20000);
            if(auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");!dir.isEmpty())QVERIFY(w.grab().save(dir+(i==0?"/live-link-text.png":"/live-link-voice.png")));
        }
    }
    void callStageDockGap(){
        QTemporaryDir root;QVERIFY(root.isValid());DesktopWindow w(root.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1152,780);w.show();
        w.pages->setCurrentIndex(1);w.openView("room");
        const QJsonObject me{{"id","atlas"},{"name","Атлас"},{"role","owner"}};
        const QJsonObject luna{{"id","luna"},{"name","Луна"},{"role","member"}};
        const QJsonObject guest{{"id","guest"},{"name","Гость"},{"role","member"}};
        const QJsonObject room{{"id","talk"},{"name","Разговорная"},{"kind","voice"},{"icon","chat"}};
        w.callOrigin=w.api.server.toString();w.activeVoice="talk";w.callIdentity="atlas.demo";w.inCall=true;
        w.renderWorkspace({{"name","Тихая гавань"},{"selfId","atlas"},{"members",QJsonArray{me,luna,guest}},
                           {"channels",QJsonArray{room}},{"voiceChat",true}});
        const bool baseline=qEnvironmentVariableIsSet("NIMBO_QA_STAGE_BASELINE");
        auto* sidebar=w.findChild<QWidget*>("sidebar");QVERIFY(sidebar);
        const auto rect=[&](QWidget* widget){return QRect(widget->mapTo(&w,QPoint()),widget->size());};
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        for(auto size:{QSize(1152,780),QSize(1808,960)}){
            w.resize(size);
            for(bool expanded:{false,true}){
                w.setMemberPanel(expanded,false);
                for(int count:{1,2,3}){
                    w.liveRoster={};
                    if(count>=2)w.liveRoster.append(QJsonObject{{"identity","luna.demo"},{"name","Луна"},{"mic",true}});
                    if(count>=3)w.liveRoster.append(QJsonObject{{"identity","guest.demo"},{"name","Гость"},{"mic",true}});
                    w.stageSignature.clear();w.refreshStage();QTest::qWait(160);w.refreshStage();QTest::qWait(60);
                    QCOMPARE(w.frameHosts.size(),count);
                    QCOMPARE(w.size(),size);
                    if(count>=2){
                        auto* peer=w.frameHosts.value("luna.demo/camera").data();QVERIFY(peer);
                        QVERIFY(peer->findChild<QPushButton*>("mediaModeration"));
                        bool hasVolume=false;
                        for(auto* button:peer->findChildren<QPushButton*>())
                            if(button->accessibleName()==UiText::Volume2()+luna["name"].toString())hasVolume=true;
                        QVERIFY(hasVolume);
                    }
                    const auto shot=w.grab().toImage().convertToFormat(QImage::Format_RGB32);
                    QCOMPARE(shot.size(),size);
                    const auto title=rect(w.title),dock=rect(w.dock),chat=rect(w.chatPane);
                    int titleBottom=-1;
                    for(int y=title.top();y<=title.bottom();++y)for(int x=title.left();x<=title.right();++x)
                        if(shot.pixelColor(x,y).value()>100)titleBottom=y;
                    QVERIFY(titleBottom>=title.top());
                    QRect bounds;
                    for(auto tile:w.frameHosts)if(tile&&tile->isVisible()){
                        const QRect area=rect(tile);bounds=bounds.united(area);
                        const auto color=shot.pixelColor(area.center().x(),area.top());
                        QCOMPARE(color,QColor("#151515"));
                        QCOMPARE(shot.pixelColor(area.center().x(),area.bottom()),color);
                        QCOMPARE(shot.pixelColor(area.left(),area.center().y()),color);
                        QCOMPARE(shot.pixelColor(area.right(),area.center().y()),color);
                    }
                    QVERIFY(!bounds.isEmpty());
                    const int above=bounds.top()-titleBottom-1;
                    const int below=dock.top()-bounds.bottom()-1;
                    const int left=bounds.left()-(rect(expanded?w.memberPanel:sidebar).right()+1);
                    const int right=chat.left()-bounds.right()-1;
                    const auto name=QString("stage-%1x%2-%3-%4").arg(size.width()).arg(size.height()).arg(count).arg(expanded?"open":"closed");
                    if(!dir.isEmpty())QVERIFY(shot.save(dir+"/"+name+(baseline?"-before.png":".png")));
                    qInfo()<<size<<expanded<<count<<"visible top,left,right,bottom"<<above<<left<<right<<below<<"cards"<<bounds;
                    if(!baseline){
                        QVERIFY(qAbs(above-20)<=2);QCOMPARE(left,8);QCOMPARE(right,8);QCOMPARE(below,8);
                        QCOMPARE(w.callLayout->spacing(),8);
                        if(count==1){
                            const QImage source=[] {QImage image(320,180,QImage::Format_RGB32);image.fill(QColor("#19d468"));return image;}();
                            const auto cameraKey=w.callIdentity+"/camera",screenKey=w.callIdentity+"/screen";
                            w.trackFrames[cameraKey]=source;w.stageSignature.clear();w.refreshStage();QTest::qWait(80);
                            auto* camera=static_cast<VoiceCard*>(w.frameHosts.value(cameraKey).data());QVERIFY(camera);
                            QCOMPARE(camera->objectName(),QString("cameraCard"));QCOMPARE(rect(camera),bounds);
                            auto verifyFrame=[&](VoiceCard* tile){
                                const auto slot=tile->videoRect();const auto fitted=source.size().scaled(slot.size(),Qt::KeepAspectRatio);
                                QRect video(QPoint(),fitted);video.moveCenter(slot.center());
                                const auto painted=tile->grab().toImage().convertToFormat(QImage::Format_RGB32);
                                const auto middle=video.center();QCOMPARE(painted.pixelColor(middle),QColor("#19d468"));
                                if(video.left()>2)QCOMPARE(painted.pixelColor(video.left()-2,middle.y()),QColor("#050505"));
                                if(video.top()>2)QCOMPARE(painted.pixelColor(middle.x(),video.top()-2),QColor("#050505"));
                            };
                            verifyFrame(camera);if(QTest::currentTestFailed())return;
                            if(!dir.isEmpty())QVERIFY(w.grab().save(dir+"/"+name+"-camera.png"));
                            w.trackFrames[screenKey]=source;w.stageSignature.clear();w.refreshStage();QTest::qWait(80);
                            camera=static_cast<VoiceCard*>(w.frameHosts.value(cameraKey).data());
                            auto* screen=static_cast<VoiceCard*>(w.frameHosts.value(screenKey).data());
                            QVERIFY(camera&&screen);QVERIFY(!rect(camera).intersects(rect(screen)));
                            verifyFrame(camera);if(QTest::currentTestFailed())return;
                            verifyFrame(screen);if(QTest::currentTestFailed())return;
                            if(!dir.isEmpty())QVERIFY(w.grab().save(dir+"/"+name+"-share.png"));
                            const auto heldCamera=w.frameHosts.value(cameraKey),heldScreen=w.frameHosts.value(screenKey);
                            for(int step=0;step<=8;++step){
                                const int offset=4-qAbs(4-step);
                                w.resize(size-QSize(offset*35,offset*20));
                                QTest::qWait(12);
                                QVERIFY(heldCamera && heldScreen && camera->isVisible() && screen->isVisible());
                                QCOMPARE(w.frameHosts.value(cameraKey).data(),heldCamera.data());
                                QCOMPARE(w.frameHosts.value(screenKey).data(),heldScreen.data());
                                QVERIFY(!rect(camera).intersects(rect(screen)));
                                verifyFrame(camera);if(QTest::currentTestFailed())return;
                                verifyFrame(screen);if(QTest::currentTestFailed())return;
                            }
                            w.trackFrames.clear();w.stageSignature.clear();w.refreshStage();QTest::qWait(80);
                        }
                    }
                }
            }
        }
        w.inCall=false;w.activeVoice.clear();w.openChannelChat("talk");
    }
    void callStageTileGutters(){
        QTemporaryDir root;QVERIFY(root.isValid());DesktopWindow w(root.path(),true);
        w.setAttribute(Qt::WA_DontShowOnScreen);w.resize(1808,960);w.show();
        w.pages->setCurrentIndex(1);w.openView("room");
        const QJsonObject me{{"id","atlas"},{"name","Атлас"},{"role","owner"}};
        const QJsonObject luna{{"id","luna"},{"name","Луна"},{"role","member"}};
        const QJsonObject guest{{"id","guest"},{"name","Гость"},{"role","member"}};
        const QJsonObject nova{{"id","nova"},{"name","Нова"},{"role","member"}};
        const QJsonObject room{{"id","talk"},{"name","Разговорная"},{"kind","voice"},{"icon","chat"}};
        w.callOrigin=w.api.server.toString();w.activeVoice="talk";w.callIdentity="atlas.demo";w.inCall=true;
        w.renderWorkspace({{"name","Тихая гавань"},{"selfId","atlas"},{"members",QJsonArray{me,luna,guest,nova}},
                           {"channels",QJsonArray{room}},{"voiceChat",true}});
        const bool baseline=qEnvironmentVariableIsSet("NIMBO_QA_STAGE_BASELINE");
        const auto dir=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");
        const auto rect=[&](QWidget* widget){return QRect(widget->mapTo(&w,QPoint()),widget->size());};
        struct Scenario {QSize size;int count,horizontal,vertical;QString name;};
        const QList<Scenario> cases{{{1808,960},2,0,1,"vertical"},{{1808,780},2,1,0,"horizontal"},{{1808,960},4,2,2,"grid"}};
        for(const auto& scenario:cases){
            w.resize(scenario.size);w.setMemberPanel(false,false);
            w.liveRoster={QJsonObject{{"identity","luna.demo"},{"name","Луна"},{"mic",true}}};
            if(scenario.count==4){
                w.liveRoster.append(QJsonObject{{"identity","guest.demo"},{"name","Гость"},{"mic",true}});
                w.liveRoster.append(QJsonObject{{"identity","nova.demo"},{"name","Нова"},{"mic",true}});
            }
            w.stageSignature.clear();w.refreshStage();QTest::qWait(160);w.refreshStage();QTest::qWait(60);
            QCOMPARE(w.size(),scenario.size);QCOMPARE(w.frameHosts.size(),scenario.count);
            const auto shot=w.grab().toImage().convertToFormat(QImage::Format_RGB32);
            QList<QRect> tiles;for(auto tile:w.frameHosts)if(tile&&tile->isVisible())tiles.append(rect(tile));
            QCOMPARE(tiles.size(),scenario.count);
            QList<int> horizontal,vertical;
            const QColor fill("#151515"),background("#080808");
            for(const auto& a:tiles)for(const auto& b:tiles){
                if(a.right()<b.left()&&a.top()==b.top()){
                    const int y=qMin(a.bottom(),b.bottom())/2+a.top()/2;
                    const int gap=b.left()-a.right()-1;
                    QCOMPARE(shot.pixelColor(a.right(),y),fill);QCOMPARE(shot.pixelColor(b.left(),y),fill);
                    for(int x=a.right()+1;x<b.left();++x)QCOMPARE(shot.pixelColor(x,y),background);
                    horizontal.append(gap);
                }
                if(a.bottom()<b.top()&&a.left()==b.left()){
                    const int x=(a.left()+qMin(a.right(),b.right()))/2;
                    const int gap=b.top()-a.bottom()-1;
                    QCOMPARE(shot.pixelColor(x,a.bottom()),fill);QCOMPARE(shot.pixelColor(x,b.top()),fill);
                    for(int y=a.bottom()+1;y<b.top();++y)QCOMPARE(shot.pixelColor(x,y),background);
                    vertical.append(gap);
                }
            }
            QCOMPARE(horizontal.size(),scenario.horizontal);QCOMPARE(vertical.size(),scenario.vertical);
            qInfo()<<scenario.name<<scenario.size<<"horizontal visible"<<horizontal<<"vertical visible"<<vertical;
            if(!dir.isEmpty())QVERIFY(shot.save(dir+"/gutter-"+scenario.name+(baseline?"-before.png":".png")));
            if(!baseline){for(int value:horizontal)QCOMPARE(value,8);for(int value:vertical)QCOMPARE(value,8);}
        }
        w.inCall=false;w.activeVoice.clear();w.openChannelChat("talk");
    }
    void roomVoiceChatAndMembers(){
        const auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(url.isEmpty())QSKIP("Isolated server required");
        QTemporaryDir directory;QVERIFY(directory.isValid());
        DesktopWindow win(directory.path(),true);win.setAttribute(Qt::WA_DontShowOnScreen);win.resize(1440,900);win.show();
        win.address->setText(url);win.nickname->setText("Room QA");win.password->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));win.loginButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!win.rooms.isEmpty(),10000);
        if(!win.workspace["voiceChat"].toBool())QSKIP("Server has no voice-channel history");
        QString voice,other;
        for(const auto& entry:win.rooms){const auto channel=entry.toObject();if(channel["kind"]=="voice"){
            if(voice.isEmpty())voice=channel["id"].toString();else other=channel["id"].toString();
        }}
        QVERIFY(!voice.isEmpty());QVERIFY(!other.isEmpty());
        win.openChannelChat(voice);QVERIFY(!win.inCall);QVERIFY(win.chatPane->isVisible());QVERIFY(!win.callPane->isVisible());
        win.compose->setPlainText("Voice conversation QA");win.sendMessage();
        QTRY_VERIFY_WITH_TIMEOUT(!win.lastMessages.isEmpty(),6000);
        win.join();QTRY_VERIFY_WITH_TIMEOUT(win.inCall,15000);QVERIFY(win.callPane->isVisible());QVERIFY(win.chatPane->isVisible());QVERIFY(win.chatNotifyButton->isVisible());
        QVERIFY(win.stage->mapTo(&win,QPoint()).x()<win.chatPane->mapTo(&win,QPoint()).x());
        const auto identity=win.callIdentity;
        win.setMemberPanel(true,false);QCoreApplication::processEvents();
        QVERIFY(win.memberPanel->isVisible());const auto anchor=win.memberToggle->mapTo(&win,QPoint());
        QTRY_VERIFY_WITH_TIMEOUT(win.frameHosts.value(win.callIdentity+"/camera") && win.frameHosts.value(win.callIdentity+"/camera")->isVisible(),5000);
        QTest::qWait(200);
        if(const auto destination=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");!destination.isEmpty())win.grab().save(destination+"/room-069.png");
        win.openView("general");QVERIFY(win.memberPanel->isVisible());QCOMPARE(win.memberToggle->mapTo(&win,QPoint()),anchor);
        if(const auto destination=qEnvironmentVariable("NIMBO_SCREEN_SHOTS");!destination.isEmpty())win.grab().save(destination+"/settings-069.png");
        win.openView("profile");QVERIFY(win.memberPanel->isVisible());win.setMemberPanel(false,false);QVERIFY(!win.memberPanel->isVisible());QCOMPARE(win.view,QString("profile"));
        win.openChannelChat(other);QCOMPARE(win.callIdentity,identity);QVERIFY(win.chatPane->isVisible());QVERIFY(!win.callPane->isVisible());
        win.openChannelChat(voice);QVERIFY(win.callPane->isVisible());
        win.leaveCall();QTRY_VERIFY_WITH_TIMEOUT(!win.inCall,10000);QVERIFY(win.chatPane->isVisible());QVERIFY(!win.callPane->isVisible());
    }

    void realWorkspace() {
        auto url=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL");
        if(url.isEmpty())QSKIP("Run test-native-desktop.py for an isolated server");
        QTemporaryDir directory;QVERIFY(directory.isValid());
        QSettings(directory.path()+"/desktop.ini",QSettings::IniFormat).setValue("membersExpanded",true);
        DesktopWindow win(directory.path());win.setAttribute(Qt::WA_DontShowOnScreen);win.resize(1264,784);win.show();
        auto* pages=win.findChild<QStackedWidget*>();QVERIFY(pages);
        win.findChild<QLineEdit*>("serverAddress")->setText(url);
        win.findChild<QLineEdit*>("nickname")->setText("Тестер");
        win.findChild<QLineEdit*>("accessCode")->setText(qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE"));
        win.findChild<QPushButton*>("primary")->click();
        QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(),1,10000);
        auto channels=win.findChild<QListWidget*>("channels");QTRY_VERIFY_WITH_TIMEOUT(channels->count()>=2,10000);
        QVERIFY(!win.memberPanel->isVisible() && !win.expandedMembers);
        {
            QTemporaryDir importedDir;QVERIFY(importedDir.isValid());
            DesktopWindow imported(importedDir.path());imported.setAttribute(Qt::WA_DontShowOnScreen);imported.show();
            imported.address->setText(url);imported.loadLoginFile(QJsonDocument(win.profile).toJson());
            QTRY_COMPARE_WITH_TIMEOUT(imported.view,QString("profile"),10000);
            QTRY_COMPARE_WITH_TIMEOUT(imported.selfId,win.selfId,10000);QVERIFY(!imported.api.token.isEmpty());
        }
        int textChannel=-1, voiceChannel=-1;
        for(int i=0;i<channels->count();++i) {
            auto room=channels->item(i)->data(Qt::UserRole).toJsonObject();
            if(room["kind"]=="text")textChannel=i;else if(room["kind"]=="voice")voiceChannel=i;
        }
        QVERIFY(textChannel>=0&&voiceChannel>=0);
        {
            channels->setCurrentRow(voiceChannel);
            const auto channel=win.selected;
            win.openView("general");
            auto* scroll=win.detailLayout->itemAt(0)->widget()->findChild<QScrollArea*>("settingsScroll");
            QVERIFY(scroll);
            QTRY_VERIFY(scroll->verticalScrollBar()->maximum()>0);
            scroll->verticalScrollBar()->setValue(75);
            auto route=win.updates->restartView();
            QCOMPARE(route["scroll"].toInt(),75);
            DesktopWindow reopened(directory.path(),false,route);
            reopened.setAttribute(Qt::WA_DontShowOnScreen);reopened.show();
            QTRY_COMPARE(reopened.view,QString("general"));
            QCOMPARE(reopened.api.server,win.api.server);
            QVERIFY(!reopened.expandedMembers && !reopened.memberPanel->isVisible());
            QCOMPARE(reopened.selected,channel);
            auto* settings=reopened.detailLayout->itemAt(0)->widget()->findChild<QScrollArea*>("settingsScroll");
            QVERIFY(settings);
            QTRY_COMPARE(settings->verticalScrollBar()->value(),75);
            reopened.backButton->click();
            QCOMPARE(reopened.selected,channel);
            QCOMPARE(reopened.view,QString("room"));
            QVERIFY(!reopened.joining && !reopened.inCall);
            route["profile"]="different-profile";
            DesktopWindow different(directory.path(),false,route);
            QCOMPARE(different.pages->currentWidget(),different.localHome);
            QVERIFY(different.switchTarget.isEmpty());
            win.openView("room");
        }
        channels->setCurrentRow(textChannel);
        auto* edit=win.findChild<QPlainTextEdit*>("messageText");
        QElapsedTimer writeWindow;writeWindow.start();
        edit->setPlainText("Проверка нативного клиента");edit->selectAll();
        QTest::keyClick(edit,Qt::Key_B,Qt::ControlModifier);edit->moveCursor(QTextCursor::End);
        QTest::keyClick(edit,Qt::Key_Return);
        auto* messages=win.findChild<QListWidget*>("messages");
        QTRY_VERIFY_WITH_TIMEOUT(!messages->findItems("Проверка нативного клиента",Qt::MatchContains).isEmpty(),10000);
        channels->setCurrentRow(voiceChannel);QCOMPARE(edit->isVisible(),win.workspace["voiceChat"].toBool());channels->setCurrentRow(textChannel);
        QTRY_VERIFY_WITH_TIMEOUT(messages->count()>0,10000);
        QCOMPARE(win.lastMessages.first().toObject()["format"].toString(),QString(QStringLiteral("Проверка нативного клиента").size(),'1'));
        if(auto shot=qEnvironmentVariable("NIMBO_NATIVE_TEST_SCREENSHOT");!shot.isEmpty())QVERIFY(win.grab().save(shot));
        win.api.token="expired-test-session";
        bool recovered=false;QString recoveryError;
        win.api.request("GET","/api/workspace",{},[&](QJsonObject result,QString err){recovered=!result["selfId"].toString().isEmpty();recoveryError=err;});
        QTRY_VERIFY_WITH_TIMEOUT(recovered||!recoveryError.isEmpty(),8000);
        QVERIFY2(recovered,qPrintable(recoveryError));QVERIFY(!win.api.token.isEmpty() && win.api.token!="expired-test-session");
        const QFontInfo profileFont(win.profileName->font());
        QCOMPARE(profileFont.pixelSize(),12);
        QCOMPARE(profileFont.weight(),QFont::Medium);
        for(int cycle=0;cycle<3;++cycle){
            for(const auto section:{"profile","general","audio","video","channels","roles","keys"}){
                win.openView(section);
                QPointer<QWidget> page=win.detailLayout->itemAt(0)->widget();QVERIFY(page);
                win.openView("room");
                QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
                QVERIFY(page.isNull());QCOMPARE(win.detailLayout->count(),0);
            }
        }
        messageActions(win);
        if(QTest::currentTestFailed())return;
        QTest::keyClicks(win.compose,"* one");
        QTest::keyClick(win.compose,Qt::Key_Return,Qt::ShiftModifier);
        QTest::keyClicks(win.compose,"two");
        QCOMPARE(win.compose->toPlainText(),QString("• one\n• two"));
        QTest::keyClick(win.compose,Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!win.lastMessages.isEmpty() && win.lastMessages.last().toObject()["text"].toString()=="* one\n* two",4000);
        QCOMPARE(win.lastMessages.last().toObject()["format"].toString(),QString("44000044"));
        fileActions(win);
        if(QTest::currentTestFailed())return;
        longChatReactions(win);
        if(QTest::currentTestFailed())return;
        invitations(win);
        if(QTest::currentTestFailed())return;
        generalSettings(win);
        if(QTest::currentTestFailed())return;
        channelChanges(win);
        win.findChild<QPushButton*>("profileNav")->click();auto buttons=win.findChildren<QPushButton*>();
        for(auto* b:buttons)if(b->objectName()=="logout")b->click();
        QTRY_COMPARE_WITH_TIMEOUT(pages->currentIndex(),0,10000);
        DesktopWindow restored(directory.path(),true);restored.setAttribute(Qt::WA_DontShowOnScreen);restored.resize(1264,784);restored.show();
        QSet<QString> playedCues;
        QTimer cueObserver;
        connect(&cueObserver,&QTimer::timeout,&restored,[&]{
            for(auto it=restored.callSounds.cbegin();it!=restored.callSounds.cend();++it)
                if(it.value()->status()==QSoundEffect::Ready)playedCues.insert(it.key());
        });
        cueObserver.start(10);
        QSignalSpy transitions(restored.pages,&QStackedWidget::currentChanged);
        auto invalid=restored.profile["servers"].toArray().first().toObject();
        invalid["profileKey"]=QString::fromLatin1(DesktopProfile::randomKey());
        restored.switchServer(invalid);QVERIFY(restored.switchNotice->isVisibleTo(&restored));
        restored.switchAction->click();QVERIFY(!restored.switchNotice->isVisible());QVERIFY(!restored.switchProbe);
        restored.switchServer(invalid);
        QTRY_VERIFY_WITH_TIMEOUT(restored.localHome->isEnabled() && restored.localStatus->isVisible(),5000);
        QVERIFY(!restored.localStatus->text().isEmpty());QVERIFY(restored.switchNotice->isVisibleTo(&restored));QCOMPARE(restored.switchAction->text(),QString("Закрыть"));restored.switchAction->click();
        QCOMPARE(restored.pages->currentWidget(),restored.localHome);QCOMPARE(transitions.size(),0);
        auto* serverLink=restored.localHome->findChild<QPushButton*>("openSavedServer");
        QVERIFY(serverLink);
        auto ownerBadge=[](QWidget* parent)->QLabel*{
            for(auto* label:parent->findChildren<QLabel*>())
                if(label->accessibleName()=="Владелец" && label->isVisibleTo(parent))return label;
            return nullptr;
        };
        auto* savedCrown=ownerBadge(serverLink);
        QVERIFY(savedCrown);QCOMPARE(savedCrown->toolTip(),QString("Владелец при последнем входе"));
        QTest::mouseClick(serverLink,Qt::LeftButton,Qt::NoModifier,savedCrown->mapTo(serverLink,savedCrown->rect().center()));
        QCOMPARE(restored.pages->currentWidget(),restored.localHome);
        QTRY_COMPARE_WITH_TIMEOUT(restored.findChild<QStackedWidget*>()->currentIndex(),1,10000);
        QTRY_VERIFY_WITH_TIMEOUT(!restored.rooms.isEmpty(),5000);
        QVERIFY(!restored.memberPanel->isVisible() && !restored.expandedMembers);
        restored.setMemberPanel(true,false);
        QTRY_COMPARE(restored.memberPanel->geometry().left(),258);
        QCOMPARE(transitions.size(),1);QCOMPARE(transitions.first().first().toInt(),1);
        restored.openView("profile");
        QCOMPARE(restored.self["role"].toString(),QString("owner"));
        QTRY_VERIFY_WITH_TIMEOUT(ownerBadge(restored.detailPage),3000);
        auto* currentCrown=ownerBadge(restored.detailPage);
        QCOMPARE(currentCrown->toolTip(),QString("Вы владелец"));
        restored.openView("room");
        QString invite,inviteError;
        restored.api.request("POST","/api/invitations",{{"seconds",3600},{"singleUse",false}},[&](auto data,QString err){invite=data.value("code").toString();inviteError=err;});
        QTRY_VERIFY_WITH_TIMEOUT(!invite.isEmpty()||!inviteError.isEmpty(),5000);QVERIFY2(inviteError.isEmpty(),qPrintable(inviteError));
        QTemporaryDir otherDir;DesktopWindow peer(otherDir.path(),true);peer.setAttribute(Qt::WA_DontShowOnScreen);peer.show();
        peer.address->setText(url);peer.nickname->setText("Собеседник");peer.password->setText(invite);peer.loginButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!peer.rooms.isEmpty(),5000);
        peer.openView("profile");
        auto* peerLink=peer.detailPage->findChild<QPushButton*>("openSavedServer");QVERIFY(peerLink);
        QTRY_VERIFY_WITH_TIMEOUT(peerLink->isVisibleTo(peer.detailPage),3000);
        QVERIFY(!ownerBadge(peer.detailPage));peer.openView("room");
        peer.removeKeys();peer.profile["hotkeys"]=QJsonObject{};
        auto choose=[&](DesktopWindow& w,QString type){for(int i=0;i<w.channels->count();++i)if(w.channels->item(i)->data(Qt::UserRole).toJsonObject().value("kind")==type){w.channels->setCurrentRow(i);return;}QFAIL("Missing channel");};
        choose(restored,"voice");choose(peer,"voice");restored.emptyRoom->click();peer.emptyRoom->click();
        QTRY_VERIFY_WITH_TIMEOUT(restored.inCall&&peer.inCall,20000);
        const auto originalRoom=restored.activeVoice;
        auto countMember=[&](DesktopWindow& observer,QString room,QString id){
            int count=0;
            for(auto entry:observer.roomPeople(room))
                if(entry.toObject()["identity"].toString().section('.',0,0)==id)++count;
            return count;
        };
        QTRY_COMPARE(countMember(peer,originalRoom,restored.selfId),1);
        auto oldSession=restored.callIdentity;
        restored.leaveCall();restored.join();
        QTRY_VERIFY_WITH_TIMEOUT(restored.inCall && !restored.callIdentity.isEmpty() && restored.callIdentity!=oldSession,10000);
        auto seesCurrent=[&]{for(auto entry:peer.roomPeople(originalRoom))if(entry.toObject()["identity"]==restored.callIdentity)return true;return false;};
        QTRY_VERIFY_WITH_TIMEOUT(seesCurrent() && countMember(peer,originalRoom,restored.selfId)==1,5000);
        QString adjacent;
        for(auto value:restored.rooms){auto room=value.toObject();if(room["kind"]=="voice" && room["id"]!=originalRoom){adjacent=room["id"].toString();break;}}
        QVERIFY(!adjacent.isEmpty());
        auto selectId=[&](QString id){for(int i=0;i<restored.channels->count();++i)if(restored.channels->item(i)->data(Qt::UserRole).toJsonObject()["id"]==id){restored.channels->setCurrentRow(i);return;}QFAIL("Missing voice room");};
        selectId(adjacent);restored.join();QTRY_VERIFY_WITH_TIMEOUT(restored.inCall && restored.activeVoice==adjacent,10000);
        QTRY_COMPARE_WITH_TIMEOUT(countMember(peer,originalRoom,restored.selfId),0,5000);
        selectId(originalRoom);restored.join();QTRY_VERIFY_WITH_TIMEOUT(restored.inCall && restored.activeVoice==originalRoom,10000);
        QTRY_VERIFY_WITH_TIMEOUT(seesCurrent() && countMember(peer,originalRoom,restored.selfId)==1,5000);
        peer.refresh();QTRY_COMPARE_WITH_TIMEOUT(countMember(peer,adjacent,restored.selfId),0,5000);
        QCOMPARE(countMember(restored,originalRoom,restored.selfId),1);
        auto ownSidebarRow=[&]() -> QListWidgetItem* {
            for(int i=0;i<restored.channels->count();++i){
                auto* item=restored.channels->item(i);
                auto identity=item->data(Qt::UserRole+2).toJsonObject()["identity"].toString();
                if(!identity.isEmpty() && identity.section('.',0,0)==restored.selfId)return item;
            }
            return nullptr;
        };
        auto controls=[&]()->QWidget*{
            for(int i=0;i<restored.channels->count();++i){
                auto* item=restored.channels->item(i);
                if(item->data(Qt::UserRole).toJsonObject()["id"]==originalRoom)return restored.channels->itemWidget(item);
            }
            return nullptr;
        };
        QTRY_VERIFY(controls());
        const auto rowRect=restored.channels->visualItemRect(restored.channels->currentItem());
        QWidget* leaveControl=controls();
        if(restored.workspace["voiceChat"].toBool()){
            QCOMPARE(controls()->objectName(),QStringLiteral("channelActions"));
            leaveControl=controls()->findChild<QPushButton*>("channelLeave");
            QVERIFY(leaveControl);
        }
        QCOMPARE(leaveControl->objectName(),QStringLiteral("channelLeave"));
        QCOMPARE(QRect(leaveControl->mapTo(restored.channels->viewport(),QPoint()),leaveControl->size()),QRect(rowRect.right()-35,rowRect.top()+(rowRect.height()-30)/2,30,30));
        QVERIFY(!controls()->geometry().contains(rowRect.center()));
        QTRY_VERIFY(ownSidebarRow());
        const auto selectedBeforeClick=restored.selected;
        const auto ownPoint=restored.channels->visualItemRect(ownSidebarRow()).center();
        QVERIFY(!(ownSidebarRow()->flags()&Qt::ItemIsSelectable));
        QTest::mouseMove(restored.channels->viewport(),ownPoint);
        QTest::mouseClick(restored.channels->viewport(),Qt::LeftButton,Qt::NoModifier,ownPoint);
        QCOMPARE(restored.selected,selectedBeforeClick);QVERIFY(!selectedBeforeClick.isEmpty());QVERIFY(restored.inCall);
        choose(restored,"text");
        restored.setMemberPanel(false,false);
        QCoreApplication::processEvents();
        QVERIFY(restored.dock->isVisible());
        auto dockRight=[&]{return restored.dock->mapTo(&restored,QPoint(restored.dock->width(),0)).x();};
        const int collapsedRight=dockRight();
        for(qreal fraction:{0.25,0.5,0.75,1.0}){
            restored.rosterProgress=fraction;restored.layoutMemberPanel();QCoreApplication::processEvents();
            QVERIFY(qAbs(dockRight()-collapsedRight)<=1);
        }
        restored.setMemberPanel(true,false);
        choose(restored,"voice");
        {
            QTemporaryDir deviceDir;
            DesktopWindow sameProfile(deviceDir.path(),true);
            sameProfile.setAttribute(Qt::WA_DontShowOnScreen);sameProfile.show();
            sameProfile.profile=restored.profile;sameProfile.openLocalHome();
            sameProfile.localHome->findChild<QPushButton*>("openSavedServer")->click();
            QTRY_COMPARE(sameProfile.pages->currentIndex(),1);
            choose(sameProfile,"voice");
            auto otherSessionRow=[&]()->QListWidgetItem*{
                for(int row=0;row<sameProfile.channels->count();++row){
                    auto* item=sameProfile.channels->item(row);
                    if(item->data(Qt::UserRole+2).toJsonObject()["identity"]==restored.callIdentity)return item;
                }
                return nullptr;
            };
            QTRY_VERIFY_WITH_TIMEOUT(otherSessionRow(),7000);
            QVERIFY(otherSessionRow()->text().endsWith(" · вы"));
            QVERIFY(!sameProfile.inCall && !sameProfile.joining);
            auto* voiceItem=sameProfile.channels->currentItem();QVERIFY(voiceItem);
            QTest::mouseClick(sameProfile.channels->viewport(),Qt::LeftButton,Qt::NoModifier,sameProfile.channels->visualItemRect(voiceItem).center());
            QTRY_VERIFY2_WITH_TIMEOUT(sameProfile.inCall,qPrintable("Выбран канал "+sameProfile.selected+"; статус "+sameProfile.status->text()),10000);
            QCOMPARE(sameProfile.selfId,restored.selfId);
            QVERIFY(sameProfile.callIdentity!=restored.callIdentity);
            auto stageSessions=[&]{
                QSet<QString> identities;
                for(auto* tile:restored.stageCards->findChildren<QWidget*>()){
                    auto identity=tile->property("connectionIdentity").toString();
                    if(!identity.isEmpty() && tile->isVisibleTo(restored.stageCards))identities.insert(identity);
                }
                return identities;
            };
            QTRY_COMPARE_WITH_TIMEOUT(stageSessions(),(QSet<QString>{restored.callIdentity,peer.callIdentity,sameProfile.callIdentity}),7000);
            sameProfile.media->changeVideo(false,1,{},{},{});
            QTRY_VERIFY_WITH_TIMEOUT(restored.trackFrames.contains(sameProfile.callIdentity+"/camera"),7000);
            QVERIFY(!restored.trackFrames.contains(restored.callIdentity+"/camera"));
            QTRY_VERIFY(sameProfile.localPerson()["speaking"].toBool());
            sameProfile.muteButton->click();
            QPointer<QSoundEffect> localMute=sameProfile.callSounds.value("voice-mute");
            QVERIFY(localMute);
            QTRY_VERIFY_WITH_TIMEOUT(localMute && localMute->status()==QSoundEffect::Ready,4000);
            QVERIFY(!sameProfile.localPerson()["speaking"].toBool());
            QVERIFY(!sameProfile.localPerson()["mic"].toBool());
            auto remoteMic=[&]{
                for(const auto p:restored.liveRoster)
                    if(p.toObject()["identity"]==sameProfile.callIdentity)return p.toObject()["mic"].toBool();
                return true;
            };
            QTRY_VERIFY_WITH_TIMEOUT(!remoteMic(),5000);
            sameProfile.muteButton->click();
            QTRY_VERIFY_WITH_TIMEOUT(remoteMic(),5000);
            sameProfile.media->changeVideo(false,0,{},{},{});
            QTRY_VERIFY_WITH_TIMEOUT(!restored.trackFrames.contains(sameProfile.callIdentity+"/camera"),7000);
            for(int cycle=0;cycle<3;++cycle){
                sameProfile.media->changeVideo(false,1,{},{},{});
                QTRY_VERIFY_WITH_TIMEOUT(restored.trackFrames.contains(sameProfile.callIdentity+"/camera"),7000);
                sameProfile.media->changeVideo(false,0,{},{},{});
                QTRY_VERIFY_WITH_TIMEOUT(!restored.trackFrames.contains(sameProfile.callIdentity+"/camera"),7000);
            }
            sameProfile.joinButton->click();
            QTRY_VERIFY_WITH_TIMEOUT(!sameProfile.inCall,7000);
            QTRY_COMPARE_WITH_TIMEOUT(stageSessions(),(QSet<QString>{restored.callIdentity,peer.callIdentity}),7000);
            QVERIFY(restored.inCall);
            for(const auto cue:{"join","leave","mute","unmute","video-on","video-off"}){
                const QString key=QStringLiteral("voice-")+cue;
                QTRY_VERIFY2_WITH_TIMEOUT(playedCues.contains(key),qPrintable(key),4000);
            }
        }
        restored.media->changeVideo(false,1,{},{},{});
        peer.media->changeVideo(false,1,{},{},{});
        QSignalSpy stats(restored.media.get(),&VoiceEvents::statistics);
        QTRY_VERIFY_WITH_TIMEOUT(!stats.empty()&&stats.last()[1].toULongLong()>0&&stats.last()[2].toULongLong()>0,15000);
        QTRY_VERIFY_WITH_TIMEOUT(!restored.trackFrames.isEmpty()&&!restored.liveRoster.isEmpty(),5000);
        auto card=[&](QString name)->QWidget*{for(auto* w:restored.stageCards->findChildren<QWidget*>(name))if(w->isVisibleTo(restored.stageCards))return w;return nullptr;};
        QTRY_VERIFY(card("cameraCard")&&card("voiceCard"));
        auto matchesGallery=[&]{
            auto* gallery=restored.stageCards->findChild<QWidget*>("callPersonGallery");
            if(!gallery || !card("voiceCard") || !card("cameraCard"))return false;
            const auto fitted=CallGallery::fillParticipants(gallery->size(),2);
            const auto voice=card("voiceCard")->size(),camera=card("cameraCard")->size();
            return (voice==fitted.tileAt(0)&&camera==fitted.tileAt(1))||(voice==fitted.tileAt(1)&&camera==fitted.tileAt(0));
        };
        QTRY_VERIFY(matchesGallery());
        auto wide=restored.size();restored.resize(850,wide.height());QTRY_VERIFY(matchesGallery());
        restored.resize(wide);QTRY_VERIFY(matchesGallery());
        peer.media->changeVideo(true,1,{},{},{});
        QTRY_VERIFY_WITH_TIMEOUT(card("screenCard")&&card("cameraCard"),8000);
        auto* group=card("screenCard")->parentWidget();QCOMPARE(group->objectName(),QString("callScreenGallery"));
        QCOMPARE(card("screenCard")->size(),group->size());
        QVERIFY(card("screenCard")->parentWidget()!=card("cameraCard")->parentWidget());
        auto* expand=card("screenCard")->findChild<QPushButton*>();QVERIFY(expand);expand->click();
        auto* viewer=restored.findChild<QWidget*>("streamViewer");QTRY_VERIFY(viewer&&viewer->isVisible());
        auto viewerButton=[&](const QString& name){
            for(auto* b:viewer->findChildren<QPushButton*>())if(b->accessibleName()==name)return b;
            return static_cast<QPushButton*>(nullptr);
        };
        // Keep the full-size mini player test in a viewport with room for it beside chat and members.
        restored.resize(qMax(1440,restored.width()),restored.height());
        QTRY_VERIFY(restored.stage->width()>320);
        auto* minimize=viewerButton("Свернуть трансляцию");QVERIFY(minimize);minimize->click();
        QTRY_COMPARE(viewer->width(),320);QVERIFY(viewerButton("Развернуть трансляцию"));
        viewerButton("Развернуть трансляцию")->click();QVERIFY(viewer->width()>320);
        choose(restored,"text");QTRY_COMPARE(viewer->width(),320);
        auto* surface=viewer->findChild<QWidget*>("streamSurface");QVERIFY(surface);
        auto drag=[&](QWidget* target,QPoint delta){
            const auto center=target->rect().center();
            QTest::mousePress(target,Qt::LeftButton,Qt::NoModifier,center);
            QTest::mouseMove(target,center+delta);
            QTest::mouseRelease(target,Qt::LeftButton,Qt::NoModifier,center);
        };
        const auto before=viewer->pos();drag(surface,{-88,30});
        QVERIFY(viewer->x()<before.x());QVERIFY(viewer->y()>before.y());
        const auto moved=viewer->pos();restored.syncViewer(false);QCOMPARE(viewer->pos(),moved);
        auto* grip=viewer->findChild<QWidget*>("streamResizeGrip");QVERIFY(grip);
        const int oldWidth=viewer->width();drag(grip,{-32,16});QVERIFY(viewer->width()>oldWidth);
        auto* sound=viewerButton("Заглушить трансляцию у себя");QVERIFY(sound);sound->click();
        QVERIFY(viewerButton("Включить звук трансляции у себя"));QVERIFY(!restored.mutedStreams.isEmpty());
        drag(surface,{-3000,3000});
        const auto* area=restored.messages->viewport();
        QVERIFY(QRect(area->mapTo(&restored,QPoint()),area->size()).contains(viewer->geometry()));
        choose(restored,"voice");QTRY_VERIFY(!viewer->isVisible());
        QTRY_VERIFY(card("screenCard"));
        expand=card("screenCard")->findChild<QPushButton*>();QVERIFY(expand);expand->click();QTRY_VERIFY(viewer->isVisible());
        peer.media->changeVideo(true,0,{},{},{});
        QTRY_VERIFY(!viewer->isVisible());
        if(qEnvironmentVariableIsSet("NIMBO_QA_CAPTURE_WINDOW")){
            const auto windowName="Nimbo — QA "+QUuid::createUuid().toString(QUuid::WithoutBraces);
            QProcess target;
            target.start(QCoreApplication::applicationFilePath(),{"--capture-target",windowName});
            QVERIFY(target.waitForStarted(5000));
            const auto stopTarget=qScopeGuard([&]{
                target.terminate();
                if(!target.waitForFinished(2000)){target.kill();target.waitForFinished(2000);}
            });
            QVERIFY2(target.waitForReadyRead(5000), "The capture target did not paint its first frame");
            QCOMPARE(target.readLine().trimmed(),QByteArray("painted"));
            auto source=[&]{
                for(const auto& w:QWindowCapture::capturableWindows())if(w.description()==windowName)return w;
                return QCapturableWindow{};
            };
            QTRY_VERIFY_WITH_TIMEOUT(source().isValid(),3500);
            QElapsedTimer captureTime;captureTime.start();
            QTimer::singleShot(0,&peer,[&]{
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if(!dialog)dialog=peer.findChild<QDialog*>("sharePicker");
                QVERIFY(dialog);QTimer::singleShot(3000,dialog,&QDialog::reject);
                QVERIFY(dialog->windowFlags().testFlag(Qt::FramelessWindowHint));
                auto* confirm=dialog->findChild<QPushButton*>("confirm");QVERIFY(confirm && !confirm->isEnabled());
                auto checkCards=[&]{
                    const auto cards=dialog->findChildren<QPushButton*>("source");
                    QVERIFY(!cards.isEmpty());
                    for(auto* card:cards){
                        card->layout()->activate();
                        const auto labels=card->findChildren<QLabel*>(Qt::FindDirectChildrenOnly);
                        QCOMPARE(labels.size(),2);
                        QVERIFY(card->rect().contains(labels[0]->geometry()));
                        QVERIFY(card->rect().contains(labels[1]->geometry()));
                        QVERIFY(labels[1]->y()>labels[0]->geometry().bottom());
                        QVERIFY(!labels[1]->text().isEmpty());
                    }
                    if(cards.size()>3)QVERIFY(cards[3]->y()>cards[0]->geometry().bottom());
                };
                checkCards();
                dialog->findChild<QPushButton*>("source")->click();
                QVERIFY(confirm->isEnabled());
                for(auto* tab:dialog->findChildren<QPushButton*>())if(tab->text()=="Программы"){tab->click();break;}
                QCoreApplication::processEvents();checkCards();QVERIFY(!confirm->isEnabled());
                for(auto* button:dialog->findChildren<QPushButton*>("source"))
                    if(button->accessibleName()==windowName){
                        auto* scroll=dialog->findChild<QScrollArea*>();
                        scroll->ensureWidgetVisible(button);QCoreApplication::processEvents();
                        QTest::mouseClick(button,Qt::LeftButton,Qt::NoModifier,button->rect().center());break;
                    }
                QVERIFY(confirm->isEnabled());confirm->click();
            });
            peer.chooseVideo(true);
            QTRY_VERIFY_WITH_TIMEOUT(peer.screenMode==4 || !peer.status->text().isEmpty(),5000);
            QVERIFY2(peer.screenMode==4,qPrintable(peer.status->text()));
            const auto track=peer.callIdentity+"/screen";
            QTRY_VERIFY_WITH_TIMEOUT(!peer.trackFrames.value(track).isNull() || peer.screenMode!=4,20000);
            QVERIFY2(!peer.trackFrames.value(track).isNull(),qPrintable(peer.status->text()));
            qInfo()<<"Window capture first preview (ms)"<<captureTime.elapsed();
            auto greenFrame=[](const QImage& frame){
                if(frame.isNull())return false;
                const auto color=frame.pixelColor(frame.width()/2,frame.height()/2);
                return color.green()>150 && color.red()<85 && color.blue()<120;
            };
            auto previewColor=[&]{
                const auto frame=peer.trackFrames.value(track);
                return frame.isNull()?QString("missing"):frame.pixelColor(frame.width()/2,frame.height()/2).name();
            };
            QTRY_VERIFY2_WITH_TIMEOUT(greenFrame(peer.trackFrames.value(track)),qPrintable("Capture preview center: "+previewColor()),8000);
            const auto received=[&]{
                const auto frame=restored.trackFrames.value(peer.callIdentity+"/screen");
                if(frame.isNull())return false;
                const auto color=frame.pixelColor(frame.width()/2,frame.height()/2);
                return color.green()>150 && color.red()<85 && color.blue()<120;
            };
            QTRY_VERIFY_WITH_TIMEOUT(received(),10000);
            qInfo()<<"Window capture first decoded color (ms)"<<captureTime.elapsed();
            // The source is a disposable child, so both graceful closure and
            // forced exit can be tested without touching the desktop owner's apps.
            QSignalSpy lost(peer.media.get(),&VoiceEvents::videoModeChanged);
            QSignalSpy audio(peer.media.get(),&VoiceEvents::screenAudioChanged);
            peer.media->setScreenAudio(true);
            QTRY_VERIFY_WITH_TIMEOUT(!audio.isEmpty(),8000);
            const bool audioStarted=audio.last()[0].toBool();
            if(audioStarted)QCOMPARE(peer.media->activeScreenAudioResources(),3);
            int foreignFrames=0;
            QObject observed;
            connect(restored.media.get(),&VoiceEvents::participantFrame,&observed,[&](const QString& member,bool screen,const QImage& frame){
                if(member!=peer.callIdentity || !screen || frame.isNull())return;
                const auto center=frame.pixelColor(frame.width()/2,frame.height()/2);
                const bool black=center.red()<25 && center.green()<25 && center.blue()<25;
                if(!greenFrame(frame) && !black)++foreignFrames;
            });
            const auto handle=[&]{
                const auto title=windowName.toStdWString();
                const auto hwnd=FindWindowW(nullptr,title.c_str());
                DWORD owner=0;if(hwnd)GetWindowThreadProcessId(hwnd,&owner);
                return owner==DWORD(target.processId())?hwnd:nullptr;
            };
            HWND captured=handle();QVERIFY(captured);
            QWidget unrelated;unrelated.setWindowTitle("Nimbo unrelated red fixture");unrelated.resize(320,200);
            unrelated.setStyleSheet("background:#f00000");unrelated.show();unrelated.raise();unrelated.activateWindow();
            ShowWindow(captured,SW_MINIMIZE);QTest::qWait(500);QVERIFY(peer.screenMode==4);
            ShowWindow(captured,SW_RESTORE);QTRY_VERIFY_WITH_TIMEOUT(received(),6000);
            QVERIFY(PostMessageW(captured,WM_CLOSE,0,0));
            QTRY_VERIFY_WITH_TIMEOUT(target.state()==QProcess::NotRunning,5000);
            QTRY_VERIFY_WITH_TIMEOUT(peer.screenMode==0 && !lost.isEmpty(),5000);
            QVERIFY(lost.last()[2].toString().contains("SHARE_SOURCE_LOST"));
            QCOMPARE(peer.media->activeEncoderQueues(),1); // Camera still active.
            QCOMPARE(peer.media->activeScreenAudioResources(),0);
            QTRY_VERIFY_WITH_TIMEOUT(!restored.trackFrames.contains(peer.callIdentity+"/screen"),8000);
            QVERIFY(peer.inCall && restored.inCall);QCOMPARE(foreignFrames,0);
            // A replacement window with the same title must never inherit the share.
            target.start(QCoreApplication::applicationFilePath(),{"--capture-target",windowName});
            QVERIFY(target.waitForStarted(5000));QVERIFY(target.waitForReadyRead(5000));
            QCOMPARE(target.readLine().trimmed(),QByteArray("painted"));
            QTRY_VERIFY_WITH_TIMEOUT(source().isValid(),3500);QTest::qWait(600);
            QCOMPARE(peer.screenMode,0);QVERIFY(!restored.trackFrames.contains(peer.callIdentity+"/screen"));
            peer.media->changeVideo(true,4,{},{},source());QTRY_COMPARE(peer.screenMode,4);
            QTRY_VERIFY_WITH_TIMEOUT(received(),10000);
            target.kill();QTRY_VERIFY_WITH_TIMEOUT(target.state()==QProcess::NotRunning,5000);
            QTRY_COMPARE_WITH_TIMEOUT(peer.screenMode,0,5000);
            QVERIFY(lost.last()[2].toString().contains("SHARE_SOURCE_LOST"));
            QTRY_VERIFY_WITH_TIMEOUT(!restored.trackFrames.contains(peer.callIdentity+"/screen"),8000);
            QCOMPARE(peer.media->activeEncoderQueues(),1);QCOMPARE(peer.media->activeScreenAudioResources(),0);
            QVERIFY(peer.inCall && restored.inCall);QCOMPARE(foreignFrames,0);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!card("screenCard")&&card("cameraCard"),8000);
        // The preceding chat and call stress share the real per-member write quota.
        // Wait for the normal server window before exercising the first moderation action.
        if(writeWindow.elapsed()<61000)QTest::qWait(int(61000-writeWindow.elapsed()));
        auto control=[&](const QString& caption)->QPushButton*{
            for(auto* b:restored.stageCards->findChildren<QPushButton*>("mediaModeration"))
                if(b->isVisibleTo(restored.stageCards)&&b->accessibleName()==caption)return b;
            return nullptr;
        };
        QTRY_VERIFY(control("Выключить микрофон: Собеседник"));
        control("Выключить микрофон: Собеседник")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!restored.mediaModerationBusy,10000);
        QVERIFY2(restored.status->text().isEmpty(),qPrintable(restored.status->text()));
        QTRY_VERIFY_WITH_TIMEOUT(peer.muted,8000);
        peer.muteButton->click();QTRY_VERIFY(!peer.muted);
        restored.memberMenu(restored.selfId,restored.mapToGlobal(QPoint(400,200)));
        QVERIFY(!restored.findChild<QFrame*>("participantMenu"));
        restored.memberMenu(peer.selfId,restored.mapToGlobal(QPoint(400,200)));
        auto* menu=restored.findChild<QFrame*>("participantMenu");QVERIFY(menu);
        auto* volume=menu->findChild<QSlider*>();QVERIFY(volume);volume->setValue(15);
        QCOMPARE(QSettings(restored.dataPath+"/desktop.ini",QSettings::IniFormat).value("volume/"+url+"/"+peer.selfId).toInt(),75);
        menu->close();
        restored.muteButton->click();QVERIFY(restored.muted);
        auto shot=qEnvironmentVariable("NIMBO_NATIVE_TEST_SCREENSHOT");QTest::qWait(120);
        QVERIFY(restored.grab().save(QFileInfo(shot).absolutePath()+"/voice-room.png"));
        auto second=qEnvironmentVariable("NIMBO_NATIVE_TEST_URL2");QVERIFY(!second.isEmpty());
        restored.switchServer({{"url",second},{"displayName","Тестер"},{"profileKey",QString::fromLatin1(DesktopProfile::randomKey())}},true,qEnvironmentVariable("NIMBO_NATIVE_TEST_CODE2"));
        QTRY_COMPARE_WITH_TIMEOUT(restored.api.server,QUrl(second),8000);QVERIFY(restored.inCall&&restored.muted);QCOMPARE(restored.callOrigin,url);
        QCOMPARE(restored.dock->parentWidget(),restored.header);
        QVERIFY(restored.callReturn->isVisible());
        QVERIFY(restored.callServer->mapTo(restored.callReturn,QPoint()).y()<restored.callLabel->mapTo(restored.callReturn,QPoint()).y());
        const auto identityBeforeReturn=restored.callIdentity;
        QElapsedTimer switchClock;switchClock.start();
        restored.callReturn->click();QTRY_COMPARE_WITH_TIMEOUT(restored.api.server,QUrl(url),8000);QCOMPARE(restored.selected,originalRoom);
        qInfo()<<"Prepared server return (click through workspace render), ms:"<<switchClock.elapsed();
        QCOMPARE(restored.callIdentity,identityBeforeReturn);
        for(const auto& value:restored.profile["servers"].toArray())if(value.toObject()["url"]==second)restored.switchServer(value.toObject());
        QTRY_COMPARE(restored.api.server,QUrl(second));
        QVERIFY(!restored.memberPanel->isVisible() && !restored.expandedMembers);
        restored.setMemberPanel(true,false);
        choose(restored,"text");QTRY_VERIFY_WITH_TIMEOUT(!restored.loadingMessages,5000);QVERIFY(restored.lastMessages.isEmpty());
        bool newRoom=false;
        restored.api.request("POST","/api/channels",{{"name","Комната второго сервера"},{"kind","text"},{"section","text"}},[&](QJsonObject,QString error){newRoom=error.isEmpty();});
        QTRY_VERIFY(newRoom);restored.refresh();
        QTRY_VERIFY(!restored.channels->findItems("Комната второго сервера",Qt::MatchExactly).isEmpty());
        restored.openView("audio");
        restored.serverSwitch->click();
        auto* picker=restored.findChild<QGraphicsView*>("serverMenu");QVERIFY(picker);
        QTest::qWait(180);
        QGraphicsProxyWidget* other=nullptr;
        for(auto* item:picker->scene()->items())
            if(auto* card=qgraphicsitem_cast<QGraphicsProxyWidget*>(item);card && card->widget()->accessibleName().endsWith(QUrl(url).authority()) && !card->widget()->property("currentServer").toBool())other=card;
        QVERIFY(other);
        const auto point=picker->mapFromScene(other->mapToScene(QPointF(93,23)));
        QCOMPARE(picker->itemAt(point),static_cast<QGraphicsItem*>(other));
        QTest::mouseClick(picker->viewport(),Qt::LeftButton,Qt::NoModifier,point);
        QTRY_VERIFY_WITH_TIMEOUT(restored.api.server==QUrl(url) || (restored.switchNotice->isVisible() && !restored.switchProbe),8000);
        QVERIFY2(restored.api.server==QUrl(url),qPrintable(restored.switchMessage->text()));
        QTRY_COMPARE_WITH_TIMEOUT(restored.api.server,QUrl(url),8000);QCOMPARE(restored.kind,QString("voice"));
        QVERIFY(!restored.memberPanel->isVisible() && !restored.expandedMembers);
        auto exitControl=[&]()->QPushButton*{
            for(auto* b:restored.channels->findChildren<QPushButton*>())
                if(b->isVisibleTo(restored.channels) && b->accessibleName().startsWith("Выйти из комнаты:"))return b;
            return nullptr;
        };
        QVERIFY(restored.channels->findItems("Комната второго сервера",Qt::MatchExactly).isEmpty());
        QTRY_VERIFY(exitControl());QVERIFY(!exitControl()->visibleRegion().isEmpty());
        QCOMPARE(restored.activeVoice,originalRoom);QVERIFY(restored.joinButton->isVisibleTo(&restored));
        choose(restored,"text");QTRY_VERIFY_WITH_TIMEOUT(!restored.lastMessages.isEmpty(),5000);QVERIFY(restored.inCall);
        restored.setMemberPanel(true,false);restored.memberToggle->click();QTRY_VERIFY(!restored.memberPanel->isVisible());QVERIFY(restored.memberToggle->isVisible());QVERIFY(!restored.members->isVisible());
        restored.memberToggle->click();QTRY_VERIFY(restored.members->isVisible());QTRY_COMPARE(restored.memberPanel->height(),restored.memberPanel->parentWidget()->height()-16);
        restored.settingsButton->click();QCOMPARE(restored.view,QString("general"));QVERIFY(restored.memberPanel->isVisible());restored.backButton->click();
        QVERIFY(restored.memberPanel->isVisible());
        QVERIFY(QSettings(directory.path()+"/desktop.ini",QSettings::IniFormat).value("membersExpanded").toBool());
        QSignalSpy deviceChanges(peer.media.get(),&VoiceEvents::audioDeviceSelected);
        peer.media->selectAudioDevice(true,"missing-test-device");
        QTRY_COMPARE(deviceChanges.count(),1);
        QVERIFY(!deviceChanges.last().at(2).toString().isEmpty());QVERIFY(peer.inCall);
        QCOMPARE(peer.inputDevice,deviceChanges.last().at(1).toByteArray());
        peer.media->selectAudioDevice(false,{});
        QTRY_COMPARE(deviceChanges.count(),2);
        QVERIFY(deviceChanges.last().at(2).toString().isEmpty());QVERIFY(peer.inCall);
        peer.media->localConnectionQualityChanged("poor");
        QCOMPARE(peer.networkDot->toolTip(),QString("Нестабильная связь в звонке"));
        QVERIFY(!peer.networkWarning->isHidden());
        peer.workspaceLatency=2010;peer.media->localConnectionQualityChanged({});
        QCOMPARE(peer.latencyBadge->text(),QString("2010 мс"));
        QVERIFY(peer.networkWarning->isHidden());
        peer.workspaceFailed=true;peer.updateNetworkIndicator();
        QCOMPARE(peer.networkDot->accessibleName(),QString("Не удалось обновить список каналов"));QVERIFY(peer.latencyBadge->isHidden());
        peer.workspaceFailed=false;peer.workspaceLatency=700;peer.updateNetworkIndicator();
        QCOMPARE(peer.networkDot->accessibleName(),QString("Соединение в порядке"));
        const auto identity=peer.callIdentity;QVERIFY(!identity.isEmpty());
        const auto voice=peer.activeVoice;
        const QJsonObject mine{{"identity",identity},{"name","QA-call"}};
        const QJsonObject otherDevice{{"identity",peer.selfId+".other-device"},{"name","QA-other"}};
        const QJsonObject staleRoom{{"people",QJsonArray{mine,otherDevice}}};
        auto stale=peer.workspace;stale["presence"]=QJsonObject{{voice,staleRoom}};peer.renderWorkspace(stale);
        auto* sideExit=exitControl();QVERIFY(sideExit);
        QTest::mouseClick(sideExit,Qt::LeftButton);peer.media->stop();QTRY_VERIFY_WITH_TIMEOUT(!restored.inCall&&!peer.inCall,8000);
        peer.renderWorkspace(stale);
        QCOMPARE(peer.workspace["presence"].toObject()[voice].toObject()["people"].toArray(),QJsonArray{otherDevice});
        QVERIFY(peer.channels->findItems("QA-call",Qt::MatchStartsWith).isEmpty());
        QCOMPARE(peer.channels->findItems("QA-other",Qt::MatchStartsWith).size(),1);
        peer.openView("general");
        QVERIFY(!peer.detailPage->findChild<QWidget*>("storageMeter"));QVERIFY(!peer.detailPage->findChild<QWidget*>("antivirusSettings"));
        auto* updatesPanel=peer.detailPage->findChild<QWidget*>("serverUpdates");QVERIFY(updatesPanel);
        for(auto* child:updatesPanel->findChildren<QPushButton*>())if(child->text().startsWith("Откатиться"))QVERIFY(child->isHidden());
        if(auto out=qEnvironmentVariable("NIMBO_SETTINGS_SHOTS");!out.isEmpty()){
            QTest::qWait(250);QVERIFY(peer.grab().save(out+"/member-general.png"));
        }
        stageBadLocalRelease(peer);
        for(auto* b:updatesPanel->findChildren<QPushButton*>())if(b->text()=="Обновить")b->click();
        QTRY_VERIFY(peer.updates->status().contains("Контрольная сумма"));
        QVERIFY(!QFile::exists(qEnvironmentVariable("NIMBO_QA_UPDATE_INBOX")+"/install"));
        peer.openView("room");
        // The message, administration, and call stress phases share the server's
        // per-member write limit. Start moderation in the next real quota window.
        if(writeWindow.elapsed()<61000)QTest::qWait(int(61000-writeWindow.elapsed()));
        memberSettings(restored,peer.selfId);


    }
};
int main(int argc,char** argv){
    QString platform=qEnvironmentVariable("QT_QPA_PLATFORM","windows");
    for(int i=1;i+1<argc;++i)
        if(qstrcmp(argv[i],"-platform")==0)platform=QString::fromLocal8Bit(argv[i+1]);
    const auto backend=platform.section(':',0,0);
    const auto plugin=QFileInfo(QString::fromLocal8Bit(argv[0])).absoluteDir().filePath("platforms/q"+backend+".dll");
    if(!QFileInfo::exists(plugin)){
        std::fprintf(stderr,"Requested Qt platform is absent from the test deployment: %s\n",qPrintable(backend));
        return 2;
    }
    QApplication application(argc,argv);application.setApplicationVersion(NIMBO_DESKTOP_VERSION);
    const auto arguments=application.arguments();
    if(arguments.size()==3 && arguments[1]=="--virtual-share-audio"){
        // Never select the user's default endpoint as a fallback.
        QAudioDevice output;
        for(const auto& device:QMediaDevices::audioOutputs())
            if(device.description().contains("Steam Streaming Speakers",Qt::CaseInsensitive))output=device;
        if(output.isNull())return 2;
        QSoundEffect phrase(output);
        phrase.setLoopCount(QSoundEffect::Infinite);phrase.setSource(QUrl::fromLocalFile(arguments[2]));phrase.play();
        QWidget window;window.setAttribute(Qt::WA_ShowWithoutActivating);
        window.setWindowTitle(qEnvironmentVariable("NIMBO_SHARE_AUDIO_TEST_WINDOW"));window.resize(200,80);window.show();
        return application.exec();
    }
    if(arguments.size()==3 && arguments[1]=="--write-test-microphone"){
        // Chromium's default fake microphone also emits a beep. Feed it the
        // same quiet phrase and rest used by the native synthetic participant.
        auto pcm=soundCheckPhrase(48000);
        for(auto& sample:pcm)sample/=3;
        pcm.resize(6*48000);
        QFile file(arguments[2]);
        if(!file.open(QIODevice::WriteOnly))return 2;
        const quint32 bytes=quint32(pcm.size()*sizeof(qint16));
        QDataStream wav(&file);wav.setByteOrder(QDataStream::LittleEndian);
        wav.writeRawData("RIFF",4);wav<<quint32(36+bytes);wav.writeRawData("WAVEfmt ",8);
        wav<<quint32(16)<<quint16(1)<<quint16(1)<<quint32(48000)<<quint32(96000)<<quint16(2)<<quint16(16);
        wav.writeRawData("data",4);wav<<bytes;
        wav.writeRawData(reinterpret_cast<const char*>(pcm.data()),bytes);
        return wav.status()==QDataStream::Ok && file.flush()?0:2;
    }
    if((arguments.size()==4 || arguments.size()==5) && arguments[1]=="--measure-output")return measureProcessOutput(arguments[2].toULong(),arguments[3],arguments.value(4));
    if(arguments.size()==3 && arguments[1]=="--probe-fonts")return NativeDesktopTests::fontSamples(arguments[2])?0:1;
    if(arguments.size()==3 && arguments[1]=="--capture-target"){
        QWidget pattern;
        pattern.setWindowTitle(arguments[2]);
        pattern.resize(320,200);
        pattern.setAutoFillBackground(true);
        QPalette colors;
        colors.setColor(QPalette::Window,QColor("#1cd844"));
        pattern.setPalette(colors);
        pattern.show();
        if(!QTest::qWaitForWindowExposed(&pattern,4000))return 2;
        pattern.repaint();
        QTimer::singleShot(100,&pattern,[]{std::puts("painted");std::fflush(stdout);});
        return application.exec();
    }
    NativeDesktopTests suite;
    return QTest::qExec(&suite,argc,argv);
}
#include "native_desktop_tests.moc"
