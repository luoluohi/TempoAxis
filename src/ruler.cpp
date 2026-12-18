#include "ruler.h"
#include "widgets.h"
#include "metrics.h"
#include <QApplication>
#include <QBoxLayout>
#include <QGraphicsProxyWidget>
#include <QGraphicsSimpleTextItem>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QPaintEvent>
#include <QHideEvent>
#include <QWheelEvent>
#include <algorithm>

namespace tempoaxis {
namespace {
constexpr int nativeHead=QGraphicsItem::UserType+1;
constexpr int nativeTimeRuler=QGraphicsItem::UserType+2;
constexpr double minWidth=1e-8;
bool usable(double value) {return value>minWidth && value<100000 && std::isfinite(value);}
bool isTrack(QGraphicsView *v) {
    return v && v->scene() && v->inherits("UiTiTracksView");
}
}
Ruler::Ruler(QGraphicsView *v) : QWidget(v->parentWidget()),sequence(v)
{
    setObjectName("TempoAxisRuler");
    setAccessibleName(QStringLiteral("小节时间尺"));
    setAccessibleDescription(QStringLiteral("单击或拖动定位。点击小节号跳到首拍，按住 Shift 可取消吸附。"));
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    setMouseTracking(true);
    unit=qBound(0.85,v->font().pixelSize()/13.,2.5);
    setFixedHeight(qRound(30*unit));
    barEdit=new BarEdit(this);
    barEdit->place(0,height(),unit);
    v->window()->installEventFilter(this);
    v->installEventFilter(this);
    v->viewport()->installEventFilter(this);
    auto *zoom=v->window()->findChild<QWidget *>("m_EditToolbarTop");
    if(zoom && zoom->metaObject()->indexOfSignal("ScaleChanged(double,bool)")>=0)
        connect(zoom,SIGNAL(ScaleChanged(double,bool)),this,SLOT(nativeScale(double,bool)));
    player=v->window()->findChild<QWidget *>("widgetEditTimelinePlayer");
    if(player && player->metaObject()->indexOfSignal("CurrentTimeCodeChanged(QString)")>=0)
        connect(player,SIGNAL(CurrentTimeCodeChanged(QString)),this,SLOT(nativeTime(QString)));
    bindTracks();
}

bool Ruler::bindTracks()
{
    finishScrub(true);nativeScrub=false;
    for(const auto &c:hooks)disconnect(c);
    hooks.clear(); tracks.clear(); track=nullptr;anchor=nullptr;nativePixels=0;
    observedEnd=0;scaleAnnounced=false;
    if(!sequence || !sequence->scene())return false;
    scene=sequence->scene();
    nativeHeader=false;
    if(scene->metaObject()->indexOfSignal("ScrubStarted()")>=0 &&
       scene->metaObject()->indexOfSignal("ScrubEnded(int)")>=0) {
        hooks.push_back(connect(scene,SIGNAL(ScrubStarted()),this,SLOT(nativeStart())));
        hooks.push_back(connect(scene,SIGNAL(ScrubEnded(int)),this,SLOT(nativeEnd())));
    }
    for(auto *item:scene->items()) {
        if(item->type()==nativeTimeRuler) {
            const auto h=item->sceneBoundingRect().height();
            if(h>=32 && h<=115){unit=h/41.;nativeHeader=true;}
        }
        const auto proxy=qgraphicsitem_cast<QGraphicsProxyWidget *>(item);
        auto *v=proxy?qobject_cast<QGraphicsView *>(proxy->widget()):nullptr;
        if(!isTrack(v)) continue;
        tracks.push_back(v);
        if(!track || v->objectName()=="AudioTracksView")track=v;
        hooks.push_back(connect(v->horizontalScrollBar(),&QScrollBar::valueChanged,this,[this](){
            pendingGeometry();
        }));
        hooks.push_back(connect(v->horizontalScrollBar(),&QScrollBar::rangeChanged,this,[this](){
            pendingGeometry();
        }));
        hooks.push_back(connect(v->scene(),&QGraphicsScene::sceneRectChanged,this,[this](){
            pendingGeometry();
            if(extentChanged)extentChanged();
        }));
    }
    setFixedHeight(qRound(30*unit));
    refreshAnchor();
    geometryDirty=true;
    if(track)update();
    return track;
}
void Ruler::refreshAnchor()
{
    // Non-QObject graphics items are never cached. Keep a guarded reference to
    // the right-most clip for initial scale and for host zoom shortcuts that
    // do not go through the toolbar (notably Zoom to Fit).
    anchor=nullptr;
    double end=0;
    for(auto &v:tracks) {
        if(!isTrack(v))continue;
        for(auto *i:v->scene()->items(Qt::AscendingOrder)) {
            auto *o=i->toGraphicsObject();
            if(!o || !o->inherits("UiTiClipContainer")) continue;
            const double right=i->sceneBoundingRect().right();
            if(right>end) {anchor=o;end=right;}
        }
    }
}
double Ruler::anchorEnd()const
{
    return anchor && anchor->scene()?anchor->sceneBoundingRect().right():0.;
}
bool Ruler::geometryChanged()const
{
    // Under "fit" Resolve keeps a padded scene. A wheel/shortcut zoom can
    // resize clips without changing *any* scrollbar, scene or toolbar signal.
    // Check just our guarded object. Never enumerate the track in this path.
    return geometryDirty || std::abs(anchorEnd()-observedEnd)>.00001;
}
void Ruler::configure(const Timeline &t,const Score *s,double ms)
{
    if(t.key!=timeline.key || t.frames!=timeline.frames){
        nativePixels=0;scaleAnnounced=false;
        refreshAnchor();
    }
    timeline=t;grid={s,t.rate.fps,ms};
    layer.invalidate();++gesture;settling=false;
    configured=false;geometryDirty=true;
    sync();update();
}
void Ruler::nativeScale(double pixels,bool)
{
    if(usable(pixels)){nativePixels=pixels;scaleAnnounced=true;}
    pendingGeometry();
}
bool Ruler::isMoving()const
{
    return isScrubbing() || (motion.isValid() && motion.elapsed()<1100);
}
void Ruler::nativeStart(){
    metrics::mark("scrub-start");
    if(scrubbing)acknowledged=true;
    else{++gesture;settling=false;}
    nativeScrub=true;motion.start();
}
void Ruler::nativeEnd(){metrics::mark("scrub-end");nativeScrub=false;motion.start();}
void Ruler::nativeTime(const QString &s)
{
    // Also catch signal-blocked transport changes within a single beat.
    if(barEdit->refreshTransport)barEdit->refreshTransport();
    if(!isVisible() || !grid.score || !timeline.valid() || !track || !scene)return;
    const qint64 f=timeline.relative(s);
    metrics::mark("time",f);
    if(f<0)return;
    timeline.currentCode=s;
    if(geometryChanged() || !position.valid()){pendingGeometry();return;}
    // During a native drag the sequence header is authoritative. The viewer
    // can report a decoded frame from the previous mouse position much later.
    if(scrubbing)return;
    if(settling) {
        if(f!=lastScrub)return;
        settling=false;++gesture;
    }
    if(f!=position.frame) {
        Projection p=position;
        p.frame=f;p.playhead=p.x(double(f));
        apply(p);
    }
    timeDelivered=true;
}
void Ruler::pendingGeometry()
{
    if(geometryDirty)return;
    geometryDirty=true;
    if(isVisible())update();
}
bool Ruler::eventFilter(QObject *target,QEvent *event){
    const auto type=event->type();
    if(type!=QEvent::UpdateRequest && type!=QEvent::Resize && type!=QEvent::Paint &&
       type!=QEvent::Show && type!=QEvent::Move)return false;
    if(!sequence || !grid.score)return false;
    if(!isVisible()) {
        if(type!=QEvent::UpdateRequest && type!=QEvent::Paint)geometryDirty=true;
        return false;
    }
    // The window's ordinary paint turns must not walk the scene. Only a host
    // scale/scroll/resize invalidates the projection. Resolve can coalesce all
    // the intermediate scrollbar signals before its next backing-store flush.
    if(type==QEvent::UpdateRequest) {
        if(geometryChanged())sync();
    } else if(type==QEvent::Paint && target==sequence->viewport()){
        if(geometryChanged() || !track || !scene || sequence->scene()!=scene)sync();
        else if(!timeDelivered) {
            // Resolve sometimes updates the sequence header before (or instead
            // of) notifying the player. Only use this path for header damage.
            const auto *paint=static_cast<QPaintEvent *>(event);
            if(paint->rect().top()<qRound(42*unit))sampleFrame();
        }
        timeDelivered=false;
    } else if(target==sequence && type!=QEvent::Paint)pendingGeometry();
    return false;
}
void Ruler::sampleFrame()
{
    if(!scene || !sequence || updating)return;
    metrics::Scope spent("header-ns");
    // No opaque QGraphicsItem pointer survives this event. Consult only the
    // small top-level scene. Its nested audio/video clip scenes stay untouched.
    Projection p=position;
    bool sawHead=false;
    for(auto *i:scene->items()) {
        const int kind=i->type();
        if(kind==nativeHead && i->isVisible()){
            p.playhead=sequence->viewportTransform().map(i->scenePos()).x()+
                       sequence->viewport()->x()+sequence->x()-x();
            sawHead=true;
        } else if(kind==QGraphicsSimpleTextItem::Type && i->isVisible() && i->scenePos().y()<42*unit) {
            const auto &tc=static_cast<QGraphicsSimpleTextItem *>(i)->text();
            const auto f=timeline.relative(tc);
            if(f>=0){p.frame=f;timeline.currentCode=tc;}
        }
    }
    if(!sawHead && p.frame>=0)p.playhead=p.x(double(p.frame));
    if(p.frame!=position.frame || p.playhead!=position.playhead)apply(p);
}
void Ruler::sync()
{
    if(updating || !sequence || !grid.score || !timeline.valid())return;
    metrics::Scope spent("sync-ns");
    if(!track || !scene || scene!=sequence->scene() || !track->graphicsProxyWidget()) {
        if(!rebindQueued){
            rebindQueued=true;
            // While Resolve builds a view its proxies may be absent for a
            // while. Never reschedule this work every paint or run a busy loop.
            QTimer::singleShot(250,this,[this](){
                rebindQueued=false;
                if(sequence && sequence->scene() && isVisible())bindTracks();
            });
        }
        return;
    }
    updating=true;
    const auto *proxy=track->graphicsProxyWidget();
    const auto matrix=sequence->viewportTransform();
    Projection p;
    p.left=matrix.map(proxy->scenePos()).x()+sequence->viewport()->x()+sequence->x()-x();
    p.width=proxy->sceneBoundingRect().width()*matrix.m11();
    p.offset=-track->viewportTransform().dx()*matrix.m11();
    p.frame=timeline.relative(timeline.currentCode);
    for(auto *i:scene->items(Qt::AscendingOrder)) {
        if(i->type()==nativeTimeRuler && i->isVisible() && i->sceneBoundingRect().width()>1)
            p.width=i->sceneBoundingRect().width()*matrix.m11();
        if(i->type()==nativeHead && i->isVisible())
            p.playhead=matrix.map(i->scenePos()).x()+sequence->viewport()->x()+sequence->x()-x();
        if(i->type()==QGraphicsSimpleTextItem::Type && i->isVisible() && i->scenePos().y()<42*unit) {
            const auto tc=static_cast<QGraphicsSimpleTextItem *>(i)->text();
            const auto f=timeline.relative(tc);
            if(f>=0)p.frame=f;
        }
    }
    // The same time-to-pixel conversion is already used for the clip's right
    // edge. No frame rounding here: at maximum zoom it matters within a frame.
    if((!anchor || !anchor->scene()) && (geometryDirty || observedEnd>0))refreshAnchor();
    const double end=anchorEnd();
    const bool resized=std::abs(end-observedEnd)>.00001;
    observedEnd=end;
    double measured=0;
    if(end>0 && timeline.frames>0)measured=end/double(timeline.frames);
    // The scroll range is clamped to one viewport in overview. In that
    // range prefer the true fractional clip extent. If a trim moves the clip
    // edge while the native head still agrees with the old scale, retain it
    // until Resolve publishes the new timeline duration.
    const auto extent=track->horizontalScrollBar()->maximum();
    const auto viewport=track->viewport()->width();
    const bool padded=extent<=viewport+1 && end<=viewport+1.;
    const auto matches=[&](double scale){
        return usable(scale) && std::abs(scale*timeline.frames-extent)<=1.01;
    };
    const auto atHead=[&](double scale){
        return usable(scale) && p.frame>0 && p.playhead>=0 &&
            std::abs(p.left+scale*matrix.m11()*p.frame-p.offset-p.playhead)<=1.01;
    };
    const bool stillAtOld=atHead(nativePixels) && !atHead(measured);
    if(padded && resized && !scaleAnnounced && stillAtOld && !recheckQueued){
        // Some zoom commands resize the clips one event before updating the
        // red playhead. Recheck once after the layout has settled. A trim can
        // have the same first event, so don't rescale a stationary timeline.
        recheckQueued=true;
        QTimer::singleShot(0,this,[this]{
            recheckQueued=false;
            if(isVisible() && sequence && scene && scene==sequence->scene())sync();
        });
        if(extentChanged)extentChanged();
    }
    if(usable(measured) && (!usable(nativePixels) ||
       (!scaleAnnounced && ((padded && !stillAtOld) ||
        (!matches(nativePixels) && matches(measured)) ||
        (resized && atHead(measured) && !atHead(nativePixels))))))nativePixels=measured;
    scaleAnnounced=false;
    if(!usable(nativePixels) && p.frame>0 && p.playhead>=0)
        nativePixels=(p.playhead-p.left+p.offset)/p.frame;
    if(!usable(nativePixels) && timeline.frames>0) {
        if(extent>viewport+1)nativePixels=double(extent)/timeline.frames;
    }
    p.scale=nativePixels*matrix.m11();
    if(metrics::active){
        metrics::mark("geometry",qRound64(end*1000.),extent);
        metrics::mark("columns",qRound(p.left),qRound(p.width));
        if(p.valid() && p.frame>=0 && p.playhead>=0)
            metrics::mark("head-error",p.frame,qRound64(1000.*(p.playhead-p.x(double(p.frame)))));
    }
    if(p.playhead<0 && p.frame>=0)p.playhead=p.x(double(p.frame));
    geometryDirty=false;
    apply(p);
    updating=false;
}
void Ruler::apply(const Projection &p)
{
    const bool initial=!configured;
    const bool moved=initial || position.frame!=p.frame;
    if(!initial && moved)motion.start();
    if(metrics::active){
        if(moved)metrics::mark("frame",p.frame,qRound(p.playhead));
        if(initial || p.scale!=position.scale || p.offset!=position.offset)
            metrics::mark("scale",qRound64(p.scale*1000000.),qRound64(p.offset));
    }
    const Reading next=moved?Reading::at(grid,p.frame):reading;
    const bool notify=initial || next!=reading;
    if(initial || p.left!=position.left)barEdit->place(qBound(0,qRound(p.left),width()),height(),unit);
    const auto dirty=RulerLayer::damage(rect(),position,p);
    reading=next;position=p;configured=true;
    if(initial || dirty.all)update();
    else if(!dirty.empty()) {
        if(!dirty.oldHead.isEmpty())update(dirty.oldHead);
        if(!dirty.newHead.isEmpty())update(dirty.newHead);
    }
    if(notify && changed)changed(next.bar,next.beat,p.frame);
}
void Ruler::paintEvent(QPaintEvent *e) {
    metrics::Scope spent("paint-ns");
    auto last=layer.builds();
    QPainter p(this);
    layer.paint(p,rect(),position,grid,unit,e->rect());
    if(last!=layer.builds())metrics::mark("rebuild",width(),height());
}
void Ruler::changeEvent(QEvent *e){
    if(e->type()==QEvent::FontChange || e->type()==QEvent::StyleChange){
        layer.invalidate();update();
    }
    QWidget::changeEvent(e);
}
void Ruler::showEvent(QShowEvent *e){
    QWidget::showEvent(e);
    geometryDirty=true;
    sync();
}
void Ruler::resizeEvent(QResizeEvent *e){
    QWidget::resizeEvent(e);
    if(barEdit)barEdit->place(qBound(0,qRound(position.left),width()),height(),unit);
    pendingGeometry();
}
void Ruler::hideEvent(QHideEvent *e){
    finishScrub(true);
    timeDelivered=false;geometryDirty=true;
    QWidget::hideEvent(e);
}
qint64 Ruler::targetAt(const QPoint &point,bool snapBeat)const
{
    const int px=point.x();
    if (!grid.score || !position.valid() || px<position.left ||
        px>position.left+position.width || timeline.frames<=0)return -1;
    const double f=position.frameAt(px);
    qint64 target=qBound<qint64>(0,std::llround(f),timeline.frames-1);
    const int i=grid.currentIndex(target);
    if(snapBeat) {
        // Use the exact text rectangles from the last paint. With a shifted
        // viewport, stale rectangles must not intercept a click after zoom.
        const qint64 onText=layer.labelAt(position,point);
        if(onText>=0 && onText<timeline.frames)return onText;
        double best=8*unit;
        const int start=i>=0?i:qMax(0,int(std::lower_bound(grid.score->bars.cbegin(),grid.score->bars.cend(),
            grid.secondsAt(f),[](const Bar &b,double t){return b.seconds<t;})-grid.score->bars.cbegin())-1);
        for(int n=qMax(0,start-1);n<qMin(start+2,grid.score->bars.size());++n)
            for(const auto &b:grid.score->bars[n].beats){
                double d=std::abs(position.x(grid.frameAt(b.seconds))-px);
                const qint64 beat=grid.nearest(b.seconds);
                if(d<best && beat>=0 && beat<timeline.frames){best=d;target=beat;}
            }
    }
    return target;
}
void Ruler::mousePressEvent(QMouseEvent *e){
    if(e->button()==Qt::LeftButton) {
        if(geometryChanged() || !position.valid())sync();
        if(e->x()<position.left) {
            barEdit->activateEditor();e->accept();return;
        }
        if(!position.valid() || e->x()>position.left+position.width){e->ignore();return;}
        // A click can arrive after a zoom but before the first Qt paint.
        // Use the exact new text rectangles immediately, without repainting
        // the host or starting a nested event loop.
        if(!(e->modifiers()&Qt::ShiftModifier)){
            const auto last=layer.builds();
            layer.prepare(rect(),position,grid,unit,devicePixelRatioF(),font());
            if(last!=layer.builds())metrics::mark("rebuild",width(),height());
        }
        ++gesture;settling=false;scrubbing=true;lastScrub=-1;forwarded=false;acknowledged=false;
        motion.start();
        scrub(e);
        e->accept();
    } else e->ignore();
}
void Ruler::mouseMoveEvent(QMouseEvent *e){
    const Qt::CursorShape shape=e->x()<position.left && !barEdit->isReadOnly()?Qt::IBeamCursor:Qt::ArrowCursor;
    if(cursor().shape()!=shape)setCursor(shape);
    if(scrubbing && (e->buttons() & Qt::LeftButton))scrub(e);
}
void Ruler::mouseReleaseEvent(QMouseEvent *e) {
    if(e->button()==Qt::LeftButton && scrubbing) {
        scrub(e);finishScrub(false);e->accept();
    } else e->ignore();
}
void Ruler::scrub(QMouseEvent *e){
    if(geometryChanged())sync();
    if(!position.valid())return;
    lastStamp=e->timestamp();
    const auto f=targetAt(e->pos(),!(e->modifiers() & Qt::ShiftModifier));
    if(f<0 || f==lastScrub)return;
    const bool press=lastScrub<0;
    lastScrub=f;
    metrics::mark("input",f,e->pos().x());
    // Translate the real user's gesture to the existing native frame ruler.
    // A scene without the scrub protocol falls back to a single release seek.
    if(!sequence || !sequence->viewport() || !scene || scene!=sequence->scene() ||
       !nativeHeader || scene->metaObject()->indexOfSignal("ScrubStarted()")<0 ||
       scene->metaObject()->indexOfSignal("ScrubEnded(int)")<0)return;
    if(press)nativeViewport=sequence->viewport();
    if(!nativeViewport || nativeViewport!=sequence->viewport())return;
    const int dx=x()-sequence->x()-nativeViewport->x();
    const int x0=qMax(0,int(std::ceil(position.left))+dx);
    const int x1=qMin(nativeViewport->width()-1,int(std::floor(position.left+position.width))+dx-1);
    if(x1<x0)return;
    // Resolve floors the frame at the integer viewport pixel. Choose the
    // closest representable frame. Centre the interval when zoomed in.
    const auto fp=position.x(double(f));
    const int first=int(std::floor(fp));
    const auto err=[&](int px){return std::abs(std::floor(position.frameAt(px)+1e-8)-double(f));};
    const int ideal=position.scale>=1.?int(std::ceil(fp-1e-8)):(err(first)<=err(first+1)?first:first+1);
    const QPoint at(qBound(x0,ideal+dx,x1),qRound(9*unit));
    if(press) {
        lastNativePoint=at;
        const bool accepted=sendScrub(QEvent::MouseButtonPress,at,e->timestamp());
        forwarded=accepted || nativeScrub;
    }else if(forwarded && at!=lastNativePoint) {
        lastNativePoint=at;sendScrub(QEvent::MouseMove,at,e->timestamp());
    }
}
bool Ruler::sendScrub(QEvent::Type type,const QPoint &point,ulong stamp)
{
    if(!nativeViewport || !sequence || sequence->viewport()!=nativeViewport ||
       !scene || scene!=sequence->scene())return false;
    const auto button=type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton;
    const auto held=type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton;
    const auto inWindow=nativeViewport->mapTo(nativeViewport->window(),point);
    QMouseEvent event(type,point,inWindow,nativeViewport->mapToGlobal(point),button,held,
                      Qt::NoModifier,Qt::MouseEventSynthesizedByApplication);
    event.setTimestamp(stamp);
    event.ignore();
    metrics::Scope spent("forward-ns");
    QApplication::sendEvent(nativeViewport,&event);
    if(acknowledged && scene && sequence && scene==sequence->scene()){
        sampleFrame();
        metrics::mark("native-after",position.frame,qRound(position.playhead));
    }
    return event.isAccepted();
}
bool Ruler::jog(qint64 delta)
{
    // At overview zoom multiple frames occupy the same pixel. Resolve's
    // timeline player has a relative, integer-frame jog path for this case.
    if(!delta || std::abs(delta)>64)return false;
    if(std::abs(delta)==1 && scene && scene->inherits("UiTiSequenceScene")) {
        const auto *name=delta<0?"controlStepOneReverse_triggered":"controlStepOneForward_triggered";
        const auto method=QByteArray(name)+"()";
        if(scene->metaObject()->indexOfSlot(method.constData())>=0 &&
           QMetaObject::invokeMethod(scene,name,Qt::DirectConnection)) {
            metrics::mark("step",delta);
            sampleFrame();return true;
        }
    }
    if(!player || !player->isVisible() || !player->inherits("UiPlayerWidgetImp") ||
       player->metaObject()->indexOfSlot("OnJogWheelValueStepped(int,Qt::KeyboardModifiers)")<0)return false;
    const auto step=int(delta);
    const Qt::KeyboardModifiers mods=Qt::NoModifier;
    const bool sent=QMetaObject::invokeMethod(player,"OnJogWheelValueStepped",Qt::DirectConnection,
                                              Q_ARG(int,step),Q_ARG(Qt::KeyboardModifiers,mods));
    metrics::mark("jog",delta,sent);
    if(sent)sampleFrame();
    return sent;
}
void Ruler::finishScrub(bool cancelled)
{
    if(cancelled){++gesture;settling=false;}
    if(!scrubbing)return;
    const auto target=lastScrub;
    const bool sent=forwarded;
    forwarded=false;
    if(sent)sendScrub(QEvent::MouseButtonRelease,lastNativePoint,lastStamp);
    scrubbing=false;
    nativeViewport=nullptr;nativeScrub=false;motion.start();
    if(cancelled || target<0 || !jump)return;
    if(!sent || !acknowledged) {jump(target);return;}
    if(!position.valid())return;
    const auto delta=target-position.frame;
    const qint64 threshold=qMin<qint64>(64,qMax<qint64>(1,qint64(std::ceil(1.0/position.scale))));
    settling=true;
    const auto token=gesture;
    const bool fine=delta && std::abs(delta)<=threshold && jog(delta);
    if(!settling || gesture!=token)return;
    const auto released=position.frame;
    QTimer::singleShot(fine?165:65,this,[this,target,token,released]{
        if(token!=gesture)return;
        settling=false;
        if(!isVisible() || !scene || !sequence || scene!=sequence->scene() ||
           !jump || scrubbing || nativeScrub || QApplication::mouseButtons()!=Qt::NoButton ||
           QApplication::activeModalWidget())return;
        sampleFrame();
        // A new transport action owns the playhead; never pull it back when
        // the user has already stepped, resumed playback or clicked elsewhere.
        if(position.frame==released && released!=target){
            metrics::mark("correct",target,position.frame);jump(target);
        }
    });
}
void Ruler::wheelEvent(QWheelEvent *e) {
    if(!sequence || !sequence->viewport()){e->ignore();return;}
    QWidget *v=sequence->viewport();
    const QPoint point(e->position().toPoint().x()+x()-sequence->x()-v->x(),qRound(10*unit));
    QWheelEvent event(point,v->mapToGlobal(point),e->pixelDelta(),e->angleDelta(),e->buttons(),
                      e->modifiers(),e->phase(),e->inverted(),e->source());
    QApplication::sendEvent(v,&event);
    e->setAccepted(event.isAccepted());
}
} // namespace tempoaxis
