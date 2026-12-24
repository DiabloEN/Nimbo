#pragma once

#include "message_text.h"
#include "interface_text.h"
#include <QTextBrowser>
#include <QTextDocument>
#include <QTextBlock>
#include <QAbstractItemView>
#include <QApplication>
#include <QMouseEvent>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QToolTip>
#include <QMenu>
#include <QClipboard>
#include <QMimeData>
#include <QtMath>
#include <memory>

// Shared selectable body. A standalone link above a preview has a width-aware
// caption, while its actual destination and copy remain the original URL.
class MessageBody final : public QTextBrowser {
public:
    explicit MessageBody(const QString& text,QWidget* parent=nullptr):QTextBrowser(parent){
        setObjectName("messageBody");setAccessibleName(text);
        setReadOnly(true);setUndoRedoEnabled(false);setOpenLinks(false);setOpenExternalLinks(false);
        setTextInteractionFlags(Qt::TextBrowserInteraction);setTabChangesFocus(true);
        setFrameShape(QFrame::NoFrame);setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);setViewportMargins(0,0,10,0);
        viewport()->setAutoFillBackground(false);
        setStyleSheet("QTextBrowser#messageBody{background:transparent;border:0;padding:0;color:#c8c8c8;font-size:13px}");
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        document()->setDocumentMargin(0);
        setLineWrapMode(QTextEdit::WidgetWidth);setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        viewport()->setMouseTracking(true);
    }

    void setStandaloneLink(const QString& source,const QUrl& url,const QString& format) {
        standaloneSource=source;standaloneUrl=url;standaloneFormat=format;displayedLink=source;
        auto* action=new QAction(UiText::CopyLink(),this);action->setObjectName("copyMessageLink");
        connect(action,&QAction::triggered,this,[this]{QApplication::clipboard()->setText(standaloneSource);});
        copyLinkAction=action;
    }

    void fitWidth(int width) {
        ensurePolished();
        const auto* doc=document();const int textWidth=qMax(1,width-10);
        if(measuredWidth==textWidth&&measuredRevision==doc->revision()&&measuredFont==font())return;
        if(!standaloneSource.isEmpty())fitStandaloneLink(textWidth);
        // QTextEdit owns the live document width and can reset it during a
        // scrollbar/layout update. Measure a different width in a temporary
        // document instead of changing the live viewport during size negotiation.
        auto measure=[this](const QTextDocument& layout){
            measuredHeight=qCeil(layout.size().height());
            singleLineEnd=-1;
            const auto* block=layout.firstBlock().layout();
            if(layout.blockCount()==1 && block->lineCount()==1)
                singleLineEnd=qCeil(block->lineAt(0).naturalTextRect().right());
        };
        if(qFuzzyCompare(doc->textWidth(),qreal(textWidth))&&doc->defaultFont()==font())measure(*doc);
        else{
            std::unique_ptr<QTextDocument> layout(doc->clone());
            layout->setDefaultFont(font());layout->setDefaultTextOption(doc->defaultTextOption());
            layout->setDocumentMargin(0);layout->setTextWidth(textWidth);
            measure(*layout);
        }
        measuredWidth=textWidth;measuredRevision=doc->revision();measuredFont=font();
        setFixedHeight(qMax(1,measuredHeight));
    }
    QSize sizeHint() const override {return QSize(0,qMax(1,measuredHeight));}
    QSize minimumSizeHint() const override {return sizeHint();}
    int inlineEnd() const {return singleLineEnd;}

protected:
    void wheelEvent(QWheelEvent* event) override {
        // The body never scrolls independently. Route a wheel over its text to
        // the chat viewport, preserving trackpad deltas and scroll phases.
        for(auto* parent=parentWidget();parent;parent=parent->parentWidget()){
            auto* list=qobject_cast<QAbstractItemView*>(parent);if(!list)continue;
            const auto point=list->viewport()->mapFromGlobal(event->globalPosition());
            QWheelEvent forwarded(point,event->globalPosition(),event->pixelDelta(),event->angleDelta(),event->buttons(),
                                  event->modifiers(),event->phase(),event->inverted(),event->source(),event->pointingDevice());
            QApplication::sendEvent(list->viewport(),&forwarded);event->accept();return;
        }
        event->ignore();
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        QTextBrowser::mouseMoveEvent(event);
        const auto point=event->position().toPoint();
        const QUrl url(anchorAt(point));
        hoverLink=url.isEmpty()?QTextCursor():linkRange(url,cursorForPosition(point).position());
        updateLinkAppearance();
    }
    bool viewportEvent(QEvent* event) override {
        if(event->type()==QEvent::Leave){hoverLink=QTextCursor();updateLinkAppearance();if(keyboardLink.isNull())hideLinkTip();}
        if(event->type()==QEvent::ToolTip&&!toolTip().isEmpty()){
            const auto* help=static_cast<QHelpEvent*>(event);
            if(!anchorAt(help->pos()).isEmpty()){
                QToolTip::showText(help->globalPos(),toolTip(),viewport());event->accept();return true;
            }
            hideLinkTip();event->accept();return true;
        }
        return QTextBrowser::viewportEvent(event);
    }
    void mousePressEvent(QMouseEvent* event) override {
        keyboardLink=QTextCursor();hideLinkTip();updateLinkAppearance();QTextBrowser::mousePressEvent(event);
    }
    bool focusNextPrevChild(bool next) override {
        const auto links=linkRanges();
        int index=keyboardLink.isNull()?(next?-1:links.size()):links.indexOf(keyboardLink);
        index+=next?1:-1;
        if(index>=0&&index<links.size()){
            keyboardLink=links[index];hoverLink=QTextCursor();updateLinkAppearance();showKeyboardTip();return true;
        }
        keyboardLink=QTextCursor();hideLinkTip();updateLinkAppearance();return QTextEdit::focusNextPrevChild(next);
    }
    void focusInEvent(QFocusEvent* event) override {
        QTextEdit::focusInEvent(event);
        if(event->reason()==Qt::TabFocusReason||event->reason()==Qt::BacktabFocusReason){
            const auto links=linkRanges();
            if(!links.isEmpty())keyboardLink=event->reason()==Qt::TabFocusReason?links.first():links.last();
            hoverLink=QTextCursor();updateLinkAppearance();showKeyboardTip();
        }
    }
    void focusOutEvent(QFocusEvent* event) override {
        keyboardLink=QTextCursor();hideLinkTip();updateLinkAppearance();QTextBrowser::focusOutEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override {
        if(!keyboardLink.isNull()&&(event->key()==Qt::Key_Return||event->key()==Qt::Key_Enter)&&!event->modifiers()){
            QTextCursor start(keyboardLink);start.setPosition(start.selectionStart()+1);
            emit anchorClicked(QUrl(start.charFormat().anchorHref()));event->accept();return;
        }
        QTextBrowser::keyPressEvent(event);
    }
    void contextMenuEvent(QContextMenuEvent* event) override {
        const bool focused=event->reason()==QContextMenuEvent::Keyboard&&!keyboardLink.isNull();
        if(copyLinkAction&&(focused||QUrl(anchorAt(event->pos()))==standaloneUrl)){
            hideLinkTip();std::unique_ptr<QMenu> menu(createStandardContextMenu());
            const auto actions=menu->actions();menu->insertAction(actions.isEmpty()?nullptr:actions.first(),copyLinkAction);
            menu->exec(event->globalPos());event->accept();return;
        }
        QTextBrowser::contextMenuEvent(event);
    }
    QMimeData* createMimeDataFromSelection() const override {
        const auto cursor=textCursor();
        if(displayedLink!=standaloneSource&&cursor.hasSelection()&&cursor.selectionEnd()==document()->characterCount()-1){
            auto* data=new QMimeData;data->setText(standaloneSource.mid(cursor.selectionStart()));return data;
        }
        return QTextBrowser::createMimeDataFromSelection();
    }
private:
    int singleLineEnd=-1;
    void fitStandaloneLink(int width) {
        QFont measureFont=font();
        // The widest style in the message gives a safe bound for a formatted URL.
        if(standaloneFormat.contains('1')||standaloneFormat.contains('3'))measureFont.setBold(true);
        if(standaloneFormat.contains('2')||standaloneFormat.contains('3'))measureFont.setItalic(true);
        const QFontMetricsF metrics(measureFont);const qreal available=qMax(1,qMin(600,width)-2);
        QString caption=standaloneSource;
        if(metrics.horizontalAdvance(caption)>available){
            const auto query=caption.indexOf(QRegularExpression("[?#]"));
            if(query>=0)caption=caption.left(query+1)+QChar(0x2026);
            if(metrics.horizontalAdvance(caption)>available)caption=metrics.elidedText(caption,Qt::ElideRight,available);
        }
        if(caption==displayedLink)return;
        const auto old=textCursor();const int oldEnd=document()->characterCount()-1;
        const bool focused=!keyboardLink.isNull();
        hideLinkTip();hoverLink=QTextCursor();keyboardLink=QTextCursor();setExtraSelections({});displayedLink=caption;
        setHtml("<p style='white-space:pre-wrap;line-height:20.8px;margin:0'>"+MessageText::linkHtml(standaloneUrl,caption,standaloneFormat)+"</p>");
        setToolTip(caption==standaloneSource?QString():standaloneSource);
        const int end=document()->characterCount()-1;
        auto cursor=textCursor();
        cursor.setPosition(old.anchor()==oldEnd?end:qMin(old.anchor(),end));
        cursor.setPosition(old.position()==oldEnd?end:qMin(old.position(),end),QTextCursor::KeepAnchor);setTextCursor(cursor);
        if(focused){const auto links=linkRanges();if(!links.isEmpty())keyboardLink=links.first();updateLinkAppearance();}
    }
    void showKeyboardTip() {
        if(keyboardLink.isNull()||toolTip().isEmpty())return;
        auto start=keyboardLink;start.setPosition(start.selectionStart());
        QToolTip::showText(viewport()->mapToGlobal(cursorRect(start).bottomLeft()),toolTip(),viewport());
    }
    void hideLinkTip() {
        if(!toolTip().isEmpty()&&QToolTip::text()==toolTip())QToolTip::hideText();
    }
    QList<QTextCursor> linkRanges() const {
        QList<QTextCursor> links;QString previous;
        for(auto block=document()->begin();block.isValid();block=block.next()){
            for(auto it=block.begin();!it.atEnd();++it){
                const auto fragment=it.fragment();
                if(!fragment.isValid())continue;
                const int left=fragment.position(),right=left+fragment.length();
                const auto href=fragment.charFormat().anchorHref();
                if(!href.isEmpty()){
                    if(href==previous&&!links.isEmpty()&&links.last().selectionEnd()==left)links.last().setPosition(right,QTextCursor::KeepAnchor);
                    else{QTextCursor link(document());link.setPosition(left);link.setPosition(right,QTextCursor::KeepAnchor);links.append(link);}
                }
                previous=href;
            }
        }
        return links;
    }
    QTextCursor linkRange(const QUrl& url,int position) const {
        for(const auto& link:linkRanges()){
            if(position<link.selectionStart()||position>link.selectionEnd())continue;
            auto start=link;start.setPosition(start.selectionStart()+1);
            if(QUrl(start.charFormat().anchorHref())==url)return link;
        }
        return {};
    }
    void updateLinkAppearance(){
        const auto cursor=hoverLink.isNull()?keyboardLink:hoverLink;
        QList<QTextEdit::ExtraSelection> selections;
        if(!cursor.isNull()&&cursor.hasSelection()){
            QTextEdit::ExtraSelection active;active.cursor=cursor;active.format.setForeground(QColor(MessageText::activeLinkColor));
            selections.append(active);
        }
        setExtraSelections(selections);
    }
    QTextCursor hoverLink,keyboardLink;
    QString standaloneSource,standaloneFormat,displayedLink;
    QUrl standaloneUrl;
    QAction* copyLinkAction=nullptr;
    mutable int measuredWidth=0,measuredRevision=-1,measuredHeight=0;
    mutable QFont measuredFont;
};
