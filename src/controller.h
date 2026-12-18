#pragma once
#include "archive.h"
#include "bridge.h"
#include "widgets.h"
#include "ruler.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>

class QFileDialog;
namespace tempoaxis {
class Controller final : public QObject {
    Q_OBJECT
public:
    Controller(QString home,QObject *parent);
    ~Controller() override;
    void detach();
private slots:
    void reconcile();
    void refreshTimeline();
    void timelineChanged();
    void checkTitle();
    void queueMetadata();
private:
    void acceptTimeline(const Reply &reply);
    void beginBinding();
    bool scopeReady();
    void scheduleRetry();
    void scheduleMetadata(int ms);
    void attachInspector(QWidget *host);
    bool transportStopped() const;
    void refreshTransport();
    bool canSelectSection() const;
    void syncUi(bool newScore=false);
    void configureRuler();
    void setEnabled(bool enable);
    void importScore(bool turnOn=false);
    void read(const QString &path,bool restore,bool requested,QByteArray savedDigest={});
    void applyScore(LoadedScore score,double offset,bool desired,bool calibrated,bool persist=true);
    void requestOrigin(LoadedScore score,bool desired);
    void setOffset(double ms);
    void setCurrent(int bar,int beat,qint64 frame);
    void seek(qint64 frame,quint64 inputRevision=0);
    void submit(const QString &text);
    void markers(bool clear);
    void notify(const QString &s,bool warn=false);
    void save();
    void restore(int attempt=0);
    void dropRuler();
    void log(const QString &s);
    bool editReady() const;
    QString stateFile() const;
    QByteArray command(char id) const;
    QString root,config;
    Bridge *bridge;
    QTimer discover,metadata;
    QElapsedTimer bindingAge;
    QPointer<QWidget> edit,container,viewer;
    QPointer<QAbstractButton> titleButton,stopButton,playButton,reverseButton;
    QPointer<QGraphicsView> view;
    QPointer<QGraphicsScene> observedScene;
    QPointer<QFileDialog> chooser;
    QPointer<Inspector> inspector;
    QPointer<BarEdit> entry;
    QPointer<Ruler> ruler;
    Timeline timeline;
    QByteArray timebase,provisionalKey,lastBoundKey;
    LoadedScore loaded;
    QString message,lastDir,observedTitle,boundTitle;
    double ms=0;
    bool enabled=false,loading=false,writing=false,warning=false,closing=false,connected=false;
    int epoch=0;
    quint64 viewRevision=0;
    bool awaitingTimeline=false;
    bool scanViews=true,wasVisible=false;
    int retryMs=0;
    bool seekPending=false,cursorQueued=false;
    quint64 editRevision=1,nextInputRevision=0;
    qint64 nextSeek=-1;
};
} // namespace tempoaxis
