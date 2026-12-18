#include "layer.h"
#include <algorithm>
#include <cmath>

namespace tempoaxis {
namespace {
void renderHead(QPainter &p,const QRect &r,const Projection &m,int left,int right)
{
    if(m.playhead>=left-0.5 && m.playhead<=right){
        const int x=qRound(m.playhead);
        p.fillRect(x-1,0,3,r.height(),QColor(17,17,19));
        p.fillRect(x,0,1,r.height(),QColor(225,71,54));
    }
}
}
void RulerLayer::draw(QPainter &p,const QRect &r,const Projection &m,const Grid &g,double u,
                 QVector<LabelHit> *hits)
{
    if(hits)hits->clear();
    p.fillRect(r,QColor(39,39,45));
    p.setRenderHint(QPainter::TextAntialiasing);
    const int left=qBound(0,qRound(m.left),r.width());
    const int right=qMin(r.width(),left+qRound(m.width));
    p.fillRect(QRect(0,0,left,r.height()),QColor(33,33,38));
    p.fillRect(left-1,0,1,r.height(),QColor(16,16,17));
    p.fillRect(0,r.height()-1,r.width(),1,QColor(19,19,21));
    if(!m.valid() || !g.score || !g.fps || g.score->bars.isEmpty())return;
    auto &bars=g.score->bars;
    // The left column is occupied by the single live BarEdit child widget.
    auto face=p.font();
    if (right<r.width()) p.fillRect(right,0,r.width()-right,r.height(),QColor(33,33,38));
    p.save();p.setClipRect(left,0,right-left,r.height()-1);
    face.setWeight(QFont::Normal);face.setPixelSize(qRound(11*u));p.setFont(face);
    const int baseline=qRound(22*u);
    const auto metrics=p.fontMetrics();
    const double start=g.secondsAt(m.frameAt(left-90*u));
    auto it=std::upper_bound(bars.cbegin(),bars.cend(),start,[](double t,const Bar &b){return t<b.seconds;});
    int i=qMax(0,int(it-bars.cbegin())-1);
    const auto px=[&](double t){return m.x(g.frameAt(t));};
    double nextLabel=left-95*u, lastBar=left-20*u;
    auto tick=[&](double xp,double length,const QColor &color) {
        if (xp>=left-1 && xp<=right+1)
            p.fillRect(qRound(xp),0,1,qRound(length*u),color);
    };
    auto label=[&](double xp,const QString &text,bool major,double time) {
        if(xp<nextLabel || xp<left-80*u || xp>right)return;
        p.setPen(major?QColor(177,177,180):QColor(151,151,155));
        const int x=qRound(xp+5*u),w=metrics.horizontalAdvance(text);
        p.drawText(x,baseline,text);
        if(hits)hits->push_back({QRect(x-2,baseline-metrics.ascent()-1,
            w+4,metrics.height()+2),g.nearest(time)});
        nextLabel=xp+w+13*u;
    };
    // Work only on visible measures. Density changes at musically meaningful
    // powers of two. No division by a global BPM across a tempo boundary.
    for (;i<bars.size();++i) {
        const auto &bar=bars[i];
        const double x0=px(bar.seconds);
        if(x0>right+1)break;
        const double length=px(bar.endSeconds)-x0;
        if(length<.001)continue;
        int stride=1;
        while(stride<65536 && length*stride<46*u)stride*=2;
        const bool main=(i%stride)==0;
        if(main || x0-lastBar>=3*u) {
            tick(x0,main?14:8,main?QColor(94,94,99):QColor(69,70,76));
            lastBar=x0;
        }
        if(main)label(x0,QString::number(bar.number),true,bar.seconds);
        if (length<10*u)continue;
        for(int j=0;j<bar.beats.size();++j){
            const auto &b=bar.beats[j];
            const double x=px(b.seconds);
            const double x2=px(j+1<bar.beats.size()?bar.beats[j+1].seconds:bar.endSeconds);
            const double w=x2-x;
            if(x>right || x2<left || w<3.5*u)continue;
            if(j>0){
                tick(x,w>=54*u?12:9,QColor(78,79,84));
                if(w>=66*u)label(x,QString::number(bar.number)+"."+QString::number(b.beat),false,b.seconds);
            }
            int div=1;
            while(div<128 && w/div>23*u)div*=2;
            for(int k=1;k<div;++k)tick(x+k*w/div,k*2==div?9:(k%2?5:7),QColor(61,62,68));
        }
    }
    tick(px(g.score->duration),14,QColor(94,94,99));
    p.restore();
    renderHead(p,r,m,left,right);
}

namespace {
int headX(const Projection &m,int w){
    const int left=qBound(0,qRound(m.left),w);
    if(!m.valid()||m.playhead<left-0.5||m.playhead>qMin(w,left+qRound(m.width)))return -8;
    return qRound(m.playhead);
}
bool sameLayout(const Projection &a,const Projection &b){
    return a.left==b.left && a.width==b.width && a.scale==b.scale;
}
}
QRegion RulerDamage::region(const QRect &r)const
{
    if(all)return r;
    if(newHead.isEmpty())return oldHead.intersected(r);
    return QRegion(oldHead).united(newHead).intersected(r);
}
RulerDamage RulerLayer::damage(const QRect &r,const Projection &old,const Projection &next)
{
    RulerDamage d;
    if(!sameLayout(old,next)){d.all=true;return d;}
    if(old.offset!=next.offset){
        // The clock is a child in a fixed column. A horizontal pan only
        // changes the strip to its right, including the old head's border.
        const int x=qBound(0,qRound(next.left)-1,r.width());
        d.oldHead=QRect(x,0,r.width()-x,r.height());
        return d;
    }
    const int last=headX(old,r.width()),now=headX(next,r.width());
    if(last!=now) {
        if(last>=0)d.oldHead=QRect(last-1,0,3,r.height());
        if(now>=0)d.newHead=QRect(now-1,0,3,r.height());
        // Two small disjoint clips defeat the raster paint engine's fast
        // rectangular path. For adjacent frames restore one narrow span.
        if(now>=0 && last>=0 && std::abs(now-last)<=48) {
            d.oldHead=d.oldHead.united(d.newHead);d.newHead={};
        }
    }
    return d;
}
void RulerLayer::invalidate(){
    sheet=QPixmap();labels.clear();size={};pan=0;
}
bool RulerLayer::prepare(const QRect &r,const Projection &m,const Grid &g,double unit,double dpr,const QFont &font)
{
    const auto left=qBound(0,qRound(m.left),r.width());
    const int right=qMin(r.width(),left+qRound(m.width));
    if(!m.valid() || !g.score || g.score->bars.isEmpty() || g.fps<=0 || left>=right) {
        invalidate();return false;
    }
    const bool same=scaleFactor==unit && size==r.size() && dpr==ratio &&
                    !sheet.isNull() && sameLayout(base,m);
    // The source rectangle is indexed in physical pixels. Re-render on a
    // subpixel pan instead of resampling scale text through a fractional blit.
    const double delta=m.offset-base.offset;
    if(!same || delta<0 || delta>pan*2 || std::abs(delta-std::round(delta))>0.00001 ||
       std::abs(delta*dpr-std::round(delta*dpr))>0.00001){
        pan=same?qMin(right-left,qMax(0,(int(30000/dpr)-r.width())/2)):0;
        base=m;base.playhead=-1;base.offset-=pan;base.width+=2*pan;
        size=r.size();scaleFactor=unit;ratio=dpr;
        const int canvas=r.width()+2*pan;
        const QSize raw(int(std::ceil(canvas*dpr)),int(std::ceil(r.height()*dpr)));
        if(sheet.size()!=raw || sheet.devicePixelRatioF()!=ratio) {
            sheet=QPixmap(raw);sheet.setDevicePixelRatio(ratio);
        }
        if(sheet.isNull()) {invalidate();return false;}
        QPainter q(&sheet);q.setFont(font);
        draw(q,QRect(0,0,canvas,r.height()),base,g,unit,&labels);
        base.width=m.width;
        ++redraws;
    }
    return true;
}
void RulerLayer::paint(QPainter &p,const QRect &r,const Projection &m,const Grid &g,double unit,const QRect &exposed)
{
    const double dpr=p.device()->devicePixelRatioF();
    if(!prepare(r,m,g,unit,dpr,p.font())){draw(p,r,m,g,unit,nullptr);return;}
    const int left=qBound(0,qRound(m.left),r.width());
    const int right=qMin(r.width(),left+qRound(m.width));
    const double delta=m.offset-base.offset;
    // QWidget's backing store already clips this blit to the damaged strips.
    if(dpr==1. && exposed.width()>0 && exposed.width()<=128 && exposed.left()>=left &&
       exposed.right()<right){
        p.drawPixmap(exposed.x(),exposed.y(),sheet,exposed.x()+qRound(delta),
                     exposed.y(),exposed.width(),exposed.height());
    }
    else if(!pan)p.drawPixmap(0,0,sheet);
    else {
        if(dpr==1.){
            p.drawPixmap(0,0,sheet,0,0,left,r.height());
            p.drawPixmap(left,0,sheet,left+qRound(delta),0,right-left,r.height());
        } else {
            p.drawPixmap(QRectF(0,0,left,r.height()),sheet,QRectF(0,0,left*dpr,r.height()*dpr));
            p.drawPixmap(QRectF(left,0,right-left,r.height()),sheet,
                         QRectF((left+delta)*dpr,0,(right-left)*dpr,r.height()*dpr));
        }
        if(right<r.width())p.fillRect(right,0,r.width()-right,r.height(),QColor(33,33,38));
    }
    renderHead(p,r,m,left,right);
}
qint64 RulerLayer::labelAt(const Projection &m,QPoint point)const
{
    const double delta=m.offset-base.offset;
    if(sheet.isNull() || !sameLayout(base,m) || delta<0 || delta>2*pan)return -1;
    point.rx()+=qRound(delta);
    const auto it=std::lower_bound(labels.cbegin(),labels.cend(),point.x(),
        [](const LabelHit &h,int x){return h.rect.right()<x;});
    return it!=labels.cend() && it->rect.contains(point)?it->frame:-1;
}
} // namespace tempoaxis
