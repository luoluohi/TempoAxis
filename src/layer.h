#pragma once
#include "timebase.h"
#include <QPainter>
#include <QPixmap>
#include <QRegion>

namespace tempoaxis {
// Values are in Resolve's logical viewport pixels, including fractional zoom.
struct Projection {
    double left=0, width=0, offset=0, scale=0, playhead=-1;
    qint64 frame=-1;
    bool valid() const {return width>1 && scale>0 && std::isfinite(scale);}
    double x(double frameNumber) const {return left+frameNumber*scale-offset;}
    double frameAt(double pixel) const {return (pixel+offset-left)/scale;}
};

struct LabelHit { QRect rect; qint64 frame; };
struct Reading {
    int bar=-1,beat=0;
    bool operator!=(Reading rhs)const{return bar!=rhs.bar||beat!=rhs.beat;}
    static Reading at(const Grid &g,qint64 frame) {
        const int i=g.currentIndex(frame);
        return {i,g.currentBeat(i,frame)};
    }
};
struct RulerDamage {
    QRect oldHead,newHead;
    bool all=false;
    bool empty()const {return !all && oldHead.isEmpty() && newHead.isEmpty();}
    QRegion region(const QRect &r)const;
};
// One backing image for the scale, one optional extra viewport either side
// while panning. No bitmaps proportional to project length or zoom.
class RulerLayer {
public:
    void invalidate();
    static void draw(QPainter &,const QRect &,const Projection &,const Grid &,double unit,
                     QVector<LabelHit> *labels=nullptr);
    static RulerDamage damage(const QRect &,const Projection &old,const Projection &next);
    bool prepare(const QRect &,const Projection &,const Grid &,double unit,double dpr,const QFont &font);
    void paint(QPainter &,const QRect &,const Projection &,const Grid &,double unit,const QRect &exposed={});
    qint64 labelAt(const Projection &,QPoint point)const;
    quint64 builds() const {return redraws;}
private:
    QVector<LabelHit> labels;
    QPixmap sheet;
    Projection base;
    QSize size;
    double scaleFactor=0,ratio=0;
    quint64 redraws=0;
    int pan=0;
};
} // namespace tempoaxis
