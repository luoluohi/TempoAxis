#include "metrics.h"
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QTimer>
#include <QVector>

namespace tempoaxis::metrics {
bool active=false;
namespace {
struct Point {qint64 us;const char *kind;qint64 a,b;};
struct Samples {
    explicit Samples(const QString &path):file(path){}
    QElapsedTimer clock;
    QPointer<QTimer> timer;
    QVector<Point> rows;
    QFile file;
};
Samples *sample=nullptr;
constexpr int capacity=65536;
void flush(){
    if(!sample || sample->rows.isEmpty())return;
    QByteArray bytes;
    bytes.reserve(sample->rows.size()*34);
    for(auto &r:sample->rows){
        bytes+=QByteArray::number(r.us)+','+r.kind+','+
               QByteArray::number(r.a)+','+QByteArray::number(r.b)+'\n';
    }
    sample->rows.clear();sample->file.write(bytes);sample->file.flush();
}
}
void begin(const QString &runtime,QObject *owner){
    if(active || !QFileInfo::exists(runtime+"/TempoAxis.profile"))return;
    sample=new Samples(runtime+"/TempoAxis-profile.csv");
    if(!sample->file.open(QIODevice::WriteOnly|QIODevice::Truncate)){
        delete sample;sample=nullptr;return;
    }
    sample->file.write("us,event,value,extra\n");
    sample->rows.reserve(capacity);
    sample->clock.start();
    sample->timer=new QTimer(owner);
    QObject::connect(sample->timer,&QTimer::timeout,owner,[]{
        // Flush after activity, never for each frame. Keep diagnostics bounded.
        if(!sample || sample->rows.isEmpty())return;
        if(sample->clock.elapsed()>600000){end();return;}
        if(sample->rows.size()>=capacity*3/4 ||
           sample->clock.nsecsElapsed()/1000-sample->rows.constLast().us>300000 ||
           sample->clock.nsecsElapsed()/1000-sample->rows.constFirst().us>10000000)flush();
    });
    sample->timer->start(900);
    active=true;push("begin");
}
void push(const char *kind,qint64 value,qint64 extra){
    if(sample && sample->rows.size()<capacity)
        sample->rows.push_back({sample->clock.nsecsElapsed()/1000,kind,value,extra});
}
void end(){
    if(!sample)return;
    active=false;
    if(sample->timer){sample->timer->stop();sample->timer->deleteLater();}
    push("end");flush();
    delete sample;sample=nullptr;
}
} // namespace tempoaxis::metrics
