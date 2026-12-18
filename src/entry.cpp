#include "controller.h"
#include <QApplication>
#include <QFileInfo>
#include <QTimer>
#include <atomic>
#include <windows.h>

namespace {
const char *const identity="TempoAxis.Controller";
const char *const waitName="TempoAxis.WaitForEdit";
std::atomic<bool> queued{false};

// The Fusion startup script can run in a worker before Resolve's project
// library exists. Do not touch the filesystem, enumerate the UI, construct a
// QProcess or ask Resolve for a project from the script's thread.
void waitForEdit(HMODULE self)
{
    if(QCoreApplication::closingDown())return;
    if(qApp->findChild<QObject *>(identity,Qt::FindDirectChildrenOnly) ||
       qApp->findChild<QTimer *>(waitName,Qt::FindDirectChildrenOnly))return;
    auto *timer=new QTimer(qApp);
    timer->setObjectName(waitName);
    QObject::connect(timer,&QTimer::timeout,timer,[timer,self]{
        if(QCoreApplication::closingDown() || QApplication::activeModalWidget())return;
        for(auto *window:QApplication::topLevelWidgets()){
            if(!window->isVisible() || !window->inherits("UiMainWindowImp"))continue;
            auto *edit=window->findChild<QWidget *>("m_pConformPanel");
            if(!edit || !edit->isVisible())continue;
            timer->stop();timer->deleteLater();
            if(qApp->findChild<QObject *>(identity,Qt::FindDirectChildrenOnly))return;
            wchar_t path[32768];
            const DWORD n=GetModuleFileNameW(self,path,DWORD(std::size(path)));
            if(!n||n>=std::size(path)){queued=false;return;}
            const auto dir=QFileInfo(QString::fromWCharArray(path,int(n))).absolutePath();
            auto *ctl=new tempoaxis::Controller(dir,qApp);
            ctl->setObjectName(identity);
            QObject::connect(qApp,&QCoreApplication::aboutToQuit,ctl,&tempoaxis::Controller::detach);
            return;
        }
    });
    timer->start(600);
}
}
extern "C" __declspec(dllexport) int TempoAxisStart()
{
    auto *app=qobject_cast<QApplication *>(QCoreApplication::instance());
    if(!app || QCoreApplication::closingDown() || qstrcmp(qVersion(),"5.15.2")!=0) return 0;
    if(queued.exchange(true))return 1;
    // The queued functions and widgets must outlive the short Lua invocation.
    HMODULE self=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                          reinterpret_cast<LPCWSTR>(&TempoAxisStart),&self)){queued=false;return 0;}
    if(QMetaObject::invokeMethod(app,[self]{waitForEdit(self);},Qt::QueuedConnection))return 1;
    queued=false;
    return 0;
}
extern "C" __declspec(dllexport) int TempoAxisStop()
{
    if(!qApp || QCoreApplication::closingDown())return 0;
    return QMetaObject::invokeMethod(qApp,[]{
        if(auto *timer=qApp->findChild<QTimer *>(waitName,Qt::FindDirectChildrenOnly)){
            timer->stop();timer->deleteLater();
        }
        auto *obj=qApp->findChild<QObject *>(identity,Qt::FindDirectChildrenOnly);
        if(obj && obj->inherits("tempoaxis::Controller"))delete obj;
        queued=false;
    },Qt::QueuedConnection)?1:0;
}
