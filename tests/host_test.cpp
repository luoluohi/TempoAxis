#include "ruler.h"
#include "widgets.h"
#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QFontDatabase>
#include <QDir>
#include <QGraphicsProxyWidget>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTest>
#include <QTreeWidget>
#include <algorithm>
#include <cstdio>
using namespace tempoaxis;

#define CHECK(expr) do{if(!(expr)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expr);return false;}}while(0)

// An offscreen Qt host with the same public widget shapes as the Edit page.
// No Resolve processes, project files or user input are used by these tests.
class UiTiTracksView : public QGraphicsView {
    Q_OBJECT
public:
    explicit UiTiTracksView(QGraphicsScene *s):QGraphicsView(s){
        setObjectName("AudioTracksView");setFrameStyle(0);
        setAlignment(Qt::AlignLeft|Qt::AlignTop);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFixedSize(1180,150);
    }
};
class UiTiClipContainer : public QGraphicsObject {
    Q_OBJECT
public:
    QRectF boundingRect()const override {return {0,0,w,60};}
    void paint(QPainter*,const QStyleOptionGraphicsItem*,QWidget*)override {}
    void setWidth(double width){prepareGeometryChange();w=width;}
private:
    double w=48000.;
};
class NativeItem : public QGraphicsRectItem {
public:
    NativeItem(int id,QRectF r):QGraphicsRectItem(r),id(id){setPen(Qt::NoPen);}
    int type()const override {return QGraphicsItem::UserType+id;}
    int id;
};
class ScaleWidget : public QWidget {
    Q_OBJECT
public:
    using QWidget::QWidget;
signals:
    void ScaleChanged(double,bool);
};
static Timeline reference(){
    return {"fixture",Rate::from("60",false),216000,24000,216000,"01:00:00:00"};
}
static Score makeScore(int count=200){
    Score score;
    for(int i=0;i<count;++i) {
        Bar b{i+1,i*2.,(i+1)*2.,{}};
        for(int k=0;k<4;++k)b.beats.push_back({b.seconds+k*0.5,k+1});
        score.bars.push_back(b);
        if(i%16==0)score.marks.push_back({QString('A'+i/16),b.seconds,i+1});
    }
    score.duration=count*2.;
    return score;
}
static void flush(){QApplication::processEvents();QApplication::processEvents();}
static bool rulerTest(){
    auto t=reference();auto score=makeScore();
    QGraphicsScene clips,scene;
    QWidget host;host.resize(1440,320);
    auto *box=new QVBoxLayout(&host);box->setContentsMargins(0,0,0,0);box->setSpacing(0);
    ScaleWidget zoom(&host);
    zoom.setObjectName("m_EditToolbarTop");zoom.hide();
    scene.setSceneRect(0,0,1440,290);
    auto*view=new QGraphicsView(&scene,&host);
    view->setFrameStyle(0);view->setAlignment(Qt::AlignTop|Qt::AlignLeft);
    box->addWidget(view);
    auto *track=new UiTiTracksView(&clips);
    auto *container=new UiTiClipContainer;
    clips.addItem(container);clips.setSceneRect(0,0,49180,150);
    auto *proxy=scene.addWidget(track);
    proxy->setPos(260.,41.);
    auto *head=new NativeItem(1,{-8.5,0,17,200});scene.addItem(head);
    head->setPos(260,0);
    auto *native=new NativeItem(2,{0,0,1180,41});scene.addItem(native);native->setPos(260,0);
    auto *code=scene.addSimpleText(t.code(0));code->setPos(65,6);
    auto *r=new Ruler(view);box->insertWidget(0,r);
    QVector<qint64> seeks;int selected=-99,beat=-1;
    r->jump=[&](qint64 frame){seeks.append(frame);};
    r->changed=[&](int bar,int note,qint64){
        selected=bar;beat=note;r->editor()->display(bar<0?-1:score.bars[bar].number,note);
    };
    r->configure(t,&score,0);host.show();flush();r->sync();
    CHECK(view->y()==30 && r->height()==30 && r->width()==1440);
    CHECK(r->projection().valid() && r->projection().scale==2 && r->projection().left==260);
    CHECK(r->projection().width==1180 && selected==0 && beat==1);
    auto click=[&](int x,int y,Qt::KeyboardModifiers mods=Qt::NoModifier){
        QTest::mouseClick(r,Qt::LeftButton,mods,{x,y},0);
    };
    auto *inlineEdit=r->editor();
    CHECK(inlineEdit && inlineEdit->parentWidget()==r && inlineEdit->isVisible());
    CHECK(inlineEdit->text()==QStringLiteral("001丨01"));
    CHECK(inlineEdit->text().size()==6 && inlineEdit->text().at(3).unicode()==0x4e28);
    CHECK(inlineEdit->x()*2+inlineEdit->width()==260);
    CHECK(inlineEdit->y()*2+inlineEdit->height()==30);
    click(40,20);CHECK(inlineEdit->hasFocus() && inlineEdit->hasSelectedText() && seeks.isEmpty());
    QTest::keyClick(inlineEdit,Qt::Key_Escape);
    CHECK(!inlineEdit->hasFocus());
    QTest::mouseClick(inlineEdit,Qt::LeftButton);
    CHECK(inlineEdit->selectedText()==QStringLiteral("001丨01"));
    QTest::keyClicks(inlineEdit,"17.3#2");CHECK(inlineEdit->text()=="17.3#2");
    QTest::keyClick(inlineEdit,Qt::Key_Escape);
    CHECK(inlineEdit->text()==QStringLiteral("001丨01"));
    for(int y=0;y<r->height();++y){
        click(500,y);CHECK(seeks.back()==120);
        click(533,y);CHECK(seeks.back()==137);
    }
    CHECK(seeks.size()==60);
    click(505,4);CHECK(seeks.back()==120);
    click(505,4,Qt::ShiftModifier);CHECK(seeks.back()==123);
    click(1438,26);CHECK(seeks.back()==589);
    // Click the right half of the text, away from its tick.
    click(510,19);CHECK(seeks.back()==120);
    click(510,19,Qt::ShiftModifier);CHECK(seeks.back()==125);
    // A drag crossing the neighbouring frame ruler still delivers the release.
    seeks.clear();QTest::mousePress(r,Qt::LeftButton,Qt::NoModifier,{500,4});
    QMouseEvent movement(QEvent::MouseMove,QPointF(620,14),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(r,&movement);
    QTest::mouseRelease(r,Qt::LeftButton,Qt::NoModifier,{740,42});
    CHECK(seeks==QVector<qint64>({240})); // unknown host: one fallback, on release
    code->setText(t.code(630));head->setPos(1520,0);
    track->horizontalScrollBar()->setValue(920);flush();r->sync();
    CHECK(selected==5 && beat==2 && r->projection().offset==920);
    CHECK(inlineEdit->text()==QStringLiteral("006丨02"));
    CHECK(r->projection().x(630)==600);
    click(600,20);CHECK(seeks.back()==630);

    for(int pass=0;pass<32;++pass){
        for(double scale:{0.0625,0.125,0.5,1.,1.375,2.,8.,16.,32.}){
            container->setWidth(t.frames*scale);clips.setSceneRect(0,0,t.frames*scale+1180,150);
            track->horizontalScrollBar()->setValue(int(480*scale));
            emit zoom.ScaleChanged(scale,false);
            head->setPos(260+150*scale,0);
            // No event loop timer should be needed to use the new projection.
            QEvent query(QEvent::UpdateRequest);
            QApplication::sendEvent(&host,&query);
            const auto p=r->projection();
            CHECK(std::abs(p.scale-scale)<1e-8);
            CHECK(p.offset==480*scale && p.left==260);
            CHECK(std::abs(p.x(630)-p.playhead)<1e-6);
            const int px=qRound(p.x(490));
            click(px,3,Qt::ShiftModifier);
            CHECK(seeks.back()==std::llround(p.frameAt(px)));
        }
    }

    // Resolve pads the track scene to two viewport widths below fit. The
    // scrollbar maximum then remains constant even when the zoom changes.
    clips.setSceneRect(0,0,2*1180,150);
    track->horizontalScrollBar()->setValue(0);
    code->setText(t.code(7200));
    auto updateHost=[&]{
        QEvent tick(QEvent::UpdateRequest);
        QApplication::sendEvent(&host,&tick);
    };
    for(double scale:{.04477,.0306,.020625,.043,.0306}){
        container->setWidth(t.frames*scale);
        head->setPos(260+std::round(7200*scale),0);
        updateHost();
        const auto p=r->projection();
        CHECK(track->horizontalScrollBar()->maximum()==1180);
        CHECK(std::abs(p.scale-scale)<1.e-10);
        CHECK(std::abs(p.x(7200)-p.playhead)<=.50001);
        const int px=qRound(p.x(7200));
        click(px,2,Qt::ShiftModifier);
        CHECK(seeks.back()==qRound64((px-260)/scale));
        // Digit hit boxes must already be correct before the subsequent paint.
        const int label=qRound(p.x(32*120)+5);
        click(label+6,19);CHECK(seeks.back()==32*120);
    }
    // Playback after the last zoom must not project the head back to an old scale.
    const auto nextCode=t.code(7246);
    CHECK(QMetaObject::invokeMethod(r,"nativeTime",Qt::DirectConnection,Q_ARG(QString,nextCode)));
    CHECK(std::abs(r->projection().playhead-(260+7246*.0306))<1.e-6);
    // The clip gets the new geometry a turn earlier than the playhead.
    container->setWidth(t.frames*.0402);updateHost();
    head->setPos(260+std::round(7200*.0402),0);flush();
    CHECK(std::abs(r->projection().scale-.0402)<1.e-10);
    CHECK(std::abs(r->projection().x(7200)-r->projection().playhead)<=.50001);
    // A trim with no playhead movement must not behave as a zoom.
    container->setWidth((t.frames-1900)*.0402);updateHost();flush();
    CHECK(std::abs(r->projection().scale-.0402)<1.e-10);
    // Three-digit SMPTE frame field and a chart shrunk to a few pixels.
    Timeline high{"120fps",Rate::from("120",false),432000,36000,432000,"01:00:20:000"};
    CHECK(high.relative(high.currentCode)==2400);
    code->setText(high.currentCode);
    for(int j=0;j<225;++j){
        const double pixels=26.5+((j*371)%1124);
        container->setWidth(pixels);
        head->setPos(260+std::round(2400.*pixels/high.frames),0);
        if(!j)r->configure(high,&score,25.0);
        updateHost();
        const auto p=r->projection();
        CHECK(std::abs(p.scale*high.frames-pixels)<1.e-6);
        CHECK(p.frame==2400 && std::abs(p.x(2400)-p.playhead)<=.50001);
        const auto at=qRound(p.x(21600.));
        click(at,j%30,Qt::ShiftModifier);
        CHECK(seeks.back()==qRound64((at-260)*high.frames/pixels));
    }
    puts("Overview: padded scrollbar, delayed head, trim, 225 unsignalled 120 fps zooms passed");
    code->setText(t.code(630));head->setPos(260+std::round(630*.03623),0);
    r->configure(t,&score,0);
    // Fit-to-view changes can originate outside the slider.
    container->setWidth(t.frames*0.03623);clips.setSceneRect(0,0,t.frames*0.03623+1180,150);
    track->horizontalScrollBar()->setValue(0);r->sync();
    CHECK(std::abs(r->projection().scale-0.03623)<1e-8);
    click(1438,19);CHECK(seeks.back()==23999);
    // The first beat can be outside the timeline when an audio clip is trimmed.
    r->configure(t,&score,-10.);click(260,1);CHECK(seeks.back()>=0);
    // View rebuilds invalidate all the old clip and proxy pointers.
    delete container;delete proxy;r->sync();flush();
    CHECK(!r->bindTracks());delete r;flush();
    return true;
}
static bool inspectorTest(){
    QWidget host;host.resize(420,530);
    auto *box=new QVBoxLayout(&host);box->setContentsMargins(0,0,0,0);
    auto *tabs=new QWidget(&host);tabs->setFixedHeight(53);
    auto *row=new QHBoxLayout(tabs);row->setContentsMargins(0,0,0,0);
    QButtonGroup buttons;
    auto *stack=new QStackedWidget(&host);
    for(int i=0;i<6;++i) {
        auto *b=new QPushButton(QString::number(i),tabs);
        b->setObjectName(i==5?"btnFile":QString("native%1").arg(i));
        b->setMinimumWidth(64);b->setCheckable(true);
        row->addWidget(b);buttons.addButton(b,i);
        stack->addWidget(new QWidget);
    }
    buttons.button(1)->setChecked(true);stack->setCurrentIndex(1);
    box->addWidget(tabs);box->addWidget(stack,1);
    host.show();flush();
    auto *ctl=new Inspector(tabs,stack,&host);
    auto *scoreBtn=tabs->findChild<QAbstractButton*>("TempoAxisScoreTab");
    auto *panel=host.findChild<QScrollArea*>("TempoAxisPage");
    CHECK(ctl->intact() && panel && scoreBtn && row->indexOf(scoreBtn)==6);
    int imported=0,added=0,cleared=0,toggled=0;ctl->import=[&](){++imported;};
    ctl->addMarkers=[&](){++added;};ctl->clearMarkers=[&](){++cleared;};
    ctl->toggle=[&](bool on){if(on)++toggled;};
    ctl->state(true,false,false,false,false);
    scoreBtn->click();flush();
    CHECK(panel->isVisible() && panel->geometry()==stack->geometry());
    CHECK(buttons.checkedButton()==buttons.button(1) && stack->currentIndex()==1 && stack->count()==6);
    host.findChild<QPushButton*>("TempoAxisImport")->click();
    auto score=makeScore();
    ctl->setScore(&score,"fixture.mscz",reference(),0);
    ctl->state(true,true,false,false,false);
    auto *mode=host.findChild<QAbstractButton*>("TempoAxisMode");
    mode->click();ctl->state(true,true,true,false,false);flush();
    host.findChild<QPushButton*>("TempoAxisAdd")->click();
    host.findChild<QPushButton*>("TempoAxisClear")->click();
    CHECK(imported==1 && added==1 && cleared==1 && toggled==1);
    ctl->highlight(2);
    auto *tree=host.findChild<QTreeWidget*>("TempoAxisSections");
    CHECK(tree->currentItem()==tree->topLevelItem(2));
    host.resize(510,380);flush();CHECK(panel->geometry()==stack->geometry());
    for(int i=0;i<60;++i){
        buttons.button(i%6)->click();flush();CHECK(!ctl->active());
        stack->setCurrentIndex(i%6);
        scoreBtn->click();flush();
        CHECK(ctl->active() && stack->count()==6 && stack->currentIndex()==i%6);
        CHECK(buttons.checkedButton() && buttons.checkedId()==i%6);
    }
    delete ctl;
    CHECK(row->count()==6 && buttons.button(1)->minimumWidth()==64 && stack->count()==6);
    auto *edit=new BarEdit(&host);box->addWidget(edit);edit->show();flush();
    QString submitted;edit->submit=[&](QString s){submitted=s;edit->clearFocus();};
    edit->display(80,2);CHECK(edit->text()==QStringLiteral("080丨02"));
    edit->setFocus();edit->selectAll();
    QTest::keyClicks(edit,"36");edit->display(22,3);
    CHECK(edit->text()=="36");QTest::keyClick(edit,Qt::Key_Return);
    CHECK(submitted=="36" && edit->text()==QStringLiteral("022丨03"));
    edit->setFocus();edit->selectAll();QTest::keyClicks(edit,"12.3");
    QTest::keyClick(edit,Qt::Key_Escape);CHECK(edit->text()==QStringLiteral("022丨03") && submitted=="36");
    edit->display(-1,0);CHECK(edit->text()==QStringLiteral("—丨—"));
    edit->display(0,1);CHECK(edit->text()==QStringLiteral("000丨01"));
    return true;
}
static bool drawingTest(){
    auto score=makeScore(2500);Grid grid{&score,60,25.0};
    Projection p{260,1660,0,1,980,720};
    QImage out(1920,30,QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&out);QVector<Ruler::LabelHit> hits;
    painter.setFont(QApplication::font());
    // Also assert that a real font engine produced glyphs, not just tick marks.
    Ruler::draw(painter,out.rect(),p,grid,1,&hits);
    CHECK(!hits.isEmpty() && painter.fontMetrics().horizontalAdvance("123")>12);
    BarEdit counter(nullptr);counter.display(80,2);
    counter.render(&painter,counter.pos());
    int ink=0;
    for(int y=2;y<28;++y)for(int x=55;x<205;++x)
        if(qRed(out.pixel(x,y))>140)++ink;
    CHECK(ink>20);

    for(int i=0;i<1020;++i){
        p.scale=std::ldexp(1.,i%12-7);p.offset=i*79*p.scale;
        p.frame=qRound64(p.frameAt(p.playhead));
        Ruler::draw(painter,out.rect(),p,grid,1,&hits);
        CHECK(hits.size()<65);
    }
    return true;
}
int main(int argc,char **argv){
    const auto fontDir=qEnvironmentVariable("WINDIR")+"/Fonts";
    if(!qEnvironmentVariableIsSet("QT_QPA_FONTDIR") && QDir(fontDir).exists())
        qputenv("QT_QPA_FONTDIR",fontDir.toLocal8Bit());
    QApplication app(argc,argv);
    if(QFontDatabase().families().contains("Segoe UI"))app.setFont(QFont("Segoe UI",10));
    if(!rulerTest()||!inspectorTest()||!drawingTest())return 1;
    puts("all UI contracts passed");
    return 0;
}
#include "host_test.moc"
