#pragma once

#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSize>
#include <cstdint>
#include <functional>
#include <utility>

// Used on the main thread. Capture completions return there asynchronously.
class MacThumbnailQueue final : public QObject {
public:
    struct Source {
        quintptr window;
        uint32_t displayId;
        QSize pixels;
    };
    using Completion = std::function<void(QImage)>;
    using Capture = std::function<void(Source, Completion)>;

    explicit MacThumbnailQueue(Capture capture, QObject* parent = nullptr)
        : QObject(parent), capture_(std::move(capture)) {}

    void submit(Source source, QObject* context, Completion completion) {
        if (!context || !completion) return;
        const quint64 id = ++nextId_;
        const auto connection = connect(context, &QObject::destroyed, this, [this, id] {
            cancelMatching([id](const Request& request) { return request.id == id; });
        });
        pending_.append(Request{id, source, context, std::move(completion), connection});
        pump();
    }

    void cancel(QObject* context) {
        if (context) {
            cancelMatching([context](const Request& request) { return request.context == context; });
        }
    }

private:
    struct Request {
        quint64 id;
        Source source;
        QPointer<QObject> context;
        Completion completion;
        QMetaObject::Connection destroyed;
    };

    template<class Predicate>
    void cancelMatching(Predicate matches) {
        pending_.removeIf([&](const Request& request) {
            if (!matches(request)) return false;
            disconnect(request.destroyed);
            return true;
        });
        for (auto& request : active_) {
            if (!matches(request)) continue;
            disconnect(request.destroyed);
            request.context.clear();
            request.completion = {};
        }
    }

    void pump() {
        while (active_.size() < 2 && !pending_.isEmpty()) {
            Request request = pending_.takeFirst();
            const auto id = request.id;
            const auto source = request.source;
            active_.append(std::move(request));
            capture_(source, [guard = QPointer(this), id](QImage image) {
                if (guard) guard->finish(id, std::move(image));
            });
        }
    }

    void finish(quint64 id, QImage image) {
        for (qsizetype i = 0; i < active_.size(); ++i) {
            if (active_[i].id != id) continue;
            auto request = active_.takeAt(i);
            disconnect(request.destroyed);
            const QPointer guard(this);
            if (request.context && request.completion) request.completion(std::move(image));
            if (guard) pump();
            return;
        }
    }

    Capture capture_;
    QList<Request> pending_;
    QList<Request> active_;
    quint64 nextId_ = 0;
};
