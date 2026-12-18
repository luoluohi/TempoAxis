#pragma once
#include <QElapsedTimer>
#include <QString>

class QObject;
namespace tempoaxis::metrics {
// Opt-in diagnostics only. A fixed-capacity buffer receives numeric values on
// the GUI thread. No file, formatting, strings or timer when profiling is off.
extern bool active;
void begin(const QString &runtime,QObject *owner);
void end();
void push(const char *kind,qint64 value=0,qint64 extra=0);
inline void mark(const char *kind,qint64 value=0,qint64 extra=0){
    if(active)push(kind,value,extra);
}
class Scope {
public:
    explicit Scope(const char *label):kind(active?label:nullptr) {if(kind)time.start();}
    ~Scope(){if(kind && active)push(kind,time.nsecsElapsed());}
    Scope(const Scope &)=delete;
    Scope &operator=(const Scope &)=delete;
private:
    QElapsedTimer time;
    const char *kind;
};
} // namespace tempoaxis::metrics
