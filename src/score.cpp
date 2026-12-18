#include "score.h"

#include <QMap>
#include <QSet>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <utility>

namespace tempoaxis {
namespace {

constexpr double eps = 1e-8;
constexpr int ticksPerQuarter = 480; // MuseScore's internal playback resolution
constexpr int maxBars = 100000;
constexpr int maxBeats = 1000000;
constexpr int maxMarks = 100000;
constexpr int maxEvents = 300000;

// Keep written positions in quarter-note units. MuseScore's <tempo> is
// quarter notes per second, even for a dotted or eighth-note metronome mark.
struct Meter {
    int n = 4, d = 4;
    double pulse() const { return 4.0 / d; }
    double length() const { return n * pulse(); }
};

enum class Kind { Tempo, Stretch, Restore, Pause, Mark, Beat, End };
struct Event {
    double pos;
    Kind kind;
    double value = 0;
    QString text;
};

struct Ramp {
    double pos = 0;
    int bars = 0;
    double delta = 0;
    double ratio = 0;
    QString easing;
};

struct Jump {
    QString to, until, resume;
    bool repeats = false;
};

struct Measure {
    Meter meter;
    double actual = 0;
    double length() const { return actual > 0 ? actual : meter.length(); }
    bool irregular = false;
    int numberOffset = 0;
    bool startRepeat = false;
    int endRepeat = 0;
    quint64 endings = 0;
    int span = 0;
    double sectionPause = 0;
    bool resetNumber = false;
    QVector<Event> events;
    QVector<Ramp> ramps;
    QStringList labels;
    Jump jump;
    Bar bar;
    QVector<Mark> marks;
};

struct Voice {
    double pos = 0;
    double fermata = 1;
    QVector<double> tuplets;
    double scale() const { return tuplets.isEmpty() ? 1.0 : tuplets.last(); }
};

double fraction(const QString &s)
{
    const int slash = s.indexOf('/');
    const double den = slash < 0 ? 1.0 : s.mid(slash + 1).toDouble();
    const double num = slash < 0 ? s.toDouble() : s.left(slash).toDouble();
    const double value = den > 0 ? (4.0 * num) / den : 0;
    return std::isfinite(value) ? value : 0;
}

double noteLength(const QString &type)
{
    if (type == "quarter") return 1.0;
    if (type == "eighth") return 0.5;
    if (type == "half") return 2.0;
    if (type == "whole") return 4.0;
    if (type == "breve") return 8.0;
    if (type == "long" || type == "longa") return 16.0;
    if (type.endsWith("th") || type.endsWith("nd")) {
        const int d = type.left(type.size() - 2).toInt();
        if (d > 0) return 4.0 / d;
    }
    return 0;
}

double tempoRatio(const QString &term)
{
    if (term == "accelerando") return 1.33;
    if (term == "stringendo") return 1.5;
    if (term == "precipitando") return 1.15;
    if (term == "sostenuto") return 0.95;
    if (term == "ritardando" || term == "rallentando" || term == "allargando" ||
        term == "lentando") return 0.75;
    if (term == "calando" || term == "morendo" || term == "smorzando") return 0.5;
    return 0;
}

double ease(const QString &method, double x)
{
    const auto circle = [](double t) { return std::sqrt(std::max(0.0, 1 - t * t)); };
    if (method == "ease-in") return 1 - circle(x);
    if (method == "ease-out") return circle(1 - x);
    if (method == "ease-in-out") return 0.5 * (1 + (x < 0.5 ? -circle(2*x) : circle(2 - 2*x)));
    if (method == "exponential" && x < 1) return 1 - std::exp2(-10 * x);
    return x;
}

class Reader {
    QXmlStreamReader xml;
    QVector<Measure> measures;
    Score result;
    int eventCount = 0;
    bool hasTempo = false;
    bool hasRamps = false;
    bool hasJumps = false;

    void warn(const QString &s)
    {
        if (!result.warnings.contains(s)) result.warnings.push_back(s);
    }

    void event(Measure &m, double pos, Kind kind, double value = 0, const QString &text = {})
    {
        if (++eventCount > maxEvents || !std::isfinite(pos) || std::abs(pos) > 4096) {
            xml.raiseError(QStringLiteral("乐谱事件过多或位置异常。"));
            return;
        }
        m.events.push_back({pos, kind, value, text});
    }

    void readSignature(Measure &m, double pos)
    {
        Meter meter;
        bool local = false;
        while (xml.readNextStartElement()) {
            if (xml.name() == "sigN") meter.n = xml.readElementText().toInt();
            else if (xml.name() == "sigD") meter.d = xml.readElementText().toInt();
            else if (xml.name() == "stretchN" || xml.name() == "stretchD") {
                local |= xml.readElementText().toInt() != 1;
            } else xml.skipCurrentElement();
        }
        if (meter.n <= 0 || meter.d <= 0 || meter.n > 512 || meter.d > 1024) {
            xml.raiseError(QStringLiteral("乐谱中存在无效拍号。"));
        } else if (local) {
            warn(QStringLiteral("含分谱独立拍号，时间尺采用总谱拍号。"));
        } else if (std::abs(pos) < eps) {
            m.meter = meter;
        }
    }

    void readTempo(Measure &m, double pos)
    {
        double tempo = 0;
        bool play = true, present = false;
        while (xml.readNextStartElement()) {
            if (xml.name() == "tempo") {
                tempo = xml.readElementText().toDouble();
                present = true;
            } else if (xml.name() == "play") play = xml.readElementText() != "0";
            else xml.skipCurrentElement();
        }
        if (!play) return;
        if (!present) {
            warn(QStringLiteral("有速度文字缺少数值，沿用前一速度。"));
            return;
        }
        if (!(tempo > 0 && tempo <= 1000)) {
            xml.raiseError(QStringLiteral("乐谱中存在无效速度。"));
            return;
        }
        hasTempo = true;
        event(m, pos, Kind::Tempo, tempo);
    }

    void readMark(Measure &m, double pos)
    {
        QString label;
        while (xml.readNextStartElement()) {
            if (xml.name() != "text") {
                xml.skipCurrentElement();
                continue;
            }
            // Formatting such as <b>, <i>, <font> and <br/> is presentation.
            // Consume iteratively so deep markup cannot recurse on the GUI stack.
            int depth = 1;
            while (!xml.atEnd() && depth) {
                xml.readNext();
                if (xml.isStartElement()) {
                    ++depth;
                    if (xml.name() == "br") label += ' ';
                } else if (xml.isEndElement()) --depth;
                else if (xml.isCharacters()) label += xml.text();
                if (label.size() > 4096) {
                    xml.raiseError(QStringLiteral("段落标记过长。"));
                    return;
                }
            }
        }
        label = label.simplified();
        if (!label.isEmpty()) event(m, pos, Kind::Mark, 0, label);
    }

    void readTuplet(Voice &v)
    {
        int normal = 2, actual = 3;
        while (xml.readNextStartElement()) {
            if (xml.name() == "normalNotes") normal = xml.readElementText().toInt();
            else if (xml.name() == "actualNotes") actual = xml.readElementText().toInt();
            else xml.skipCurrentElement();
        }
        if (normal < 1 || actual < 1 || v.tuplets.size() >= 16) {
            xml.raiseError(QStringLiteral("无效的连音组。"));
            return;
        }
        v.tuplets.push_back(v.scale() * normal / actual);
    }

    void readFermata(Voice &v)
    {
        double stretch = 0;
        QString symbol;
        bool play = true;
        while (xml.readNextStartElement()) {
            if (xml.name() == "timeStretch") stretch = xml.readElementText().toDouble();
            else if (xml.name() == "subtype") symbol = xml.readElementText().toLower();
            else if (xml.name() == "play") play = xml.readElementText() != "0";
            else xml.skipCurrentElement();
        }
        if (!play) return;
        if (!(stretch > 0 && stretch < 100))
            stretch = symbol.contains("verylong") ? 4.0 : symbol.contains("veryshort") ? 1.25 :
                      symbol.contains("short") ? 1.5 : symbol.contains("long") ? 3.0 : 2.0;
        v.fermata = stretch;
        warn(QStringLiteral("延长记号按音符时值估算，请核对录音。"));
    }

    void readNote(Measure &m, Voice &v)
    {
        QString type;
        double duration = 0;
        int dots = 0;
        bool grace = false;
        while (xml.readNextStartElement()) {
            const auto name = xml.name();
            if (name == "durationType") type = xml.readElementText();
            else if (name == "duration") duration = fraction(xml.readElementText());
            else if (name == "dots") dots = xml.readElementText().toInt();
            else {
                if (name.startsWith("grace") || name == "acciaccatura" || name == "appoggiatura")
                    grace = true;
                xml.skipCurrentElement();
            }
        }
        if (grace) return;
        if (duration <= 0) {
            duration = type == "measure" ? m.length() : noteLength(type);
            if (dots > 0) duration *= 2.0 - std::ldexp(1.0, -std::min(16, dots));
        }
        duration *= v.scale();
        if (v.fermata != 1 && duration > 1.0 / ticksPerQuarter) {
            event(m, v.pos, Kind::Stretch, v.fermata);
            event(m, v.pos + duration - 1.0 / ticksPerQuarter, Kind::Restore);
            v.fermata = 1;
        }
        v.pos += duration;
    }

    void readSpanner(Measure &m, double pos)
    {
        const auto type = xml.attributes().value("type");
        const bool gradual = type == "GradualTempoChange";
        if (!gradual && type != "Volta") {
            xml.skipCurrentElement();
            return;
        }
        quint64 endings = 0;
        Ramp ramp;
        ramp.pos = pos;
        bool forward = false, play = true;
        QString term;
        // A spanner also appears at its destination, there with <prev> only.
        int depth = 1;
        while (!xml.atEnd() && depth) {
            xml.readNext();
            if (xml.isStartElement()) {
                if (xml.name() == "endings") {
                    const QString numbers = xml.readElementText();
                    if (numbers.size() > 512) {
                        xml.raiseError(QStringLiteral("反复房子编号过长。"));
                        return;
                    }
                    const auto list = numbers.split(',');
                    for (const auto &s : list) {
                        int k = s.trimmed().toInt();
                        if (k > 0 && k <= 64) endings |= quint64(1) << (k - 1);
                    }
                } else if (xml.name() == "measures") ramp.bars = xml.readElementText().toInt();
                else if (xml.name() == "fractions") ramp.delta = fraction(xml.readElementText());
                else if (xml.name() == "tempoChangeType") term = xml.readElementText().toLower();
                else if (xml.name() == "tempoEasingMethod") ramp.easing = xml.readElementText();
                else if (xml.name() == "tempoChangeFactor") ramp.ratio = xml.readElementText().toDouble();
                else if (xml.name() == "play") play = xml.readElementText() != "0";
                else {
                    forward |= xml.name() == "next";
                    ++depth;
                }
            } else if (xml.isEndElement()) --depth;
        }
        if (endings) {
            m.endings = endings;
            m.span = std::max(1, ramp.bars);
        } else if (gradual && forward && play) {
            if (ramp.ratio == 0) ramp.ratio = tempoRatio(term);
            if (!(ramp.ratio > 0 && ramp.ratio <= 16)) {
                warn(QStringLiteral("含未识别的渐变速度记号，沿用前一速度。"));
                return;
            }
            hasRamps = true;
            m.ramps.push_back(ramp);
        }
    }

    void readBreak(Measure &m)
    {
        bool section = false, reset = false;
        double pause = 3.0; // default section break in MuseScore 4
        while (xml.readNextStartElement()) {
            if (xml.name() == "subtype") section = xml.readElementText() == "section";
            else if (xml.name() == "pause") pause = xml.readElementText().toDouble();
            else if (xml.name() == "startWithMeasureOne") reset = xml.readElementText() == "1";
            else xml.skipCurrentElement();
        }
        if (section) {
            if (pause > 0 && pause < 3600) m.sectionPause = pause;
            m.resetNumber = reset;
        }
    }

    void readDirection(Measure &m)
    {
        const bool jump = xml.name() == "Jump";
        while (xml.readNextStartElement()) {
            const auto name = xml.name();
            if (!jump && name == "label") m.labels.push_back(xml.readElementText().trimmed());
            else if (name == "jumpTo") m.jump.to = xml.readElementText().trimmed();
            else if (name == "playUntil") m.jump.until = xml.readElementText().trimmed();
            else if (name == "continueAt") m.jump.resume = xml.readElementText().trimmed();
            else if (name == "playRepeats") m.jump.repeats = xml.readElementText() == "1";
            else xml.skipCurrentElement();
        }
        if (jump) {
            if (m.jump.to.isEmpty()) warn(QStringLiteral("有跳转未指定目标，已忽略。"));
            else hasJumps = true;
        }
    }

    void readItem(Measure &m, Voice &v)
    {
        const auto name = xml.name();
        if (name == "Chord" || name == "Rest") readNote(m, v);
        else if (name == "TimeSig") readSignature(m, v.pos);
        else if (name == "Tempo") readTempo(m, v.pos);
        else if (name == "RehearsalMark") readMark(m, v.pos);
        else if (name == "Tuplet") readTuplet(v);
        else if (name == "endTuplet") {
            if (!v.tuplets.isEmpty()) v.tuplets.removeLast();
            xml.skipCurrentElement();
        } else if (name == "location") {
            while (xml.readNextStartElement()) {
                if (xml.name() == "fractions") v.pos += fraction(xml.readElementText());
                else xml.skipCurrentElement();
            }
        } else if (name == "Fermata") readFermata(v);
        else if (name == "Breath") {
            while (xml.readNextStartElement()) {
                if (xml.name() == "pause") {
                    const double s = xml.readElementText().toDouble();
                    if (s > 0 && s < 3600) event(m, v.pos, Kind::Pause, s);
                } else xml.skipCurrentElement();
            }
        } else if (name == "Spanner") readSpanner(m, v.pos);
        else if (name == "LayoutBreak") readBreak(m);
        else if (name == "Jump" || name == "Marker") readDirection(m);
        else if (name == "startRepeat") {
            m.startRepeat = true;
            xml.skipCurrentElement();
        } else if (name == "endRepeat") {
            const QString count = xml.readElementText().trimmed();
            m.endRepeat = count.isEmpty() ? 2 : count.toInt();
            if (m.endRepeat < 1 || m.endRepeat > 64)
                xml.raiseError(QStringLiteral("无效的反复次数。"));
        } else if (name == "irregular") m.irregular = xml.readElementText() == "1";
        else if (name == "noOffset") m.numberOffset = xml.readElementText().toInt();
        else xml.skipCurrentElement();
    }

    void readStaff()
    {
        const bool primary = measures.isEmpty();
        Meter current;
        int i = 0;
        while (xml.readNextStartElement()) {
            if (xml.name() != "Measure") {
                xml.skipCurrentElement();
                continue;
            }
            Measure m;
            m.meter = current;
            if (!primary && i < measures.size()) {
                m.meter = measures[i].meter;
                m.actual = measures[i].actual;
            }
            if (xml.attributes().hasAttribute("len")) {
                m.actual = fraction(xml.attributes().value("len").toString());
                if (!(m.actual > eps && m.actual <= 2048)) {
                    xml.raiseError(QStringLiteral("无效的小节长度。"));
                    return;
                }
            }
            bool condensed = false;
            Voice legacy;
            while (xml.readNextStartElement()) {
                if (xml.name() == "voice") {
                    Voice v;
                    while (xml.readNextStartElement()) readItem(m, v);
                } else if (xml.name() == "multiMeasureRest") {
                    condensed = true;
                    xml.skipCurrentElement();
                } else readItem(m, legacy);
            }
            if (condensed) continue; // visual multi-measure rest, duplicates real bars
            current = m.meter;
            if (primary) {
                if (i >= maxBars) {
                    xml.raiseError(QStringLiteral("乐谱小节数超过限制。"));
                    return;
                }
                measures.push_back(std::move(m));
            } else if (i < measures.size()) {
                // System markings may occur on a different staff, or be copied
                // across several staves. Deduplicate when building the clock.
                measures[i].events += m.events;
                if (measures[i].ramps.isEmpty()) measures[i].ramps = m.ramps;
                if (measures[i].labels.isEmpty()) measures[i].labels = m.labels;
                if (measures[i].jump.to.isEmpty()) measures[i].jump = m.jump;
            }
            ++i;
        }
    }

    bool readXml()
    {
        while (!xml.atEnd() && !xml.isStartElement()) {
            xml.readNext();
            if (xml.isDTD()) xml.raiseError(QStringLiteral("不支持带 DTD 的谱面。"));
        }
        if (xml.name() != "museScore") return false;
        bool master = false;
        while (xml.readNextStartElement()) {
            if (xml.name() != "Score" || master) {
                xml.skipCurrentElement();
                continue;
            }
            master = true;
            while (xml.readNextStartElement()) {
                if (xml.name() == "Staff") readStaff();
                else xml.skipCurrentElement(); // Part/Staff is metadata, nested Score is an excerpt
            }
        }
        while (!xml.atEnd()) xml.readNext();
        return !xml.hasError() && !measures.isEmpty();
    }

    // Gradual tempo marks are realized as tick-aligned steps. Work in written
    // time so a ramp can cross a meter change or a repeat. Explicit tempo marks
    // at the same position always have priority over generated samples.
    bool applyRamps()
    {
        QVector<qint64> start = {0};
        QMap<qint64, double> tempos;
        for (const Measure &m : std::as_const(measures)) {
            for (const Event &e : m.events) if (e.kind == Kind::Tempo) {
                const auto t = start.last() + qRound64(e.pos * ticksPerQuarter);
                if (!tempos.contains(t)) tempos.insert(t, e.value);
            }
            start.push_back(start.last() + qRound64(m.length() * ticksPerQuarter));
        }
        int budget = maxEvents - eventCount;
        for (int i = 0; i < measures.size(); ++i) {
            for (const auto &r : std::as_const(measures[i].ramps)) {
                if (r.bars < 0 || r.bars > measures.size() - i || !std::isfinite(r.pos) ||
                    std::abs(r.pos) > 4096 || std::abs(r.delta) > 4096) return false;
                const qint64 first = start[i] + qRound64(r.pos * ticksPerQuarter);
                const qint64 ticks = start[i + r.bars] - start[i] + qRound64(r.delta * ticksPerQuarter);
                if (ticks <= 0 || first < 0 || first + ticks > start.last()) return false;
                const int steps = std::max(8, int(ticks / ticksPerQuarter));
                if ((budget -= steps) < 0) return false;
                auto it = tempos.upperBound(first);
                const double base = it == tempos.begin() ? 2.0 : (--it).value();
                for (int k = 1; k <= steps; ++k) {
                    const auto tick = first + (k * ticks) / steps;
                    if (tick >= start.last() || tempos.contains(tick)) continue;
                    const int j = int(std::upper_bound(start.cbegin(), start.cend(), tick) - start.cbegin()) - 1;
                    const double ratio = 1 + (r.ratio - 1) * ease(r.easing, double(k) / steps);
                    const double value = std::round(base * ratio * 1e6) / 1e6;
                    if (!(value > 0 && value <= 1000)) return false;
                    tempos.insert(tick, value);
                    measures[j].events.push_back({double(tick - start[j]) / ticksPerQuarter,
                                                  Kind::Tempo, value, {}});
                }
            }
        }
        return true;
    }

    // In a series of alternative endings each backward repeat adds another
    // pass through the common body. Resolve the branch once at the end of
    // the group; the pass mask on each measure chooses which ending to play.
    bool prepareEndings()
    {
        int remaining = 0;
        quint64 endings = 0;
        for (auto &m : measures) {
            if (m.span > 0) {
                remaining = m.span;
                endings = m.endings;
            }
            if (remaining > 0) {
                m.endings = endings;
                --remaining;
            }
        }
        for (int i = 0; i < measures.size();) {
            if (!measures[i].endings) { ++i; continue; }
            int count = 1;
            do {
                auto &m = measures[i++];
                if (m.endRepeat) count += m.endRepeat - 1;
                m.endRepeat = 0;
            } while (i < measures.size() && measures[i].endings && !measures[i].startRepeat);
            if (count > 64) return false;
            if (count > 1) measures[i - 1].endRepeat = count;
        }
        return true;
    }

    // Evaluate each written measure once. Replaying a repeat restores its
    // original incoming tempo, including when the previous ending changed it.
    bool timeMeasures()
    {
        if ((hasRamps && !applyRamps()) || !prepareEndings()) return false;
        double tempo = 2.0;
        // When a pickup has no tempo, it takes the first tempo of the following bar.
        if (measures.size() > 1 && measures[0].irregular && measures[0].length() < measures[0].meter.length()) {
            for (const auto &e : std::as_const(measures[1].events)) {
                if (e.kind == Kind::Tempo) { tempo = e.value; break; }
            }
            for (const auto &e : std::as_const(measures[0].events)) {
                if (e.kind == Kind::Tempo) { tempo = 2.0; break; }
            }
        }
        int number = 0, pulses = 0;
        double incoming = tempo;
        for (int i = 0; i < measures.size(); ++i) {
            auto &m = measures[i];
            if (std::abs(qint64(m.numberOffset)) > 1000000) return false;
            if (!m.irregular) ++number;
            number += m.numberOffset;
            if (number < -1000000 || number > 1000000) return false;
            m.bar.number = number;
            if (m.resetNumber) number = 0;
            const double length = m.length();
            if (m.endings && (!i || !measures[i - 1].endings || m.startRepeat)) incoming = tempo;
            if (m.endings && i + 1 < measures.size() && measures[i + 1].endings &&
                m.endings != measures[i + 1].endings) {
                // Each alternate ending starts at the tempo of the common body.
                m.events.push_back({std::max(0.0, length - 1.0 / ticksPerQuarter),
                                    Kind::Tempo, incoming, {}});
            }
            const double pulse = m.meter.pulse();
            const int count = int(std::ceil(length / pulse - eps));
            if (count < 1 || count > 2048 || (pulses += count) > maxBeats) return false;
            for (int k = 0; k < count; ++k)
                m.events.push_back({k * pulse, Kind::Beat, double(k + 1), {}});
            m.events.push_back({length, Kind::End, 0, {}});
            for (Event &e : m.events) {
                if (e.pos < -eps || e.pos > length + eps)
                    warn(QStringLiteral("有乐谱事件超出所在小节，已对齐到小节边界。"));
                e.pos = std::clamp(e.pos, 0.0, length);
            }
            std::stable_sort(m.events.begin(), m.events.end(), [](const Event &a, const Event &b) {
                return a.pos != b.pos ? a.pos < b.pos : a.kind < b.kind;
            });
            double q = 0, seconds = 0, stretch = 1, pause = 0, lastTempoPos = -1;
            QSet<QString> seen;
            for (const auto &e : std::as_const(m.events)) {
                if (e.pos - q > eps) {
                    seconds += (e.pos - q) * stretch / tempo;
                    q = e.pos;
                    seen.clear();
                    pause = 0;
                }
                switch (e.kind) {
                case Kind::Tempo:
                    if (q - lastTempoPos > eps) {
                        tempo = e.value;
                        lastTempoPos = q;
                    } else if (std::abs(tempo - e.value) > eps) {
                        warn(QStringLiteral("同一位置存在不同速度，采用首个速度。"));
                    }
                    break;
                case Kind::Stretch: stretch = std::max(stretch, e.value); break;
                case Kind::Restore: stretch = 1; break;
                case Kind::Pause:
                    if (e.value > pause) seconds += e.value - pause;
                    pause = std::max(pause, e.value);
                    break;
                case Kind::Mark:
                    if (!seen.contains(e.text)) {
                        seen.insert(e.text);
                        m.marks.push_back({e.text, seconds, m.bar.number});
                    }
                    break;
                case Kind::Beat: m.bar.beats.push_back({seconds, int(e.value)}); break;
                case Kind::End: m.bar.endSeconds = seconds + m.sectionPause; break;
                }
            }
            if (!(seconds > 0 && seconds < 86400)) return false;
        }
        if (!hasTempo) warn(QStringLiteral("未找到速度标记，采用默认速度 120 BPM。"));
        return true;
    }

    bool expandRepeats(QVector<int> &order)
    {
        struct Repeat { int begin, pass; };
        QVector<Repeat> stack;
        int implicitStart = 0, previousPass = 1, steps = 0;
        for (int i = 0; i < measures.size();) {
            if (++steps > maxBars * 4) return false;
            const auto &m = measures[i];
            if (m.startRepeat && (stack.isEmpty() || stack.last().begin != i))
                stack.push_back({i, 1});
            const int pass = stack.isEmpty() ? previousPass : stack.last().pass;
            if (!m.endings || (m.endings & (quint64(1) << (pass - 1)))) {
                if (order.size() >= maxBars) return false;
                order.push_back(i);
            }
            if (m.endRepeat) {
                if (stack.isEmpty()) stack.push_back({implicitStart, 1});
                if (stack.last().pass < m.endRepeat) {
                    ++stack.last().pass;
                    i = stack.last().begin;
                    continue;
                }
                previousPass = stack.takeLast().pass;
                if (stack.isEmpty()) implicitStart = i + 1;
            } else if (!m.endings) previousPass = 1;
            ++i;
        }
        if (!stack.isEmpty()) warn(QStringLiteral("有反复开始记号缺少结束记号。"));
        return !order.isEmpty();
    }

    // D.C. and D.S. refer to written markers, not to a RehearsalMark's
    // displayed text. Select the last pass through repeated material unless
    // the jump explicitly requests repeats on the return trip.
    bool expandJumps(QVector<int> &order)
    {
        QVector<int> first(measures.size(), -1), last(measures.size(), -1), played;
        QMap<QString, int> labels;
        QSet<int> taken;
        for (int i = 0; i < order.size(); ++i) {
            const int bar = order[i];
            if (first[bar] < 0) {
                first[bar] = i;
                for (const auto &label : std::as_const(measures[bar].labels))
                    if (!labels.contains(label)) labels.insert(label, bar);
            }
            last[bar] = i;
        }
        labels.insert(QStringLiteral("start"), order.first());
        labels.insert(QStringLiteral("end"), order.last());
        for (int i = 0; i < order.size();) {
            if (played.size() >= maxBars) return false;
            const int bar = order[i];
            played.push_back(bar);
            const Jump &jump = measures[bar].jump;
            if (jump.to.isEmpty() || i != last[bar] || taken.contains(bar)) {
                ++i;
                continue;
            }
            taken.insert(bar);
            const int from = labels.value(jump.to, -1);
            const int until = jump.until.isEmpty() ? order.last() : labels.value(jump.until, -1);
            const int next = labels.value(jump.resume, -1);
            if (from < 0 || until < 0 || first[from] > last[until] ||
                (!jump.resume.isEmpty() && next < 0)) {
                warn(QStringLiteral("跳转目标不完整，已跳过对应的 D.C. 或 D.S.。"));
                ++i;
                continue;
            }
            for (int j = first[from]; j <= last[until]; ++j) {
                if (played.size() >= maxBars) return false;
                if (!jump.repeats && last[order[j]] <= last[until]) j = last[order[j]];
                played.push_back(order[j]);
            }
            if (jump.resume.isEmpty()) break;
            i = first[next];
        }
        order.swap(played);
        return true;
    }

    bool unfold()
    {
        QVector<int> order;
        if (!expandRepeats(order) || (hasJumps && !expandJumps(order))) return false;
        int pulses = 0;
        result.bars.reserve(order.size());
        for (int index : std::as_const(order)) {
            const auto &m = measures[index];
            if ((pulses += m.bar.beats.size()) > maxBeats ||
                result.marks.size() + m.marks.size() > maxMarks) return false;
            Bar b = m.bar;
            b.seconds = result.duration;
            b.endSeconds += result.duration;
            for (auto &beat : b.beats) beat.seconds += result.duration;
            for (const auto &mark : m.marks)
                result.marks.push_back({mark.name, mark.seconds + result.duration, mark.bar});
            result.duration = b.endSeconds;
            result.bars.push_back(std::move(b));
        }
        return true;
    }

public:
    explicit Reader(const QByteArray &input) : xml(input) {}
    bool run(Score &out, QString &error)
    {
        if (!readXml()) {
            error = xml.hasError()
                ? QStringLiteral("谱面 XML 第 %1 行：%2").arg(xml.lineNumber()).arg(xml.errorString())
                : QStringLiteral("未找到 MuseScore 总谱小节。");
            return false;
        }
        if (!timeMeasures() || !unfold()) {
            error = QStringLiteral("小节时值、编号或反复结构异常，无法生成时间尺。");
            return false;
        }
        out = std::move(result);
        error.clear();
        return true;
    }
};

} // namespace

bool parseScore(const QByteArray &mscx, Score &out, QString &error)
{
    if (mscx.isEmpty() || mscx.size() > 128 * 1024 * 1024) {
        error = QStringLiteral("谱面 XML 为空或超过 128 MiB。");
        return false;
    }
    return Reader(mscx).run(out, error);
}

} // namespace tempoaxis
