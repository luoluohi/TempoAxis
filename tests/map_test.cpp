#include "archive.h"
#include "timebase.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QTemporaryDir>
#include <QFile>
#include <QtZlib/zlib.h>
#include <QDebug>

using namespace tempoaxis;
#define VERIFY(x) do {if(!(x)) { qCritical()<<"Line"<<__LINE__<<#x;return 1; }} while(false)

// Produce a single-member MSCZ in memory. No external scores or ZIP tools.
static QByteArray scoreArchive(const QByteArray &xml,bool deflated){
    QByteArray result;
    const QByteArray name="score.mscx";
    // qCompress stores a length, zlib header and Adler checksum around DEFLATE.
    const QByteArray compressed=qCompress(xml,6);
    const QByteArray body=deflated?compressed.mid(6,compressed.size()-10):xml;
    const quint32 crc=crc32(0,reinterpret_cast<const Bytef *>(xml.constData()),uInt(xml.size()));
    QDataStream stream(&result,QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    auto fields=[&]{
        stream<<quint16(20)<<quint16(0)<<quint16(deflated?8:0)<<quint16(0)<<quint16(0)
              <<crc<<quint32(body.size())<<quint32(xml.size())<<quint16(name.size())<<quint16(0);
    };
    stream<<quint32(0x04034b50);
    fields();
    stream.writeRawData(name.constData(),name.size());
    stream.writeRawData(body.constData(),body.size());
    const auto directory=quint32(result.size());
    stream<<quint32(0x02014b50)<<quint16(20);
    fields();
    stream<<quint16(0)<<quint16(0)<<quint16(0)<<quint32(0)<<quint32(0);
    stream.writeRawData(name.constData(),name.size());
    const auto size=quint32(result.size())-directory;
    stream<<quint32(0x06054b50)<<quint16(0)<<quint16(0)<<quint16(1)<<quint16(1)
          <<size<<directory<<quint16(0);
    return result;
}

int main(int argc,char **argv)
{
    QCoreApplication app(argc,argv);
    for (const char *s:{"24","25","30","48","50","60","23.976","29.97","59.94","119.88","120"}) {
        for (bool df:{false,true}) {
            const auto r=Rate::from(s,df);
            if (df && !r.nominal)continue;
            VERIFY(r.fps>0);
            for (qint64 n=0;n<r.day();n+=7919) VERIFY(r.parse(r.format(n))==n);
            for (int m=0;m<1440;++m) {
                const qint64 n=m*60*r.nominal-r.drop*(m-m/10);
                for (auto k=n-5;k<=n+6;++k) VERIFY(r.parse(r.format(k))==(k+r.day())%r.day());
            }
        }
    }
    const auto r=Rate::from("29.97",true);
    VERIFY(r.format(1800)=="00:01:00;02");
    VERIFY(r.format(17982)=="00:10:00;00");
    VERIFY(r.parse("00:01:00;00")==-1);
    VERIFY(r.parse("01:00:00;00")==107892);
    VERIFY(Rate::from("60000/1001",true).format(3600)=="00:01:00;04");
    VERIFY(Rate::from("23.976",false).fps==24000./1001.);
    VERIFY(!Rate::from("25",true).fps);
    VERIFY(!Rate::from("NaN",false).fps);
    Timeline t{"test",Rate::from("60",false),216000,18000,216000,"01:00:00:00"};
    VERIFY(t.relative(t.code(3675))==3675 && t.code(3675)=="01:01:01:15");
    Timeline midnight{"test",r,0,3600,r.parse("23:59:59;00"),{}};
    VERIFY(midnight.code(30)=="00:00:00;00" && midnight.relative("00:00:00;00")==30);
    Score fixture{{{0,0,1,{{0,1}}},{1,1,3,{{1,1},{2,2}}},{1,3,5,{{3,1},{4,2}}}},{},5,{}};
    Grid g{&fixture,25,0}; qint64 f=-1;QString err;
    VERIFY(g.resolvePosition("0",f,err) && f==0);
    VERIFY(g.resolvePosition("1.2#2",f,err) && f==100);
    for(const auto &input:QStringList{QStringLiteral("001丨02#2"),QStringLiteral("1|2#2"),
                                    QStringLiteral("1:2#2"),QStringLiteral("1.2#2")})
        VERIFY(g.resolvePosition(input,f,err) && f==100);
    VERIFY(!g.resolvePosition("1.3",f,err));
    VERIFY(!g.resolvePosition("2",f,err));
    VERIFY(!g.resolvePosition("1#3",f,err));
    VERIFY(g.currentIndex(49)==1 && g.currentIndex(75)==2 && g.currentIndex(125)==-1);
    QByteArray xml;VERIFY(!masterXml("not a ZIP",xml,err));
    const QByteArray score=R"(<museScore version="4.00"><Score><Staff id="1">
        <Measure><voice><TimeSig><sigN>4</sigN><sigD>4</sigD></TimeSig>
        <Tempo><tempo>2</tempo></Tempo><Rest><durationType>measure</durationType></Rest></voice></Measure>
        <Measure><voice><RehearsalMark><text>Bridge</text></RehearsalMark>
        <Rest><durationType>measure</durationType></Rest></voice></Measure>
        </Staff></Score></museScore>)";
    QTemporaryDir dir;VERIFY(dir.isValid());
    for(bool deflated:{false,true}){
        auto zip=scoreArchive(score,deflated);
        VERIFY(masterXml(zip,xml,err) && xml==score);
        QFile file(dir.filePath("fixture.mscz"));VERIFY(file.open(QIODevice::WriteOnly));
        VERIFY(file.write(zip)==zip.size());file.close();
        const auto read=loadScore(file.fileName());VERIFY(read.ok());
        VERIFY(read.score.bars.size()==2 && read.score.marks.size()==1);
        const auto &mark=read.score.marks.first();
        VERIFY(mark.name=="Bridge" && mark.bar==2);
        const Grid shifted{&read.score,60,125.};
        VERIFY(shifted.nearest(mark.seconds)==128);
        VERIFY(shifted.resolvePosition(QStringLiteral("002丨01"),f,err) && f==128);
        VERIFY(shifted.currentIndex(f)==1 && shifted.currentBeat(1,f)==1);
        VERIFY(!masterXml(zip.left(zip.size()-1),xml,err));
        const int off=30+int(sizeof("score.mscx")-1)+8;
        zip[off]=char(zip.at(off)^3);VERIFY(!masterXml(zip,xml,err));
    }
    qInfo()<<"Tempo map tests passed";return 0;
}
