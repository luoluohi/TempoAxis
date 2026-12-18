#include "controller.h"
#include "metrics.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QApplication>
#include <QBoxLayout>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGraphicsSimpleTextItem>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStackedWidget>
#include <QToolTip>
#include <algorithm>

namespace tempoaxis {
namespace {
// Read only the timecode in the top-left clock, never a similarly formatted
// marker label. Called by the alignment button, not by the playback loop.
qint64 alignmentFrame(QGraphicsScene *scene,const Timeline &timeline)
{
    const auto items=scene->items();
    QRectF clock;
    for(auto *item:items){
        if(item->type()!=QGraphicsItem::UserType+2 || !item->isVisible())continue;
        const QRectF rect=item->sceneBoundingRect();
        if(rect.left()>0 && rect.height()>0 && rect.width()>1) {
            clock=QRectF(0,rect.top(),rect.left(),rect.height());
            break;
        }
    }
    if(clock.isEmpty())return -1;
    qint64 frame=-1;
    for(auto *item:items){
        if(item->type()!=QGraphicsSimpleTextItem::Type || !item->isVisible() ||
           !clock.contains(item->sceneBoundingRect().center()))continue;
        const auto f=timeline.relative(static_cast<QGraphicsSimpleTextItem *>(item)->text());
        if(f<0)continue;
        if(frame>=0 && frame!=f)return -1;
        frame=f;
    }
    return frame;
}
QJsonDocument json(const QString &path)
{
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly)||f.size()>1024*1024)return {};
    return QJsonDocument::fromJson(f.readAll());
}
double calibration(const QString &root,const QByteArray &scoreHash,const QString &mediaPath)
{
    for (const auto &v:json(root+"/Calibrations.json").array()){
        const auto r=v.toObject();
        if (r.value("score").toString().toLatin1()!=scoreHash)continue;
        QFile file(mediaPath);
        const auto size=r.value("bytes").toInt();
        if(size<=0 || size>128*1024*1024 || QFileInfo(file).size()!=size || !file.open(QIODevice::ReadOnly))continue;
        QCryptographicHash h(QCryptographicHash::Sha256);
        if(h.addData(&file) && h.result().toHex()==r.value("audio").toString().toLatin1())
            return r.value("offsetMs").toDouble();
    }
    return 0;
}
QString summary(const LoadedScore &s)
{
    if(!s.ok())return QStringLiteral("导入总谱后即可启用小节时间尺。");
    if(!s.score.warnings.isEmpty())return s.score.warnings.join(QStringLiteral("  "));
    if(s.score.marks.isEmpty())return QStringLiteral("总谱中没有排练标记。");
    return QStringLiteral("输入小节号后按回车，或在暂停时单击段落跳转。");
}
}
Controller::Controller(QString home,QObject *parent)
    :QObject(parent),root(std::move(home)),bridge(new Bridge(root,this))
{
    config=QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"))+"/TempoAxis";
    QDir().mkpath(config+"/Timelines");
    metrics::begin(root,this);
    log("Started " TA_VERSION_STR " Qt "+QString::fromLatin1(qVersion()));
    connect(&discover,&QTimer::timeout,this,&Controller::reconcile);
    connect(&metadata,&QTimer::timeout,this,&Controller::refreshTimeline);
    metadata.setSingleShot(true);
    // Follow stacked timelines when focus crosses from one view into another.
    // Idle discovery never traverses a populated, unchanged Edit timeline.
    connect(qApp,&QApplication::focusChanged,this,[this](QWidget *,QWidget *now){
        if(closing || !now || !container || !container->isAncestorOf(now))return;
        if(view && (now==view || view->isAncestorOf(now)))return;
        scanViews=true;QTimer::singleShot(0,this,&Controller::reconcile);
    });
    discover.start(950);
    QTimer::singleShot(0,this,&Controller::reconcile);
}
Controller::~Controller(){detach();}
void Controller::detach()
{
    if(closing)return;
    closing=true;++epoch;
    discover.stop();metadata.stop();bridge->shutdown();
    if(chooser)chooser->reject();
    dropRuler();
    delete inspector.data();
    metrics::end();
    log("Stopped");
}
void Controller::log(const QString &text)
{
    QFile file(config+"/TempoAxis.log");
    auto mode=QIODevice::WriteOnly|(file.size()>250000?QIODevice::Truncate:QIODevice::Append);
    if(file.open(mode))
        file.write(QDateTime::currentDateTime().toString(Qt::ISODateWithMs).toUtf8()+" "+text.toUtf8()+"\n");
}
void Controller::notify(const QString &s,bool warn)
{
    if(s==message && warning==warn)return;
    warning=warn;message=s;
    if(inspector)inspector->status(message,warning);
    if(warn)log("Status "+s.left(220));
}
void Controller::reconcile()
{
    if(closing||QCoreApplication::closingDown()||QApplication::activeModalWidget())return;
    if(!edit) {
        for(auto *w:QApplication::topLevelWidgets()) {
            if (!w->inherits("UiMainWindowImp") && w->objectName()!="UiMainWindow")continue;
            edit=w->findChild<QWidget *>("m_pConformPanel");
            if(edit)break;
        }
    }
    if(!edit || !edit->isVisible()){wasVisible=false;return;}
    const bool resumed=!wasVisible;wasVisible=true;
    if(!viewer){
        titleButton=nullptr;stopButton=nullptr;playButton=nullptr;reverseButton=nullptr;
        viewer=edit->findChild<QWidget *>("widgetEditTimelinePlayer");
        if(viewer && viewer->metaObject()->indexOfSignal("CurrentTitleChanged()")>=0)
            connect(viewer,SIGNAL(CurrentTitleChanged()),this,SLOT(checkTitle()),Qt::UniqueConnection);
    }
    if(viewer && !titleButton)titleButton=viewer->findChild<QAbstractButton *>("cbboxTitle");
    if(viewer && !stopButton){
        stopButton=viewer->findChild<QAbstractButton *>("btnTransportStop");
        if(stopButton)connect(stopButton,&QAbstractButton::toggled,this,[this](bool stopped){
            metrics::mark("stopped",stopped);
            if(inspector)inspector->cancelSectionPress();
            refreshTransport();
        });
    }
    const auto bindPlay=[this](QPointer<QAbstractButton> &button,const char *name){
        if(!viewer || button)return;
        button=viewer->findChild<QAbstractButton *>(name);
        if(!button)return;
        connect(button,&QAbstractButton::toggled,this,&Controller::refreshTransport);
        connect(button,&QAbstractButton::pressed,this,&Controller::refreshTransport);
        connect(button,&QAbstractButton::released,this,&Controller::refreshTransport);
    };
    bindPlay(playButton,"btnTransportPlay");
    bindPlay(reverseButton,"btnTransportReversePlay");
    refreshTransport();
    checkTitle();
    if(!inspector || !inspector->intact()){
        delete inspector.data();
        if(auto *h=edit->findChild<QWidget *>("widgetEditInspector"))attachInspector(h);
    }
    if(!container)container=edit->findChild<QWidget *>("frameEditTimelinesContainer");
    if(!container)return;
    QGraphicsView *active=view.data();
    if(!active || !active->isVisible() || !active->scene() || resumed || scanViews){
        scanViews=false;
        active=nullptr;
        const auto candidates=container->findChildren<QGraphicsView *>("m_TiTimelineView");
        auto *focus=QApplication::focusWidget();
        for(auto *v:candidates) {
            if(!v->isVisible() || !v->scene() || !v->inherits("UiTiSequenceView"))continue;
            if(!active)active=v;
            if(v->hasFocus() || v->isAncestorOf(focus)){active=v;break;}
            if(v==view)active=v;
        }
    }
    if(active!=view || (active && active->scene()!=observedScene)) {
        beginBinding();
        observedScene=active?active->scene():nullptr;
        dropRuler();view=active;
        if(view){
            auto *holder=view->parentWidget();
            if(holder && holder->metaObject()->indexOfSignal("TimelineChangedForView(SequenceViewId,int)")>=0)
                connect(holder,SIGNAL(TimelineChangedForView(SequenceViewId,int)),this,SLOT(timelineChanged()),Qt::UniqueConnection);
            if(holder && holder->metaObject()->indexOfSignal("TabSelected(SequenceViewId,Sm2SequenceHandle)")>=0)
                connect(holder,SIGNAL(TabSelected(SequenceViewId,Sm2SequenceHandle)),this,SLOT(timelineChanged()),Qt::UniqueConnection);
            scheduleMetadata(0);
        }
    } else if(resumed && active && !awaitingTimeline) {
        // Re-entering Edit can change the active timeline without changing the QWidget.
        beginBinding();scheduleMetadata(70);
    }
    if(!active){
        if(!awaitingTimeline)beginBinding();
        if(ruler)dropRuler();
        notify(QStringLiteral("请打开一条时间线。"));
        return;
    }
    if(!bridge->busy() && !metadata.isActive() && awaitingTimeline)scheduleMetadata(0);
    if(awaitingTimeline)return;
    if(enabled && connected && loaded.ok() && (!ruler || ruler->isHidden()))syncUi();
}
void Controller::attachInspector(QWidget *host)
{
    auto *tabs=host->findChild<QWidget *>("frameEditInspectorTabsContainer",Qt::FindDirectChildrenOnly);
    auto *pages=host->findChild<QStackedWidget *>("stackedWidget",Qt::FindDirectChildrenOnly);
    if(!tabs || !pages || !tabs->layout() || !tabs->findChild<QAbstractButton *>("btnFile"))return;
    inspector=new Inspector(tabs,pages,this);
    inspector->import=[this](){importScore();};
    inspector->toggle=[this](bool b){setEnabled(b);};
    inspector->changeOffset=[this](double n){setOffset(n);};
    inspector->addMarkers=[this](){markers(false);};
    inspector->clearMarkers=[this](){markers(true);};
    inspector->align=[this](){
        if(!editReady() || !scopeReady() || writing || loading || !loaded.ok())return;
        const qint64 frame=alignmentFrame(observedScene,timeline);
        if(frame<0 || frame>=timeline.frames){
            notify(QStringLiteral("无法确认当前帧，首拍偏移已保留。请在时间线内重新定位后再试。"),true);
            return;
        }
        setOffset(1000.*frame/timeline.rate.fps);
    };
    inspector->sectionPosition=[this]()->qint64{
        return canSelectSection()?ruler->projection().frame:-1;
    };
    inspector->seekMark=[this](int i) {
        if(!canSelectSection() || i<0 || i>=loaded.score.marks.size())return;
        seek(Grid{&loaded.score,timeline.rate.fps,ms}.nearest(loaded.score.marks[i].seconds));
    };
    if(!message.isEmpty())inspector->status(message,warning);
    syncUi(true);
    log("Inspector attached");
}
bool Controller::transportStopped() const
{
    const auto running=[](const QAbstractButton *b){return b && (b->isChecked() || b->isDown());};
    return stopButton && stopButton->isCheckable() && stopButton->isChecked() &&
        !running(playButton) && !running(reverseButton);
}
void Controller::refreshTransport()
{
    if(closing || !entry)return;
    const bool locked=!transportStopped();
    if(entry->isReadOnly()==locked)return;
    // Invalidate typed commands waiting for the next event turn or another
    // seek response. Native ruler gestures have their own independent path.
    if(locked)++editRevision;
    entry->setPlaybackLocked(locked);
}
bool Controller::canSelectSection() const
{
    // Allow a section seek only on a confirmed stop. Do not infer a pause
    // from slow or missing timecodes, and never enqueue it behind another seek.
    const bool allowed=enabled && connected && !awaitingTimeline && !loading && !writing &&
        !seekPending && ruler && !ruler->isScrubbing() && editReady() && transportStopped();
    metrics::mark("section-allowed",allowed);
    return allowed;
}
void Controller::timelineChanged()
{
    if(closing)return;
    if(sender() && view && sender()!=view->parentWidget())return;
    beginBinding();scanViews=true;
    QTimer::singleShot(0,this,&Controller::reconcile);
    scheduleMetadata(65);
}
void Controller::checkTitle()
{
    if(closing || !titleButton)return;
    const auto text=titleButton->text();
    if(text==observedTitle)return;
    observedTitle=text;
    // The player can be reused across media-pool switches. Its title is a
    // change notification only. Never use a title or a media name as a key.
    if(!view)return;
    beginBinding();scanViews=true;
    QTimer::singleShot(0,this,&Controller::reconcile);
    scheduleMetadata(65);
}
void Controller::beginBinding()
{
    // A view can switch while scripts, a file chooser, or a score read are
    // pending. Drop the UI binding synchronously, before focus-out can write
    // an old spin-box edit into another timeline's settings.
    ++viewRevision;++epoch;bindingAge.start();
    metrics::mark("binding",viewRevision);
    awaitingTimeline=true;connected=false;
    loading=false;writing=false;seekPending=false;cursorQueued=false;nextSeek=-1;
    metadata.stop();retryMs=0;provisionalKey.clear();
    if(ruler)ruler->hide();
    if(inspector)inspector->state(false,false,false,false,false);
    timeline={};timebase.clear();enabled=false;ms=0;loaded={};lastDir.clear();
    if(inspector)inspector->setScore(nullptr,{},timeline,0.);
    notify(QStringLiteral("正在确认当前时间线…"));
}
bool Controller::scopeReady()
{
    if(closing || awaitingTimeline || !connected || !timeline.valid())return false;
    checkTitle();
    if(awaitingTimeline)return false;
    if(!view || !view->isVisible() || !observedScene || view->scene()!=observedScene){
        beginBinding();scanViews=true;
        QTimer::singleShot(0,this,&Controller::reconcile);
        return false;
    }
    return true;
}

bool Controller::editReady()const
{
    return !closing && !QCoreApplication::closingDown() &&
        edit && edit->isVisible() && view && view->isVisible() && view->scene() &&
        !chooser && !QApplication::activeModalWidget();
}
void Controller::scheduleMetadata(int msDelay)
{
    if(!closing)metadata.start(msDelay);
}
void Controller::queueMetadata()
{
    // A clip trim or timeline resize can send several scene changes in one
    // turn. Never initiate a script call from a paint, pan or scrub handler.
    if(!awaitingTimeline && !closing && connected)scheduleMetadata(qMax(650,retryMs));
}
void Controller::scheduleRetry()
{
    retryMs=retryMs?qMin(15000,2*retryMs):1300;
    scheduleMetadata(retryMs);
}
void Controller::refreshTimeline()
{
    if(closing || !edit || !edit->isVisible() || !view || !view->isVisible())return;
    if(!editReady() || bridge->busy() || writing ||
       (!awaitingTimeline && ruler && ruler->isMoving()) || QApplication::mouseButtons()!=Qt::NoButton){
        scheduleMetadata(awaitingTimeline?160:1200);return;
    }
    // A name is only needed while binding, never for ordinary playback.
    bridge->request(awaitingTimeline ? "I\ttitle" : "I",[this,revision=viewRevision](const Reply &r){
        if(closing || revision!=viewRevision)return;
        if(!editReady()){scheduleMetadata(1200);return;}
        checkTitle();
        if(revision!=viewRevision)return;
        if(view->scene()!=observedScene){
            beginBinding();reconcile();return;
        }
        acceptTimeline(r);
    });
}
void Controller::acceptTimeline(const Reply &r)
{
    if(closing)return;
    const bool rebound=awaitingTimeline;
    if(!r.ok() || (r.data.size()!=6 && r.data.size()!=7)) {
        // A stalled worker does not mean a timeline closed. Preserve the
        // exact widgets, score and offset on this verified view. Every script
        // write separately checks project, timeline, rate and start timecode.
        if(connected && !rebound && timeline.valid() && r.error!="page" && r.error!="timeline"){
            if(!retryMs)log("Metadata deferred "+QString::fromLatin1(r.error));
            scheduleRetry();return;
        }
        if(!awaitingTimeline)beginBinding();
        provisionalKey.clear();syncUi();
        notify(r.message(),r.error!="page"&&r.error!="timeline");
        scheduleRetry();return;
    }
    const auto &a=r.data;
    Timeline t;
    t.key=a[0];t.start=a[1].toLongLong();t.frames=a[2].toLongLong();
    t.rate=Rate::from(QString::fromLatin1(a[3]),a[4].contains(';'));
    t.startCode=t.rate.parse(QString::fromLatin1(a[4]));
    t.currentCode=QString::fromLatin1(a[5]);
    const int slash=t.key.indexOf('/');
    if(!t.valid() || slash<=0 || slash==t.key.size()-1) {
        if(!awaitingTimeline)beginBinding();
        provisionalKey.clear();
        notify(QStringLiteral("未能确认时间线、帧率或起始时间码。"),true);syncUi();scheduleRetry();
        return;
    }
    const auto currentBase=a[3]+"/"+a[4];
    // The native tab signal can precede the API's current-timeline update.
    // Require consecutive matching identities on a handoff, never on playback.
    if(connected && timeline.key!=t.key)beginBinding();
    if(awaitingTimeline && !lastBoundKey.isEmpty()){
        const auto name=QString::fromUtf8(QByteArray::fromHex(a.value(6)));
        const bool previousId=t.key==lastBoundKey && observedTitle!=boundTitle &&
            !observedTitle.isEmpty() && !boundTitle.isEmpty();
        // The old ID AND its exact old title can stay visible to the scripting
        // API long after the UI has switched. Waiting a fixed delay cannot
        // prove a handoff. A rename keeps its ID but returns the new title.
        if(previousId && name==boundTitle){
            provisionalKey.clear();
            retryMs=retryMs?qMin(5000,retryMs*2):160;
            if(retryMs>=1200)notify(QStringLiteral("正在等待播放器和时间线信息同步…"));
            scheduleMetadata(retryMs);return;
        }
        const auto binding=t.key+'\t'+currentBase+'\t'+a.value(6);
        if(provisionalKey!=binding){
            provisionalKey=binding;scheduleMetadata(100);return;
        }
        // Older workers and abbreviated UI titles don't offer exact equality.
        if(previousId && name!=observedTitle && bindingAge.isValid() && bindingAge.elapsed()<1200){
            scheduleMetadata(350);return;
        }
    }
    provisionalKey.clear();awaitingTimeline=false;retryMs=0;
    lastBoundKey=t.key;boundTitle=observedTitle;
    const bool first=timeline.key!=t.key;
    const bool changed=first||timebase!=currentBase||timeline.frames!=t.frames||!connected||rebound;
    timeline=t;timebase=currentBase;connected=true;
    metrics::mark("bound",viewRevision,t.frames);
    if(first) {
        ++epoch;ms=0;enabled=false;loading=false;loaded={};
        dropRuler();
        log("Timeline connected "+QString::fromLatin1(a[3])+" fps");
        restore();return;
    }
    if(changed) {
        if(rebound && ruler)ruler->bindTracks();
        if(!loading)notify(summary(loaded),!loaded.score.warnings.isEmpty());
        syncUi(true);
    } else if(enabled && ruler && ruler->isHidden()) {
        ruler->bindTracks();syncUi();
    }
}
QByteArray Controller::command(char cmd) const
{
    return QByteArray(1,cmd)+'\t'+timeline.key+'\t'+timebase;
}
QString Controller::stateFile() const
{
    const auto id=QCryptographicHash::hash(timeline.key,QCryptographicHash::Sha256).toHex();
    return config+"/Timelines/"+QString::fromLatin1(id)+".json";
}
void Controller::save()
{
    if(!scopeReady() || !loaded.ok())return;
    QSaveFile file(stateFile());
    const auto bytes=QJsonDocument(QJsonObject{{"schema",1},{"score",loaded.path},{"enabled",enabled},
        {"hash",QString::fromLatin1(loaded.sha256)},{"offsetMs",ms}}).toJson();
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())
        notify(QStringLiteral("无法保存该时间线的乐谱设置。"),true);
}
void Controller::restore(int attempt)
{
    const auto path=stateFile();
    const auto o=json(path).object();
    const auto file=o["score"].toString();
    const bool saved=o["schema"].toInt()==1 && !file.isEmpty() && o["hash"].isString() &&
        o["enabled"].isBool() && o["offsetMs"].isDouble();
    // A temporarily unreadable settings file must not turn an existing
    // binding into an editable blank one. Retry only this file, never the API.
    if(!saved && (attempt>0 || QFileInfo::exists(path))){
        loading=attempt<3;
        if(loading){
            notify(QStringLiteral("正在重试读取本时间线的乐谱设置…"));
            syncUi(true);
            QTimer::singleShot(150<<attempt,this,[this,generation=epoch,attempt]{
                if(generation==epoch && scopeReady())restore(attempt+1);
            });
        }else{
            notify(QStringLiteral("无法读取本时间线的乐谱设置，请检查文件或重新导入。"),true);
            syncUi(true);
        }
        return;
    }
    loading=false;
    notify(summary(loaded));syncUi(true);
    if(saved) {
        ms=o["offsetMs"].toDouble();
        read(file,true,o["enabled"].toBool(),o["hash"].toString().toLatin1());
    }
}

void Controller::dropRuler(){
    ++editRevision;
    if(entry)entry->refreshTransport={};
    delete ruler.data();
}
void Controller::syncUi(bool newScore)
{
    if(closing)return;
    if(inspector) {
        if(newScore)inspector->setScore(loaded.ok()?&loaded.score:nullptr,loaded.path,timeline,ms);
        inspector->state(connected && !awaitingTimeline,loaded.ok(),enabled,loading,writing);
    }
    if(!enabled || !loaded.ok() || !connected || !view || awaitingTimeline) {
        dropRuler();return;
    }
    if(!ruler || ruler->view()!=view) {
        dropRuler();
        auto *layout=qobject_cast<QBoxLayout *>(view->parentWidget()->layout());
        if(!layout || layout->indexOf(view)<0) {
            notify(QStringLiteral("当前版本的时间线布局不受支持。"),true);
            return;
        }
        ruler=new Ruler(view);
        entry=ruler->editor();
        entry->refreshTransport=[this](){refreshTransport();};
        refreshTransport();
        entry->submit=[this](const QString &s){submit(s);};
        layout->insertWidget(layout->indexOf(view),ruler);
        ruler->changed=[this](int bar,int beat,qint64 f){
            if(ruler && ruler->isScrubbing()){
                // Coalesce text, tree selection and accessibility events for
                // high-frequency scrubs. The red line follows immediately.
                if(!cursorQueued){
                    cursorQueued=true;
                    QTimer::singleShot(0,this,[this,revision=viewRevision]{
                        if(revision!=viewRevision)return;
                        cursorQueued=false;
                        if(!ruler || !loaded.ok() || !enabled || awaitingTimeline || closing)return;
                        const auto frame=ruler->projection().frame;
                        const Grid grid{&loaded.score,timeline.rate.fps,ms};
                        const auto value=Reading::at(grid,frame);
                        setCurrent(value.bar,value.beat,frame);
                    });
                }
            }else setCurrent(bar,beat,f);
        };
        ruler->jump=[this](qint64 f){seek(f);};
        ruler->extentChanged=[this](){queueMetadata();};
        newScore=true;
        log("Ruler inserted");
    }
    if(newScore)configureRuler();
    ruler->show();
}
void Controller::configureRuler()
{
    if(ruler)ruler->configure(timeline,&loaded.score,ms);
}
void Controller::setEnabled(bool on)
{
    if(!scopeReady() || loading || writing)return;
    if(on&&!loaded.ok()){syncUi();importScore(true);return;}
    enabled=on;save();syncUi();
    notify(enabled?summary(loaded):QStringLiteral("乐谱模式已关闭，已有段落标记保留。"),enabled&&!loaded.score.warnings.isEmpty());
}

void Controller::importScore(bool turnOn)
{
    if(!scopeReady()||loading||writing||!inspector)return;
    if(chooser) {chooser->raise();return;}
    const bool desired=turnOn||enabled;
    const auto key=timeline.key;
    const QString start=loaded.ok()?QFileInfo(loaded.path).absolutePath():lastDir;
    auto *dialog=new QFileDialog(view->window(),QStringLiteral("导入 MuseScore 总谱"),start,
        QStringLiteral("MuseScore 总谱 (*.mscz *.mscx)"));
    chooser=dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::ExistingFile);
    dialog->setAcceptMode(QFileDialog::AcceptOpen);
    dialog->setWindowModality(Qt::WindowModal);
    connect(dialog,&QFileDialog::fileSelected,this,[this,key,desired,revision=viewRevision](const QString &path){
        if(revision==viewRevision && key==timeline.key && !path.isEmpty() && scopeReady())read(path,false,desired);
    });
    dialog->open();
}
void Controller::read(const QString &path,bool restoring,bool desired,QByteArray savedDigest)
{
    loading=true;const auto generation=++epoch;
    if(!restoring)savedDigest=json(stateFile()).object().value("hash").toString().toLatin1();
    notify(QStringLiteral("正在读取总谱…"));syncUi();
    auto *worker=new QFutureWatcher<LoadedScore>(this);
    connect(worker,&QFutureWatcher<LoadedScore>::finished,this,[this,worker,generation,restoring,desired,savedDigest](){
        worker->deleteLater();
        if(generation!=epoch || !scopeReady())return;
        auto s=worker->result();
        if(!s.ok()){
            loading=false;notify(s.error,true);syncUi();return;
        }
        const bool reuse=savedDigest==s.sha256;
        if(reuse)applyScore(std::move(s),ms,desired,false,!restoring);
        else if(restoring){
            loading=false;
            notify(QStringLiteral("总谱内容已更改，请重新导入并核对首拍。"),true);syncUi();
        } else requestOrigin(std::move(s),desired);
    });
    worker->setFuture(QtConcurrent::run([path](){return loadScore(path);}));
}
void Controller::requestOrigin(LoadedScore s,bool desired)
{
    const auto generation=epoch;
    bridge->request(command('O'),[this,generation,s=std::move(s),desired](const Reply &r){
        if(generation!=epoch || !scopeReady())return;
        if(!r.ok()){
            if(r.error=="changed"||r.error=="page"||r.error=="timeline"){
                beginBinding();scheduleMetadata(65);return;
            }
            applyScore(s,0,desired,false);return;
        }
        const auto media=QString::fromUtf8(QByteArray::fromHex(r.data.value(1)));
        const auto origin=r.data.value(0).toDouble()/timeline.rate.fps*1000.;
        if(!r.number(2) || media.isEmpty()){applyScore(s,origin,desired,false);return;}
        auto *worker=new QFutureWatcher<double>(this);
        connect(worker,&QFutureWatcher<double>::finished,this,[this,worker,s,generation,desired,origin](){
            worker->deleteLater();if(closing||generation!=epoch)return;
            const double off=worker->result();
            applyScore(s,origin+off,desired,off!=0);
        });
        worker->setFuture(QtConcurrent::run([home=root,hash=s.sha256,media](){return calibration(home,hash,media);}));
    });
}
void Controller::applyScore(LoadedScore s,double value,bool desired,bool calibrated,bool persist)
{
    if(!scopeReady())return;
    loaded=std::move(s);lastDir=QFileInfo(loaded.path).absolutePath();
    ms=qBound(-86400000.,value,86400000.);
    loading=false;enabled=desired;
    metrics::mark("score-us",qRound64(ms*1000.),enabled);
    syncUi(true);
    notify(calibrated?QStringLiteral("已应用匹配音频的首拍校准。"):summary(loaded),!loaded.score.warnings.isEmpty());
    log(QString("Score loaded bars=%1 marks=%2 offsetMs=%3").arg(loaded.score.bars.size()).arg(loaded.score.marks.size()).arg(ms,0,'f',3));
    if(persist)save();
}
void Controller::setOffset(double value)
{
    if(!scopeReady() || !loaded.ok() || loading || writing || !std::isfinite(value))return;
    ms=qBound(-86400000.,value,86400000.);
    syncUi(true);
    notify(QStringLiteral("首拍位置已更新。已有标记如需移动，请先清除再添加。"));
    save();
}
void Controller::setCurrent(int bar,int beat,qint64 frame)
{
    if(!loaded.ok())return;
    if(entry)entry->display(bar>=0 && bar<loaded.score.bars.size()?loaded.score.bars[bar].number:-1,beat);
    if(inspector) {
        const Grid g{&loaded.score,timeline.rate.fps,ms};
        const auto &m=loaded.score.marks;
        const auto it=std::upper_bound(m.cbegin(),m.cend(),frame,[&g](qint64 f,const Mark &a){return f<g.nearest(a.seconds);});
        inspector->highlight(int(it-m.cbegin())-1);
    }
}
void Controller::submit(const QString &text)
{
    if(!scopeReady() || !loaded.ok() || !entry || entry->isReadOnly() || !transportStopped())return;
    qint64 frame=0;
    QString err;
    if(!Grid{&loaded.score,timeline.rate.fps,ms}.resolvePosition(text,frame,err)) {
        entry->invalid(err);return;
    }
    if(frame<0 || frame>=timeline.frames) {
        entry->invalid(QStringLiteral("该小节在时间线范围之外。"));return;
    }
    const auto input=editRevision;
    entry->clearFocus();
    QTimer::singleShot(0,this,[this,frame,key=timeline.key,revision=viewRevision,input](){
        if(!closing && revision==viewRevision && timeline.key==key)seek(frame,input);
    });
}
void Controller::seek(qint64 frame,quint64 inputRevision)
{
    if(inputRevision && (inputRevision!=editRevision || !entry || !transportStopped()))return;
    if(!editReady() || !scopeReady() || !enabled || writing)return;
    if(frame<0 || frame>=timeline.frames){notify(QStringLiteral("该位置在时间线范围之外。"),true);return;}
    // Collapse repeated discrete bar commands. Native scrubs never queue moves here.
    if(seekPending){nextSeek=frame;nextInputRevision=inputRevision;return;}
    seekPending=true;
    const auto tc=timeline.code(frame);
    const auto key=timeline.key;
    bridge->request(command('J')+'\t'+tc.toLatin1()+'\t'+QByteArray::number(frame),
        [this,key,tc,revision=viewRevision](const Reply &r){
            if(revision!=viewRevision || timeline.key!=key || !scopeReady())return;
            seekPending=false;
            const auto latest=nextSeek;nextSeek=-1;
            const auto input=nextInputRevision;nextInputRevision=0;
            if(!r.ok()){
                if(r.error=="changed"){beginBinding();scheduleMetadata(65);return;}
                notify(r.message(),true);
                if(entry)QToolTip::showText(entry->mapToGlobal(QPoint(0,20)),message,entry);
                refreshTimeline();return;
            }
            timeline.currentCode=QString::fromLatin1(r.data.value(0));
            if(ruler)ruler->sync();
            if(warning&&loaded.score.warnings.isEmpty())notify(summary(loaded));
            if(latest>=0 && timeline.code(latest)!=tc)seek(latest,input);
            else if(tc!=timeline.currentCode)log("Seek requested "+tc+" received "+timeline.currentCode);
        });
}
void Controller::markers(bool clear)
{
    if(!editReady()||!scopeReady()||writing||loading)return;
    auto request=command(clear?'C':'M');
    if(!clear) {
        if(!enabled || !loaded.ok()||loaded.score.marks.isEmpty())return;
        const Grid g{&loaded.score,timeline.rate.fps,ms};
        request+='\t';request+=loaded.sha256.left(32);
        for (const auto &m:loaded.score.marks) {
            request+='\t';request+=QByteArray::number(g.nearest(m.seconds));
            request+=',';request+=QByteArray::number(m.bar);request+=',';
            request+=m.name.left(400).toUtf8().toHex();
        }
    }
    writing=true;syncUi();
    notify(clear?QStringLiteral("正在清除段落标记…"):QStringLiteral("正在添加段落标记…"));
    const auto key=timeline.key;
    bridge->request(request,[this,key,clear,revision=viewRevision](const Reply &r){
        if(revision!=viewRevision || key!=timeline.key || !scopeReady())return;
        writing=false;
        syncUi();
        if(r.error=="changed"){beginBinding();scheduleMetadata(65);return;}
        if(!r.ok()){notify(r.message(),true);refreshTimeline();return;}
        QString s;
        bool issue=false;
        if(clear){
            s=QStringLiteral("已清除 %1 个段落标记。").arg(r.number(0));
            if(r.number(1)){s+=QStringLiteral("未能清除 %1 个。").arg(r.number(1));issue=true;}
        }else{
            s=QStringLiteral("新增 %1 个").arg(r.number(0));
            if(r.number(1))s+=QStringLiteral("，已有 %1 个").arg(r.number(1));
            if(r.number(2))s+=QStringLiteral("，保留冲突位置 %1 个").arg(r.number(2));
            if(r.number(3))s+=QStringLiteral("，写入失败 %1 个").arg(r.number(3));
            if(r.number(4))s+=QStringLiteral("，超出范围 %1 个").arg(r.number(4));
            issue=r.number(2)||r.number(3)||r.number(4);
            s+=QStringLiteral("。");
        }
        notify(s,issue);
        log((clear?"Clear ":"Add ")+QString::fromLatin1(r.data.join('/')));
    });
}
} // namespace tempoaxis
