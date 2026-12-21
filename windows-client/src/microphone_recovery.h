#pragma once

#include <QByteArray>
#include <utility>

// The endpoint is the device actually opened in this call, even when the
// stored preference was System Default. No retry resolves the default again.
class MicrophoneRecovery final {
public:
    void opened(QByteArray endpoint){endpoint_=std::move(endpoint);pending_=false;}
    void lost(bool enabled){pending_=enabled && !endpoint_.isEmpty();}
    void cancel(){pending_=false;}
    void reset(){endpoint_.clear();cancel();}
    const QByteArray& endpoint() const{return endpoint_;}
    bool pending() const{return pending_;}

    template<class Reopen>
    bool retry(Reopen reopen){
        if(!pending_)return false;
        const auto endpoint=endpoint_;
        if(!reopen(endpoint))return false;
        pending_=false;
        return true;
    }
private:
    QByteArray endpoint_;
    bool pending_=false;
};
