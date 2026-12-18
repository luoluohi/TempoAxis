#include "bridge.h"
#include "metrics.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <windows.h>

namespace tempoaxis {
QString Reply::message() const
{
    if (error=="page") return QStringLiteral("请切到剪辑页。");
    if (error=="timeline") return QStringLiteral("请打开一条时间线。");
    if (error=="changed") return QStringLiteral("时间线已切换，请重试。");
    if (error=="range") return QStringLiteral("该小节在时间线范围之外。");
    if (error=="seek") return QStringLiteral("Resolve 未接受跳转，请停止播放后重试。");
    if (error=="timeout") return QStringLiteral("Resolve 响应超时，请检查时间线后重试。");
    if (error=="missing") return QStringLiteral("未找到 fuscript.exe 或 Bridge.lua，请检查安装。");
    if (error=="api") return QStringLiteral("Resolve 脚本接口未能完成操作，请检查当前时间线。");
    return QStringLiteral("无法连接 Resolve，请检查“外部脚本使用”是否设为“本地”。");
}

Bridge::Bridge(const QString &home,QObject *parent):QObject(parent),script(home+"/Bridge.lua")
{
    worker.setProgram(QCoreApplication::applicationDirPath()+"/fuscript.exe");
    // The interpreter accepts a narrow path on some builds. Set the Unicode
    // working directory through CreateProcessW and pass just the ASCII name.
    worker.setArguments({"-l","lua","Bridge.lua"});
    worker.setWorkingDirectory(home);
    worker.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args){
        args->flags |= CREATE_NO_WINDOW;
        args->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
        args->startupInfo->wShowWindow = SW_HIDE;
    });
    connect(&worker,&QProcess::readyReadStandardOutput,this,&Bridge::drain);
    connect(&worker,&QProcess::readyReadStandardError,this,[this](){worker.readAllStandardError();});
    connect(&worker,&QProcess::errorOccurred,this,[this](QProcess::ProcessError){
        fail("worker");
    });
    connect(&worker,qOverload<int,QProcess::ExitStatus>(&QProcess::finished),this,[this](){
        drain();fail("offline");
    });
    deadline.setSingleShot(true);
    connect(&deadline,&QTimer::timeout,this,[this](){
        if(worker.state()!=QProcess::NotRunning)worker.kill();
        fail("timeout");
    });
}

void Bridge::request(const QByteArray &fields,Handler cb)
{
    if (!QFileInfo::exists(worker.program()) || !QFileInfo::exists(script)) {
        cb(Reply{{},"missing"});return;
    }
    if (fields.size()>8*1024*1024 || pending.size()>=40) {cb(Reply{{},"api"});return;}
    if (worker.state()==QProcess::NotRunning) worker.start();
    const int id=++next;
    metrics::mark("request",id,fields.at(0));
    pending.insert(id,std::move(cb));
    if (worker.write(QByteArray::number(id)+'\t'+fields+'\n')<0) {fail("worker");return;}
    if (!deadline.isActive()) deadline.start(fields.startsWith("M\t")||fields.startsWith("C\t")?120000:10000);
}

void Bridge::drain()
{
    while (worker.canReadLine()) {
        auto line=worker.readLine();
        const auto start=line.indexOf("TA1\t");
        if (start<0)continue; // fuscript version banner
        while(line.endsWith('\r')||line.endsWith('\n'))line.chop(1);
        auto a=line.mid(start).split('\t');
        if(a.size()<3)continue;
        a.takeFirst();
        const int id=a.takeFirst().toInt();
        if(!pending.contains(id))continue;
        const auto status=a.takeFirst();
        auto cb=pending.take(id);
        metrics::mark("reply",id,status=="OK");
        if (pending.isEmpty()) deadline.stop();
        if(status=="OK")cb({a,{}});
        else cb({{},a.isEmpty()?QByteArray("api"):a.first()});
    }
}
void Bridge::fail(const QByteArray &why)
{
    deadline.stop();
    if(!pending.isEmpty())metrics::mark("failed",pending.size(),why=="timeout");
    QHash<int,Handler> old;
    old.swap(pending);
    for(auto &cb:old) cb(Reply{{},why});
}
void Bridge::shutdown()
{
    pending.clear();
    deadline.stop();
    if(worker.state()!=QProcess::NotRunning) {
        worker.write("QUIT\n");worker.closeWriteChannel();
    }
}
Bridge::~Bridge()
{
    shutdown();
    worker.disconnect(this);
    if(worker.state()!=QProcess::NotRunning && !worker.waitForFinished(300)) {
        worker.kill();worker.waitForFinished(300);
    }
}
} // namespace tempoaxis
