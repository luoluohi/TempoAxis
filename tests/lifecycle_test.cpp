#include <QApplication>
#include <QBoxLayout>
#include <QElapsedTimer>
#include <QGraphicsView>
#include <QLibrary>
#include <QPointer>
#include <QPushButton>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTest>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

#define VERIFY(v) do{if(!(v)){fprintf(stderr,"Lifecycle failure at %d: %s\n",__LINE__,#v);return 1;}}while(0)

class UiTiSequenceView : public QGraphicsView {
    Q_OBJECT
public:
    explicit UiTiSequenceView(QWidget *parent):QGraphicsView(parent){
        setObjectName("m_TiTimelineView");setScene(new QGraphicsScene(this));
    }
};
class UiMainWindowImp : public QWidget {
    Q_OBJECT
public:
    UiMainWindowImp(){
        resize(1280,720);setObjectName("UiMainWindow");
        auto *root=new QVBoxLayout(this);
        auto *edit=new QWidget(this);edit->setObjectName("m_pConformPanel");root->addWidget(edit);
        auto *column=new QVBoxLayout(edit);
        auto *panel=new QWidget(edit);panel->setObjectName("widgetEditInspector");column->addWidget(panel);
        auto *group=new QVBoxLayout(panel);
        auto *row=new QWidget(panel);row->setObjectName("frameEditInspectorTabsContainer");group->addWidget(row);
        auto *tabBar=new QHBoxLayout(row);auto *file=new QPushButton("file",row);
        file->setObjectName("btnFile");file->setCheckable(true);file->setChecked(true);tabBar->addWidget(file);
        auto *pages=new QStackedWidget(panel);pages->setObjectName("stackedWidget");
        pages->addWidget(new QWidget);group->addWidget(pages);
        auto *container=new QWidget(edit);container->setObjectName("frameEditTimelinesContainer");
        column->addWidget(container);
        auto *layout=new QVBoxLayout(container);layout->addWidget(new UiTiSequenceView(container));
    }
};
int main(int argc,char**argv){
    // The stub deliberately lacks the Resolve scripting host. The DLL must
    // not start a bridge or log into a real user's profile during this test.
    QTemporaryDir dir;
    VERIFY(dir.isValid());
    VERIFY(qputenv("LOCALAPPDATA",dir.path().toLocal8Bit()));
    if(!qEnvironmentVariableIsSet("QT_QPA_FONTDIR"))
        qputenv("QT_QPA_FONTDIR",qgetenv("WINDIR")+"/Fonts");
    QApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);
    VERIFY(QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"))==dir.path());
    VERIFY(!QFileInfo::exists(QCoreApplication::applicationDirPath()+"/fuscript.exe"));
    QLibrary lib(QCoreApplication::applicationDirPath()+"/TempoAxis.dll");
    using Entry=int (*)();
    Entry start=reinterpret_cast<Entry>(lib.resolve("TempoAxisStart"));
    Entry stop=reinterpret_cast<Entry>(lib.resolve("TempoAxisStop"));
    VERIFY(start&&stop);
    auto controllers=[](){return qApp->findChildren<QObject*>("TempoAxis.Controller",Qt::FindDirectChildrenOnly).size();};
    std::atomic<int> calls{0};
    std::vector<std::thread> pool;
    for(int i=0;i<8;++i)pool.emplace_back([&]{for(int j=0;j<10;++j)calls+=start();});
    for(auto &t:pool)t.join();
    VERIFY(calls==80);
    QWidget projectManager;projectManager.show();
    QTest::qWait(730);VERIFY(controllers()==0);
    VERIFY(!QFileInfo::exists(dir.path()+"/TempoAxis"));
    VERIFY(qApp->findChildren<QTimer*>("TempoAxis.WaitForEdit").size()==1);
    projectManager.hide();
    auto *main=new UiMainWindowImp;
    main->show();QTest::qWait(860);
    VERIFY(controllers()==1 && main->findChildren<QWidget*>("TempoAxisScoreTab").size()==1);
    VERIFY(main->findChild<QAbstractButton*>("btnFile")->isChecked());
    VERIFY(QFileInfo::exists(dir.path()+"/TempoAxis/TempoAxis.log"));
    main->findChild<QAbstractButton*>("TempoAxisScoreTab")->click();
    QTest::qWait(50);VERIFY(main->findChild<QWidget*>("TempoAxisPage")->isVisible());
    delete main;
    QTest::qWait(50);
    main=new UiMainWindowImp;main->show();QTest::qWait(1120);
    VERIFY(controllers()==1 && main->findChildren<QWidget*>("TempoAxisScoreTab").size()==1);
    VERIFY(stop()==1);QTest::qWait(50);
    VERIFY(controllers()==0 && main->findChildren<QWidget*>("TempoAxisScoreTab").isEmpty());
    VERIFY(start()==1);QTest::qWait(760);
    VERIFY(controllers()==1 && main->findChildren<QWidget*>("TempoAxisScoreTab").size()==1);
    QTimer::singleShot(55,qApp,&QCoreApplication::quit);
    VERIFY(app.exec()==0);
    VERIFY(main->findChildren<QWidget*>("TempoAxisScoreTab").isEmpty());
    delete main;
    puts("Startup gating, repeated entry, view reconstruction, stop, restart and shutdown passed");
    return 0;
}
#include "lifecycle_test.moc"
