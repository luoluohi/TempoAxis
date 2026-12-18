#include "timebase.h"
#include <QRegularExpression>
#include <algorithm>

namespace tempoaxis {
Rate Rate::from(const QString &s, bool df)
{
    const auto rate = s.trimmed().toUpper();
    double value = rate.section(' ',0,0).remove("DF").toDouble();
    if (rate.contains('/')) {
        const double den = rate.section('/',1).section(' ',0,0).toDouble();
        value = den > 0 ? rate.section('/',0,0).toDouble()/den : 0.;
    }
    if (!std::isfinite(value) || value < 1 || value > 240) return {};
    const int n = qRound(value);
    const double fractional = n*1000./1001.;
    const bool ntsc = (n >= 20 && std::abs(value-fractional) < 0.006);
    if (df && (!ntsc || n%30)) return {};
    return {n, df ? n/15 : 0, ntsc ? fractional : value};
}

qint64 Rate::parse(const QString &tc) const
{
    if (nominal <= 0 || tc.size() < 10 || tc.size() > 13) return -1;
    int f[4] = {}, i = 0, digits = 0;
    for (const QChar c : tc) {
        if (c >= '0' && c <= '9') {
            if (++digits > 3) return -1;
            f[i] = f[i]*10 + c.unicode() - '0';
        } else if ((c==':' || c==';' || c=='.') && digits && i<3) { ++i; digits=0; }
        else return -1;
    }
    if (i!=3 || !digits || f[0]>=24 || f[1]>=60 || f[2]>=60 || f[3]>=nominal) return -1;
    const int minutes = f[0]*60+f[1];
    if (drop && minutes%10 && !f[2] && f[3]<drop) return -1;
    return ((minutes*60+f[2])*qint64(nominal)+f[3]) - (minutes-minutes/10)*drop;
}
QString Rate::format(qint64 frame) const
{
    if (nominal <= 0) return {};
    frame = ((frame%day())+day())%day();
    if (drop) {
        const qint64 block = nominal*600 - 9*drop;
        const qint64 r = frame%block;
        frame += 9*drop*(frame/block);
        if (r>=drop) frame += drop*((r-drop)/(nominal*60-drop));
    }
    const auto s = frame/nominal;
    return QStringLiteral("%1:%2:%3%4%5").arg(s/3600,2,10,QChar('0'))
        .arg(s/60%60,2,10,QChar('0')).arg(s%60,2,10,QChar('0'))
        .arg(drop ? ';' : ':').arg(frame%nominal,nominal>100?3:2,10,QChar('0'));
}
qint64 Timeline::relative(const QString &code) const
{
    const auto f = rate.parse(code);
    return f < 0 ? -1 : (f-startCode+rate.day()) % rate.day();
}

int Grid::indexFor(int bar, int occurrence) const
{
    if (score) for (int i=0; i<score->bars.size(); ++i)
        if (score->bars[i].number == bar && --occurrence == 0) return i;
    return -1;
}

int Grid::currentIndex(qint64 frame) const
{
    if (!score || score->bars.isEmpty() || fps<=0 || frame>=nearest(score->duration)) return -1;
    const auto &bars = score->bars;
    auto it = std::upper_bound(bars.cbegin(),bars.cend(),frame,[this](qint64 f,const Bar &b){
        return f<nearest(b.seconds);
    });
    return int(it-bars.cbegin())-1;
}
int Grid::currentBeat(int index, qint64 frame) const
{
    if (!score || index<0 || index>=score->bars.size()) return 0;
    const auto &beats=score->bars[index].beats;
    for (int i=beats.size()-1;i>=0;--i) if (nearest(beats[i].seconds)<=frame) return beats[i].beat;
    return 1;
}
bool Grid::resolvePosition(const QString &input, qint64 &frame, QString &error) const
{
    // A bare bar number seeks its first performance. 12.3 selects the third
    // beat, 12.3#2 its second performance in an expanded repeat.
    static const QRegularExpression format(QStringLiteral(R"(^(\d{1,6})(?:[.:|丨](\d{1,3}))?(?:#(\d{1,4}))?$)"));
    const auto m=format.match(input.trimmed());
    if (!m.hasMatch()) {
        error=QStringLiteral("输入小节号，或用 12.3 表示第 12 小节第 3 拍。");return false;
    }
    const int index=indexFor(m.captured(1).toInt(),m.captured(3).isEmpty()?1:m.captured(3).toInt());
    if (index<0) { error=QStringLiteral("乐谱中没有这个小节或反复次数。"); return false; }
    const auto &bar=score->bars[index];
    if (m.captured(2).isEmpty()) { frame=nearest(bar.seconds); return true; }
    const int n=m.captured(2).toInt();
    for (auto b:bar.beats) if (b.beat==n) { frame=nearest(b.seconds); return true; }
    error=QStringLiteral("第 %1 小节共有 %2 拍。").arg(bar.number).arg(bar.beats.size());
    return false;
}
} // namespace tempoaxis
