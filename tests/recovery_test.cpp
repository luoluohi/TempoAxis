#include "controller.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDoubleSpinBox>
#include <QFile>
#include <QGraphicsProxyWidget>
#include <QInputMethodEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cstdio>

using namespace tempoaxis;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"Recovery failure at line %d: %s\n",__LINE__,#v);return 1;}}while(0)
static bool writeFile(QString path,const QByteArray &data){
    QFile f(path);
    return f.open(QIODevice::WriteOnly)&&f.write(data)==data.size();
}
static QByteArray readFile(QString path){
    QFile f(path);
    return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
}
template<typename F> bool until(F condition,int limit=3000){
    QElapsedTimer t;t.start();
    while(!condition() && t.elapsed()<limit)QTest::qWait(20);
    return condition();
}
class UiTiTracksView:public QGraphicsView{
    Q_OBJECT
public:
    UiTiTracksView(){
        setObjectName("AudioTracksView");
        setAlignment(Qt::AlignTop|Qt::AlignLeft);setFrameStyle(0);
        setFixedSize(1180,100);setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setScene(new QGraphicsScene(this));scene()->setSceneRect(0,0,49180,100);
    }
};
class Header:public QGraphicsRectItem{
public:
    explicit Header(int type,QRectF rect):QGraphicsRectItem(rect),kind(type){setPen(Qt::NoPen);}
    int type()const override{return UserType+kind;}
    int kind;
};
class TestScene:public QGraphicsScene{
    Q_OBJECT
public:
    using QGraphicsScene::QGraphicsScene;
signals:
    void ScrubStarted();
    void ScrubEnded(int);
};
class UiTiSequenceView:public QGraphicsView{
    Q_OBJECT
public:
    TestScene *sequence;
    Header *head;
    QGraphicsSimpleTextItem *code;
    UiTiTracksView *track;
    int presses=0,moves=0,releases=0,last=0;
    bool valid=true;
    UiTiSequenceView(QWidget *parent):QGraphicsView(parent){
        setObjectName("m_TiTimelineView");setFrameStyle(0);
        setFixedSize(1440,200);
        sequence=new TestScene(this);setScene(sequence);
        scene()->setSceneRect(0,0,1440,200);setAlignment(Qt::AlignTop|Qt::AlignLeft);
        track=new UiTiTracksView;
        auto *proxy=scene()->addWidget(track);proxy->setPos(260.,41.);
        auto *ruler=new Header(2,{0,0,1180,41});scene()->addItem(ruler);ruler->setPos(260,0);
        head=new Header(1,{-8.5,0,17,180});scene()->addItem(head);head->setPos(260,0);
        code=scene()->addSimpleText("01:00:00:00");code->setPos(65,6);
    }
    void time(int f){
        last=f;
        code->setText(Rate{60,0,60}.format(216000+f));head->setPos(260.+2.*f,0);
    }
    void receive(QMouseEvent *e){
        valid=valid && e->y()>0 && e->y()<20 && e->x()>=260 && e->x()<1440 &&
            e->globalPos()==viewport()->mapToGlobal(e->pos()) &&
            e->windowPos().toPoint()==viewport()->mapTo(window(),e->pos()) &&
            e->modifiers()==Qt::NoModifier;
        time((e->x()-260)/2);e->accept();
    }
    void mousePressEvent(QMouseEvent *e)override{
        ++presses;emit sequence->ScrubStarted();receive(e);
    }
    void mouseMoveEvent(QMouseEvent *e)override{++moves;receive(e);}
    void mouseReleaseEvent(QMouseEvent *e)override{
        ++releases;receive(e);emit sequence->ScrubEnded(last);
    }
};
class TestPlayer:public QWidget{
    Q_OBJECT
public:
    QPushButton *title,*stop,*play,*reverse;
    explicit TestPlayer(QWidget *parent):QWidget(parent){
        setObjectName("widgetEditTimelinePlayer");
        title=new QPushButton("A",this);title->setObjectName("cbboxTitle");
        auto transport=[this](const char *name){
            auto *b=new QPushButton(this);b->setObjectName(name);b->setCheckable(true);return b;
        };
        stop=transport("btnTransportStop");stop->setChecked(true);
        play=transport("btnTransportPlay");reverse=transport("btnTransportReversePlay");
        hide();
    }
    void select(const QString &name){
        title->setText(name);emit CurrentTitleChanged();
    }
signals:
    void CurrentTitleChanged();
    void CurrentTimeCodeChanged(const QString &);
};
class UiMainWindowImp:public QWidget{
    Q_OBJECT
public:
    UiTiSequenceView *view;
    TestPlayer *player;
    UiMainWindowImp(){
        resize(1500,850);setObjectName("UiMainWindow");
        auto *root=new QVBoxLayout(this);
        auto *edit=new QWidget(this);edit->setObjectName("m_pConformPanel");root->addWidget(edit);
        player=new TestPlayer(edit);
        auto *column=new QVBoxLayout(edit);
        auto *panel=new QWidget(edit);panel->setObjectName("widgetEditInspector");column->addWidget(panel);
        auto *group=new QVBoxLayout(panel);
        auto *row=new QWidget(panel);row->setObjectName("frameEditInspectorTabsContainer");group->addWidget(row);
        auto *tabBar=new QHBoxLayout(row);auto *file=new QPushButton("file",row);
        file->setObjectName("btnFile");file->setCheckable(true);file->setChecked(true);tabBar->addWidget(file);
        auto *pages=new QStackedWidget(panel);pages->setObjectName("stackedWidget");
        pages->addWidget(new QWidget);group->addWidget(pages);
        auto *bar=new QWidget(edit);bar->setObjectName("m_EditToolbarTop");
        auto *toolbar=new QHBoxLayout(bar);
        auto *dummy=new QWidget(bar);dummy->setObjectName("frameRightDummy");
        new QHBoxLayout(dummy);toolbar->addWidget(dummy);column->addWidget(bar);
        auto *container=new QWidget(edit);container->setObjectName("frameEditTimelinesContainer");
        column->addWidget(container);
        auto *layout=new QVBoxLayout(container);layout->setContentsMargins(0,0,0,0);
        view=new UiTiSequenceView(container);layout->addWidget(view);
    }
};
int main(int argc,char **argv){
    QTemporaryDir tmp;CHECK(tmp.isValid());
    const auto home=tmp.path();
    CHECK(qputenv("LOCALAPPDATA",home.toLocal8Bit()));
    qputenv("QT_QPA_FONTDIR",qgetenv("WINDIR")+"/Fonts");
    QApplication app(argc,argv);
    CHECK(QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"))==home);
    CHECK(QCoreApplication::applicationDirPath().endsWith("/mock"));
    CHECK(writeFile(home+"/test-only","ok") && writeFile(home+"/Bridge.lua",""));
    const auto cfg=home+"/TempoAxis/Timelines/";CHECK(QDir().mkpath(cfg));
    QByteArray xml=R"(<museScore version="4.70"><Score><Staff id="1"><Measure><voice>
    <RehearsalMark><text>A</text></RehearsalMark><Rest><durationType>measure</durationType></Rest>
    </voice></Measure><Measure/><Measure/><Measure/><Measure/><Measure/></Staff></Score></museScore>)";
    if(app.arguments().contains("--sections"))
        xml.replace("<Measure/><Measure/>","<Measure><voice><RehearsalMark><text>B</text></RehearsalMark>"
            "<Rest><durationType>measure</durationType></Rest></voice></Measure><Measure/>");
    CHECK(writeFile(home+"/fixture.mscx",xml));
    const auto s=loadScore(home+"/fixture.mscx");CHECK(s.ok());
    const auto name=QCryptographicHash::hash("test/timeline",QCryptographicHash::Sha256).toHex();
    const auto settings=cfg+QString::fromLatin1(name)+".json";
    CHECK(writeFile(settings,QJsonDocument(QJsonObject{{"schema",1},{"score",s.path},{"enabled",true},
          {"offsetMs",50.0},{"hash",QString::fromLatin1(s.sha256)}}).toJson()));
    UiMainWindowImp host;host.show();
    Controller ctl(home,&app);
    auto requests=[&]{return readFile(home+"/requests.txt");};
    CHECK(until([&]{return host.findChild<Ruler*>("TempoAxisRuler")!=nullptr;}));
    QPointer<Ruler> ruler=host.findChild<Ruler*>("TempoAxisRuler");
    QPointer<BarEdit> edit=host.findChild<BarEdit*>("TempoAxisBarEdit");
    auto *toggle=host.findChild<QAbstractButton*>("TempoAxisMode");
    auto *button=host.findChild<QAbstractButton*>("TempoAxisImport");
    auto *offset=host.findChild<QDoubleSpinBox*>("TempoAxisOffset");
    auto *status=host.findChild<QLabel*>("TempoAxisStatus");
    CHECK(ruler && edit && toggle && button && offset && status);
    CHECK(host.findChildren<QLineEdit*>("TempoAxisBarEdit").size()==1);
    CHECK(edit->parentWidget()==ruler && edit==ruler->editor());
    auto *spacer=host.findChild<QWidget*>("frameRightDummy");
    CHECK(spacer && !spacer->findChild<QLineEdit*>() && spacer->minimumWidth()==0);
    CHECK(toggle->isEnabled() && toggle->isChecked() && ruler->isVisible());
    CHECK(requests()=="I");
    const auto before=readFile(settings);
    auto *view=host.view;
    if(app.arguments().contains("--editor")){
        auto *player=host.player;
        host.activateWindow();QTest::qWait(80);
        auto displayFrame=[&](int f){
            view->time(f);emit player->CurrentTimeCodeChanged(view->code->text());
            QApplication::processEvents();
        };
        auto inert=[&]{
            return edit && edit->isVisible() && edit->isReadOnly() && !edit->hasFocus() &&
                !edit->hasSelectedText() && edit->focusPolicy()==Qt::NoFocus &&
                edit->cursor().shape()==Qt::ArrowCursor;
        };
        auto checkClicks=[&]{
            const auto saved=edit->text();
            QTest::mouseClick(edit,Qt::LeftButton);
            QTest::mouseDClick(edit,Qt::LeftButton);
            QTest::mouseRelease(edit,Qt::LeftButton);
            QTest::mouseClick(ruler,Qt::LeftButton,Qt::NoModifier,{8,12});
            edit->setFocus(Qt::OtherFocusReason);
            QInputMethodEvent ime;ime.setCommitString("42");
            QApplication::sendEvent(edit,&ime);
            QTest::keyClicks(edit,"3.2");QTest::keyClick(edit,Qt::Key_Return);
            QApplication::processEvents();
            return inert() && saved==edit->text() && requests()=="I";
        };
        displayFrame(5);
        CHECK(edit->text()==QStringLiteral("001丨01") && !edit->isReadOnly());
        QTest::mouseClick(edit,Qt::LeftButton);
        CHECK(edit->hasFocus() && edit->hasSelectedText());
        QTest::keyClicks(edit,"2.3");CHECK(edit->text()=="2.3");
        player->stop->setChecked(false);player->play->setChecked(true);
        CHECK(inert() && edit->text()==QStringLiteral("001丨01") && checkClicks());
        displayFrame(130);CHECK(edit->text()==QStringLiteral("002丨01"));
        player->play->setChecked(false);player->reverse->setChecked(true);
        CHECK(checkClicks());displayFrame(5);CHECK(edit->text()==QStringLiteral("001丨01"));
        // A stop button alone is insufficient if reverse play still owns transport.
        player->stop->setChecked(true);CHECK(checkClicks());
        player->reverse->setChecked(false);
        QTest::mouseClick(ruler,Qt::LeftButton,Qt::NoModifier,{8,12});
        CHECK(edit->hasFocus() && edit->hasSelectedText());
        QTest::keyClicks(edit,"5");
        // Some keyboard or external transport updates suppress toggled signals.
        player->stop->blockSignals(true);player->play->blockSignals(true);
        player->stop->setChecked(false);player->play->setChecked(true);
        displayFrame(6); // Same beat. No display text update should be needed.
        CHECK(inert() && edit->text()==QStringLiteral("001丨01") && checkClicks());
        player->play->setChecked(false);player->stop->setChecked(true);
        QTest::mouseClick(edit,Qt::LeftButton);
        CHECK(!edit->isReadOnly() && edit->hasFocus() && edit->hasSelectedText());
        player->play->setChecked(true);
        CHECK(checkClicks()); // Guard even before the next native timecode.
        player->play->blockSignals(false);player->stop->blockSignals(false);
        player->play->setChecked(false);
        QTest::mouseClick(edit,Qt::LeftButton);QTest::keyClicks(edit,"2");
        QTest::keyClick(edit,Qt::Key_Return);
        // Change state twice before the deferred Enter callback gets a turn.
        player->stop->setChecked(false);player->stop->setChecked(true);
        QTest::qWait(200);
        CHECK(requests()=="I" && !edit->hasFocus() && !edit->isReadOnly());
        CHECK(writeFile(home+"/hold-jump","yes"));
        QTest::mouseClick(edit,Qt::LeftButton);
        QTest::keyClicks(edit,"2.1");QTest::keyClick(edit,Qt::Key_Return);
        CHECK(until([&]{return requests()=="IJ";}));
        QTest::mouseClick(edit,Qt::LeftButton);
        QTest::keyClicks(edit,"4.1");QTest::keyClick(edit,Qt::Key_Return);
        QTest::qWait(35);
        player->stop->setChecked(false);player->reverse->setChecked(true);
        displayFrame(140);
        player->reverse->setChecked(false);player->stop->setChecked(true);
        CHECK(QFile::remove(home+"/hold-jump"));
        QTest::qWait(250);
        CHECK(!edit->hasFocus() && readFile(settings)==before && requests()=="IJ");
        // The next deliberate, paused edit remains usable.
        QTest::mouseClick(ruler,Qt::LeftButton,Qt::NoModifier,{10,8});
        QTest::keyClicks(edit,"3:1");QTest::keyClick(edit,Qt::Key_Return);
        CHECK(until([&]{return requests()=="IJJ";}));
        QTest::qWait(100);
        CHECK(requests()=="IJJ" && !edit->hasFocus() && !edit->isReadOnly());
        ctl.detach();puts("Playback editor: live clock, blocked focus and entry, no queued jump, pause and edit passed");
        return 0;
    }
    if(app.arguments().contains("--sections")){
        auto *rows=host.findChild<QTreeWidget*>("TempoAxisSections");
        auto *modeTab=host.findChild<QAbstractButton*>("TempoAxisScoreTab");
        auto *player=host.player;
        CHECK(rows && modeTab && rows->topLevelItemCount()>=2);
        modeTab->click();
        auto displayFrame=[&](int f){
            view->time(f);emit player->CurrentTimeCodeChanged(view->code->text());
            QApplication::processEvents();
        };
        displayFrame(5);
        auto *a=rows->topLevelItem(0),*b=rows->topLevelItem(1);
        auto *area=rows->viewport();
        CHECK(area->isVisible() && rows->isEnabled() && rows->currentItem()==a);
        const auto box=rows->visualItemRect(b);
        const auto at=QPoint(32,box.center().y());
        CHECK(area->rect().contains(at) && rows->itemAt(at)==b && area->hasMouseTracking());
        player->stop->setChecked(false);player->play->setChecked(true);
        QMouseEvent hoverMove(QEvent::MouseMove,at,area->mapToGlobal(at),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(area,&hoverMove);
        QHoverEvent hoverEvent(QEvent::HoverMove,at,QPoint(-1,-1));
        QApplication::sendEvent(area,&hoverEvent);
        QTest::qWait(50);
        const auto hover=area->grab().toImage();
        CHECK(hover.pixelColor(at.x()+35,at.y())==QColor(56,57,62));
        for(auto *dir:{player->play,player->reverse}){
            player->play->setChecked(false);dir->setChecked(true);
            for(int col=0;col<3;++col){
                const QPoint point(rows->columnViewportPosition(col)+16,at.y());
                QTest::mouseClick(area,Qt::LeftButton,Qt::NoModifier,point);
                QTest::mouseDClick(area,Qt::LeftButton,Qt::NoModifier,point);
                QTest::mouseRelease(area,Qt::LeftButton,Qt::NoModifier,point);
                CHECK(rows->currentItem()==a && !b->isSelected());
            }
            dir->setChecked(false);
        }
        // Unknown transport state, playback to pause, pause to playback
        // and playback starting and stopping between press and release.
        QTest::mouseClick(area,Qt::LeftButton,Qt::NoModifier,at);
        QTest::mousePress(area,Qt::LeftButton,Qt::NoModifier,at);
        player->stop->setChecked(true);
        QTest::mouseRelease(area,Qt::LeftButton,Qt::NoModifier,at);
        for(int i=0;i<2;++i){
            QTest::mousePress(area,Qt::LeftButton,Qt::NoModifier,at);
            player->stop->setChecked(false);
            if(i)player->stop->setChecked(true);
            QTest::mouseRelease(area,Qt::LeftButton,Qt::NoModifier,at);
            player->stop->setChecked(true);
        }
        // Some hosts update their transport buttons with signals blocked.
        QTest::mousePress(area,Qt::LeftButton,Qt::NoModifier,at);
        player->stop->blockSignals(true);
        player->stop->setChecked(false);displayFrame(8);
        player->stop->setChecked(true);player->stop->blockSignals(false);
        QTest::mouseRelease(area,Qt::LeftButton,Qt::NoModifier,at);
        player->stop->setChecked(false);
        displayFrame(150);
        CHECK(rows->currentItem()==b);
        displayFrame(5);
        player->stop->setChecked(true);
        QTest::qWait(250);
        CHECK(requests()=="I" && rows->currentItem()==a && !b->isSelected());
        QTest::mouseClick(area,Qt::LeftButton,Qt::NoModifier,at);
        CHECK(until([&]{return requests()=="IJ";}));
        QTest::qWait(120);
        CHECK(requests()=="IJ" && readFile(settings)==before);
        ctl.detach();puts("Playback sections: hover, forward, reverse, transitions, no deferred seek, stopped click passed");
        return 0;
    }
    if(app.arguments().contains("--isolation")){
        auto *file=host.findChild<QLabel*>("TempoAxisFile");
        auto *rows=host.findChild<QTreeWidget*>("TempoAxisSections");
        auto *modeTab=host.findChild<QAbstractButton*>("TempoAxisScoreTab");
        CHECK(file && rows && modeTab && edit->text()==QStringLiteral("—丨—"));
        view->time(4);
        emit host.player->CurrentTimeCodeChanged(view->code->text());
        CHECK(edit->text()==QStringLiteral("001丨01"));
        modeTab->click();
        const auto other=cfg+QString::fromLatin1(QCryptographicHash::hash("test/other",QCryptographicHash::Sha256).toHex())+".json";
        auto second=QJsonDocument::fromJson(before).object();
        second["enabled"]=false;second["offsetMs"]=1250.0;
        CHECK(writeFile(other,QJsonDocument(second).toJson()));
        const auto otherBefore=readFile(other);
        auto cleared=[&]{return !toggle->isEnabled() && !toggle->isChecked() &&
            offset->value()==0 && rows->topLevelItemCount()==0 && file->toolTip().isEmpty() &&
            (!ruler || !ruler->isVisible());};
        auto bound=[&](bool on,double value){
            return toggle->isEnabled() && toggle->isChecked()==on &&
              std::abs(offset->value()-value)<.01 && rows->topLevelItemCount()==1 &&
              host.findChildren<QLineEdit*>("TempoAxisBarEdit").size()==(on?1:0);
        };
        CHECK(bound(true,50.0));
        const auto persisted=readFile(settings);
        // Two timelines in the same view, same score and frame rate. The
        // viewer switches first. Several API responses may still agree on A.
        host.player->select("B");CHECK(cleared());
        CHECK(until([&]{return requests().size()>=3;}));
        QTest::qWait(1450);
        CHECK(cleared());
        CHECK(writeFile(home+"/other","yes"));
        CHECK(until([&]{return bound(false,1250.0);}));
        CHECK(readFile(settings)==persisted && readFile(other)==otherBefore);
        toggle->click();
        offset->setValue(-145.2);
        CHECK(bound(true,-145.2) && readFile(settings)==persisted);
        const auto changed=readFile(other);CHECK(changed!=otherBefore);
        // No visible name change, but a new tab signal. A delayed B result
        // must not attach to A after the second switch.
        CHECK(writeFile(home+"/delay","yes"));
        CHECK(QMetaObject::invokeMethod(&ctl,"timelineChanged",Qt::DirectConnection));
        CHECK(cleared());
        CHECK(until([&]{return QFile::exists(home+"/captured");}));
        CHECK(QFile::remove(home+"/delay") && QFile::remove(home+"/other"));
        host.player->select("A");CHECK(cleared());
        CHECK(until([&]{return bound(true,50.0);}));
        CHECK(readFile(other)==changed && readFile(settings)==persisted);
        // Edit a parameter while the original timeline is visible. A title
        // change with no signal must still prevent writing to that timeline.
        host.player->title->setText("Empty");
        CHECK(writeFile(home+"/blank","yes"));offset->setValue(380.5);
        CHECK(cleared() && readFile(settings)==persisted);
        CHECK(until([&]{return toggle->isEnabled() && !toggle->isChecked();}));
        CHECK(offset->value()==0 && !offset->isEnabled() && rows->topLevelItemCount()==0);
        CHECK(!host.findChild<BarEdit*>("TempoAxisBarEdit") && file->toolTip().isEmpty());
        CHECK(QFile::remove(home+"/blank") && writeFile(home+"/foreign","yes"));
        // A different project may reuse a timeline ID and title.
        host.player->select("A");CHECK(cleared());
        CHECK(until([&]{return toggle->isEnabled();}));
        CHECK(!toggle->isChecked() && offset->value()==0 && file->toolTip().isEmpty());
        CHECK(QFile::remove(home+"/foreign"));
        for(int i=0;i<5;++i){
            CHECK(writeFile(home+"/other","yes"));
            host.player->select("B");CHECK(cleared());
            CHECK(until([&]{return bound(true,-145.2);}));
            CHECK(QFile::remove(home+"/other"));
            host.player->select("A");CHECK(cleared());
            CHECK(until([&]{return bound(true,50.0);}));
        }
        CHECK(QDir(cfg).entryList({"*.json"},QDir::Files).size()==2);
        CHECK(readFile(settings)==persisted && readFile(other)==changed);
        auto count=requests().size();
        for(int i=0;i<100;++i)host.player->select("A");
        QTest::qWait(350);CHECK(requests().size()==count);
        // Renaming a timeline cannot lose the score or create another key.
        CHECK(writeFile(home+"/renamed","yes"));
        host.player->select("Renamed");CHECK(cleared());
        CHECK(until([&]{return bound(true,50.0);}));
        CHECK(readFile(settings)==persisted);
        // An unavailable/partial settings file is different from no file.
        // Hold the controls until the original snapshot becomes readable.
        CHECK(writeFile(other,"{") && writeFile(home+"/other","yes"));
        host.player->select("B");CHECK(cleared());
        CHECK(until([&]{return status->text().contains(QStringLiteral("重试读取"));}));
        CHECK(!toggle->isEnabled() && !button->isEnabled() && file->toolTip().isEmpty());
        CHECK(writeFile(other,changed));
        CHECK(until([&]{return bound(true,-145.2);}));
        // A retry for a different view must not change the current controls.
        CHECK(writeFile(settings,"{") && QFile::remove(home+"/other"));
        host.player->select("Renamed");CHECK(cleared());
        CHECK(until([&]{return status->text().contains(QStringLiteral("重试读取"));}));
        CHECK(writeFile(settings,persisted) && writeFile(home+"/other","yes"));
        host.player->select("B");CHECK(cleared());
        CHECK(until([&]{return bound(true,-145.2);}));
        QTest::qWait(400);
        CHECK(bound(true,-145.2) && readFile(settings)==persisted && readFile(other)==changed);
        CHECK(QDir(cfg).entryList({"*.json"},QDir::Files).size()==2);
        ctl.detach();puts("Independent timeline settings, rapid switches, stale replies and project isolation passed");
        return 0;
    }
    if(app.arguments().contains("--align")){
        auto *anchor=host.findChild<QAbstractButton*>("TempoAxisAlign");
        CHECK(anchor && anchor->isEnabled());
        toggle->click();
        CHECK(!toggle->isChecked() && !ruler && !edit && anchor->isEnabled());
        view->time(143);
        anchor->click();
        const auto savedOffset=[&](){return QJsonDocument::fromJson(readFile(settings)).object()["offsetMs"].toDouble();};
        CHECK(std::abs(savedOffset()-143000./60)<0.0001);
        CHECK(std::abs(offset->value()-2383.3)<0.01);
        view->time(317);
        anchor->click();
        CHECK(std::abs(savedOffset()-317000./60)<0.0001);
        const auto exact=readFile(settings);
        // Never write a cached or fabricated timecode when the header is gone.
        auto *label=view->scene()->addSimpleText("01:00:03:58");
        label->setPos(400,6);
        view->code->setVisible(false);
        anchor->click();CHECK(readFile(settings)==exact);
        view->code->setVisible(true);
        view->time(7);
        label->setPos(70,6);
        anchor->click();CHECK(readFile(settings)==exact);
        label->setPos(400,6);
        view->code->setText("not a clock");
        anchor->click();CHECK(readFile(settings)==exact);
        view->time(24000);
        anchor->click();CHECK(readFile(settings)==exact);
        delete label;
        view->time(7);
        toggle->click();
        CHECK(toggle->isChecked() && host.findChild<Ruler*>("TempoAxisRuler"));
        CHECK(host.findChildren<QLineEdit*>("TempoAxisBarEdit").size()==1);
        CHECK(!spacer->findChild<QLineEdit*>() && spacer->minimumWidth()==0);
        anchor->click();CHECK(std::abs(savedOffset()-7000./60)<0.0001);
        QTest::qWait(150);
        CHECK(requests()=="I");
        ctl.detach();puts("Alignment reads the current native header in both modes, no script polling");
        return 0;
    }
    ruler->sync();
    const auto m=ruler->projection();CHECK(m.scale==2. && m.left>=260);
    // One native press/release per drag, with no scripting calls for movement.
    int intended=0;
    QElapsedTimer t;t.start();
    const int n=2000;
    QTest::mousePress(ruler,Qt::LeftButton,Qt::ShiftModifier,{qRound(m.left)+6,2});
    for(int i=0;i<n;++i) {
        intended=50+i%450;
        QMouseEvent movement(QEvent::MouseMove,QPointF(m.x(intended),i%30),Qt::NoButton,Qt::LeftButton,Qt::ShiftModifier);
        QApplication::sendEvent(ruler,&movement);
    }
    QTest::mouseRelease(ruler,Qt::LeftButton,Qt::ShiftModifier,{qRound(m.x(intended)),42});
    printf("Native gesture: %d moves in %.3f ms\n",n,t.nsecsElapsed()/1.e6);
    QTest::qWait(130);
    CHECK(view->valid && view->presses==1 && view->moves==n && view->releases==1 && view->last==intended);
    CHECK(requests()=="I" && ruler->projection().frame==intended);
    // Real watchdog, real helper process, actual 10-second request timeout.
    CHECK(writeFile(home+"/stall","yes"));
    CHECK(QMetaObject::invokeMethod(&ctl,"queueMetadata",Qt::DirectConnection));
    CHECK(until([&]{return requests()=="II";},4500));
    CHECK(QFile::remove(home+"/stall"));
    t.restart();int frames=0;
    while(t.elapsed()<14100) {
        const int f=frames%510;view->time(f);
        CHECK(QMetaObject::invokeMethod(ruler,"nativeTime",Qt::DirectConnection,Q_ARG(QString,view->code->text())));
        QTest::qWait(15);++frames;
        CHECK(ruler && ruler->isVisible() && edit && edit->isVisible());
        CHECK(toggle->isEnabled() && toggle->isChecked() && button->isEnabled());
        CHECK(!status->text().contains(QStringLiteral("超时")));
    }
    CHECK(requests()=="II" && readFile(home+"/TempoAxis/TempoAxis.log").contains("Metadata deferred timeout"));
    CHECK(readFile(settings)==before && std::abs(offset->value()-50.0)<.1);
    CHECK(until([&]{return requests()=="III";},3600));
    QTest::qWait(120);
    CHECK(ruler && ruler->isVisible() && edit && edit->isVisible());
    printf("Simulated %d frame updates, no polls during playback, same controls after watchdog and recovery\n",frames);
    // A confirmed timeline change must still clear the old controls and state.
    CHECK(writeFile(home+"/other","yes"));
    CHECK(QMetaObject::invokeMethod(&ctl,"timelineChanged",Qt::DirectConnection));
    CHECK(until([&]{return !ruler && !edit && !toggle->isChecked();}));
    CHECK(requests()=="IIIII" && readFile(settings)==before);
    ctl.detach();puts("Timeout recovery and project isolation passed");
    return 0;
}
#include "recovery_test.moc"
