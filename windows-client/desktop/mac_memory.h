#pragma once
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#ifdef Q_OS_MACOS
#include <malloc/malloc.h>
#endif

namespace MacMemory {
struct ReclamationState {
    QPointer<QTimer> timer;
    quint64 operations=0,lastNs=0,peakNs=0,returnedBytes=0;
};
inline ReclamationState& state(){static ReclamationState value;return value;}

// Reclaim allocator pages only after media owners/deferred deletes have finished.
// This does not release live objects or establish that a leak was fixed. Keep
// uninstrumented ownership/control probes separate via the explicit QA switch.
inline void scheduleRelease(){
#ifdef Q_OS_MACOS
    if(!qApp || QCoreApplication::closingDown() ||
       qEnvironmentVariableIntValue("NIMBO_QA_DISABLE_HEAP_RELEASE")==1)return;
    auto& value=state();
    if(!value.timer){
        value.timer=new QTimer(qApp);value.timer->setSingleShot(true);
        value.timer->setInterval(2500);
        QObject::connect(value.timer,&QTimer::timeout,qApp,[]{
            QElapsedTimer clock;clock.start();
            // nullptr includes the scalable helper zone behind the Nano zone.
            // Passing malloc_default_zone() alone does not reclaim those pages.
            const auto released=malloc_zone_pressure_relief(nullptr,0);
            auto& current=state();++current.operations;
            current.lastNs=clock.nsecsElapsed();
            current.peakNs=qMax(current.peakNs,current.lastNs);
            current.returnedBytes=released;
        });
    }
    value.timer->start(); // Coalesce a burst of closes into one bounded operation.
#endif
}
}
