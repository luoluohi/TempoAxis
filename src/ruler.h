#pragma once
#include "layer.h"
#include <QElapsedTimer>
#include <QEvent>
#include <QGraphicsView>
#include <QGraphicsObject>
#include <QPointer>
#include <QWidget>
#include <functional>

namespace tempoaxis {
class BarEdit;
class Ruler final : public QWidget {
    Q_OBJECT
public:
    using LabelHit = tempoaxis::LabelHit;
    explicit Ruler(QGraphicsView *sequence);
    void configure(const Timeline &,const Score *,double ms);
    bool bindTracks();
    void sync();
    bool isMoving() const;
    bool isScrubbing() const {return scrubbing||nativeScrub;}
    std::function<void()> extentChanged;
    Projection projection() const { return position; }
    QGraphicsView *view() const { return sequence; }
    std::function<void(qint64)> jump;
    std::function<void(int,int,qint64)> changed;
    BarEdit *editor() const {return barEdit;}
    static void draw(QPainter &p,const QRect &r,const Projection &m,const Grid &g,double unit,
                     QVector<LabelHit> *labels=nullptr){RulerLayer::draw(p,r,m,g,unit,labels);}
protected:
    void paintEvent(QPaintEvent *) override;
    void changeEvent(QEvent *) override;
    void hideEvent(QHideEvent *) override;
    void showEvent(QShowEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *,QEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    QSize minimumSizeHint() const override {return {0,0};}
private slots:
    void nativeScale(double pixels,bool);
    void nativeTime(const QString &timecode);
    void nativeStart();
    void nativeEnd();
private:
    void refreshAnchor();
    double anchorEnd() const;
    bool geometryChanged() const;
    void pendingGeometry();
    void apply(const Projection &);
    void sampleFrame();
    qint64 targetAt(const QPoint &,bool snapBeat) const;
    QPointer<QGraphicsView> sequence,track;
    QPointer<QGraphicsScene> scene;
    QVector<QPointer<QGraphicsView>> tracks;
    QPointer<QGraphicsObject> anchor;
    QVector<QMetaObject::Connection> hooks;
    Timeline timeline;
    Grid grid;
    Projection position;
    RulerLayer layer;
    BarEdit *barEdit=nullptr;
    Reading reading;
    QElapsedTimer motion;
    double nativePixels=0,unit=1,observedEnd=0;
    bool scaleAnnounced=false,recheckQueued=false;
    bool updating=false,configured=false,rebindQueued=false,geometryDirty=true;
    bool nativeScrub=false,nativeHeader=false,timeDelivered=false;
    bool scrubbing=false,forwarded=false;
    ulong lastStamp=0;
    qint64 lastScrub=-1;
    quint64 gesture=0;
    QPoint lastNativePoint;
    bool acknowledged=false;
    bool settling=false;
    QPointer<QWidget> player;
    bool jog(qint64 delta);
    QPointer<QWidget> nativeViewport;
    void scrub(QMouseEvent *);
    bool sendScrub(QEvent::Type,const QPoint &,ulong timestamp);
    void finishScrub(bool cancelled);
};
} // namespace tempoaxis
