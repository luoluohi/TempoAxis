#include "../src/score.h"

#include <QCoreApplication>
#include <QFile>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace tempoaxis;
namespace {

void check(bool ok, const char *what, int line)
{
    if (!ok) {
        std::fprintf(stderr, "score_test.cpp:%d failed: %s\n", line, what);
        std::exit(1);
    }
}
#define CHECK(c) check(bool(c), #c, __LINE__)

bool near(double a, double b) { return std::abs(a - b) < 1e-7; }
QByteArray scoreXml(const QByteArray &measures)
{
    return "<museScore version=\"4.70\"><Score><Staff id=\"1\">" + measures +
           "</Staff></Score></museScore>";
}

Score parse(const QByteArray &data)
{
    Score s;
    QString error;
    if (!parseScore(data, s, error)) {
        std::fprintf(stderr, "%s\n", qPrintable(error));
        std::exit(1);
    }
    CHECK(error.isEmpty());
    CHECK(!s.bars.isEmpty());
    double end = 0;
    for (const Bar &b : s.bars) {
        CHECK(near(b.seconds, end));
        CHECK(b.endSeconds > b.seconds);
        CHECK(!b.beats.isEmpty());
        CHECK(near(b.beats.first().seconds, b.seconds));
        double previous = -1;
        int k = 0;
        for (const Beat &beat : b.beats) {
            CHECK(beat.beat == ++k);
            CHECK(beat.seconds > previous && beat.seconds < b.endSeconds);
            previous = beat.seconds;
        }
        end = b.endSeconds;
    }
    CHECK(near(s.duration, end));
    return s;
}

void structure()
{
    auto s = parse(R"(<museScore version="4.00"><Score>
      <Part><Staff id="1"><Measure/></Staff></Part>
      <Staff id="1"><Measure len="1/8"><irregular>1</irregular><voice>
        <TimeSig><sigN>6</sigN><sigD>8</sigD></TimeSig>
        <Tempo><tempo>1.5</tempo></Tempo></voice></Measure>
        <Measure><voice>
          <RehearsalMark><text><b> A </b>&amp; B</text></RehearsalMark>
          <Chord><dots>1</dots><durationType>quarter</durationType></Chord>
          <Tempo><tempo>3</tempo></Tempo>
          <RehearsalMark><text>Middle</text></RehearsalMark>
        </voice></Measure>
        <Measure><multiMeasureRest>2</multiMeasureRest></Measure>
        <Measure><noOffset>2</noOffset></Measure></Staff>
      <Staff id="2"><Measure/><Measure><voice>
          <RehearsalMark><text>A &amp; B</text></RehearsalMark>
        </voice></Measure><Measure><voice>
          <RehearsalMark><text>Lower staff</text></RehearsalMark>
        </voice></Measure></Staff>
      <Score><Staff id="1"><Measure/></Staff></Score>
      </Score></museScore>)");
    CHECK(s.warnings.isEmpty());
    CHECK(s.bars.size() == 3 && s.marks.size() == 3);
    CHECK(s.bars[0].number == 0 && s.bars[0].beats.size() == 1);
    CHECK(s.bars[1].number == 1 && s.bars[1].beats.size() == 6);
    CHECK(s.bars[2].number == 4 && s.bars[2].beats.size() == 6);
    CHECK(near(s.bars[1].seconds, 1.0 / 3));
    CHECK(near(s.bars[1].beats[4].seconds, 1.5));
    CHECK(near(s.duration, 1.0 / 3 + 2.5));
    CHECK(s.marks[0].name == "A & B" && s.marks[0].bar == 1);
    CHECK(s.marks[1].name == "Middle" && near(s.marks[1].seconds, 4.0 / 3));
    CHECK(s.marks[2].name == "Lower staff" && s.marks[2].bar == 4);
}

void inBar()
{
    auto s = parse(scoreXml(R"(<Measure><voice>
      <Tempo><tempo>1</tempo></Tempo>
      <Chord><acciaccatura/><durationType>eighth</durationType></Chord>
      <Tuplet><normalNotes>2</normalNotes><actualNotes>3</actualNotes></Tuplet>
      <Chord><durationType>eighth</durationType></Chord>
      <Chord><durationType>eighth</durationType></Chord>
      <Chord><durationType>eighth</durationType></Chord><endTuplet/>
      <location><fractions>-1/8</fractions></location>
      <RehearsalMark><text>Off beat</text></RehearsalMark>
      <location><fractions>1/8</fractions></location>
      <Tempo><tempo>2</tempo></Tempo>
      <Rest><durationType>quarter</durationType></Rest>
      <Tempo><play>0</play><tempo>4</tempo></Tempo>
      <Fermata><timeStretch>2</timeStretch></Fermata>
      <Chord><durationType>quarter</durationType></Chord>
      <RehearsalMark><text>Last beat</text></RehearsalMark>
    </voice></Measure>)"));
    CHECK(s.marks.size() == 2);
    CHECK(near(s.marks[0].seconds, 0.5));
    // MuseScore releases a fermata one internal tick before the next onset.
    CHECK(near(s.marks[1].seconds, 2.5 - 1.0 / 960));
    CHECK(near(s.duration, 3.0 - 1.0 / 960));
}

void tempoCurve()
{
    auto s = parse(scoreXml(R"(
      <Measure len="1/4"><irregular>1</irregular></Measure>
      <Measure><voice><Tempo><tempo>1</tempo></Tempo>
        <Spanner type="GradualTempoChange">
          <GradualTempoChange><tempoChangeType>accelerando</tempoChangeType>
            <tempoChangeFactor>2</tempoChangeFactor></GradualTempoChange>
          <next><location><measures>2</measures></location></next>
        </Spanner></voice></Measure>
      <Measure><LayoutBreak><subtype>section</subtype><pause>2</pause></LayoutBreak></Measure>
      <Measure><voice><Tempo><tempo>4</tempo></Tempo></voice></Measure>)"));
    CHECK(near(s.bars[1].seconds, 1));
    double expected = 1;
    for (int i = 0; i < 8; ++i) expected += 1.0 / (1 + i / 8.0);
    CHECK(near(s.bars[3].seconds, expected + 2));
    CHECK(near(s.duration, expected + 3));
    CHECK(s.warnings.isEmpty());
}

void repeats()
{
    auto s = parse(scoreXml(R"(
      <Measure><startRepeat/><voice>
        <RehearsalMark><text>A</text></RehearsalMark>
        <Rest><durationType>half</durationType></Rest><Tempo><tempo>1</tempo></Tempo>
      </voice></Measure>
      <Measure><endRepeat>2</endRepeat><voice>
        <Spanner type="Volta"><Volta><endings>1</endings></Volta>
          <next><location><measures>1</measures></location></next></Spanner>
      </voice></Measure>
      <Measure><voice>
        <Spanner type="Volta"><Volta><endings>2</endings></Volta>
          <next><location><measures>1</measures></location></next></Spanner>
        <RehearsalMark><text>B</text></RehearsalMark>
      </voice></Measure>)"));
    CHECK(s.bars.size() == 4 && s.marks.size() == 3);
    CHECK(s.bars[0].number == 1 && s.bars[1].number == 2);
    CHECK(s.bars[2].number == 1 && s.bars[3].number == 3);
    CHECK(near(s.marks[1].seconds, 7.0));
    CHECK(near(s.marks[2].seconds, 10.0));
    CHECK(near(s.duration, 14.0));
    CHECK(parse(scoreXml("<Measure><endRepeat>3</endRepeat></Measure>")).bars.size() == 3);
    // A tempo changed inside ending 1 must not leak into ending 2.
    auto chained = parse(scoreXml(R"(
      <Measure><Tempo><tempo>2</tempo></Tempo></Measure>
      <Measure><endRepeat>2</endRepeat><Tempo><tempo>1</tempo></Tempo>
        <Spanner type="Volta"><Volta><endings>1</endings></Volta>
          <next><location><measures>1</measures></location></next></Spanner></Measure>
      <Measure><endRepeat>2</endRepeat>
        <Spanner type="Volta"><Volta><endings>2</endings></Volta>
          <next><location><measures>1</measures></location></next></Spanner></Measure>
      <Measure/>)"));
    CHECK(chained.bars.size() == 6);
    CHECK(chained.bars[3].number == 3 && chained.bars[4].number == 1);
    CHECK(near(chained.duration, 14.0 - 1.0 / 960));
}

void directions()
{
    auto s = parse(scoreXml(R"(
      <Measure><Tempo><tempo>2</tempo></Tempo></Measure>
      <Measure><Marker><label>segno</label></Marker>
        <RehearsalMark><text>A</text></RehearsalMark></Measure>
      <Measure><Marker><label>coda</label></Marker></Measure>
      <Measure><Jump><jumpTo>segno</jumpTo><playUntil>coda</playUntil>
        <continueAt>codab</continueAt></Jump></Measure>
      <Measure><Marker><label>codab</label></Marker></Measure>
      <Measure/>)"));
    CHECK(s.warnings.isEmpty());
    const int order[] = {1, 2, 3, 4, 2, 3, 5, 6};
    CHECK(s.bars.size() == 8 && s.marks.size() == 2);
    for (int i = 0; i < s.bars.size(); ++i) CHECK(s.bars[i].number == order[i]);
    CHECK(near(s.marks[1].seconds, 8.0));
    CHECK(near(s.duration, 16.0));
    auto dc = parse(scoreXml(R"(
      <Measure/><Measure><endRepeat>2</endRepeat></Measure>
      <Measure><Marker><label>fine</label></Marker></Measure>
      <Measure><Jump><jumpTo>start</jumpTo><playUntil>fine</playUntil></Jump></Measure>
      <Measure/>)"));
    CHECK(dc.bars.size() == 9 && dc.bars.last().number == 3);
    auto bad = parse(scoreXml("<Measure><Tempo><tempo>1</tempo></Tempo>"
                              "<Jump><jumpTo>missing</jumpTo></Jump></Measure>"));
    CHECK(bad.bars.size() == 1 && !bad.warnings.isEmpty());
}

void invalidData()
{
    QString error;
    Score original = parse(scoreXml("<Measure/>"));
    CHECK(near(original.duration, 2.0));
    CHECK(!original.warnings.isEmpty());
    const QByteArray cases[] = {
        {}, "<bad/>", "<museScore><Score><Staff><Measure>",
        "<!DOCTYPE museScore><museScore><Score><Staff><Measure/></Staff></Score></museScore>",
        scoreXml("<Measure/>") + "<extra/>", scoreXml("<Measure len='1/0'/>"),
        scoreXml("<Measure><TimeSig><sigD>0</sigD></TimeSig></Measure>"),
        scoreXml("<Measure><Tempo><tempo>0</tempo></Tempo></Measure>"),
        scoreXml("<Measure><Tempo><tempo>nan</tempo></Tempo></Measure>"),
        scoreXml("<Measure><Tuplet><actualNotes>0</actualNotes></Tuplet></Measure>"),
        scoreXml("<Measure><RehearsalMark><text>" + QByteArray(4097, 'a') +
                 "</text></RehearsalMark></Measure>"),
        scoreXml("<Measure><Spanner type='GradualTempoChange'><GradualTempoChange>"
                 "<tempoChangeType>accelerando</tempoChangeType></GradualTempoChange>"
                 "<next><location><measures>2147483647</measures></location></next>"
                 "</Spanner></Measure>"),
        scoreXml("<Measure><endRepeat>70000</endRepeat></Measure>"),
        scoreXml("<Measure><noOffset>-2147483648</noOffset></Measure>")
    };
    for (const auto &data : cases) {
        CHECK(!parseScore(data, original, error));
        CHECK(!error.isEmpty());
        CHECK(original.bars.size() == 1 && near(original.duration, 2.0));
    }
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

void compareMpos(const Score &s, const QString &path)
{
    QXmlStreamReader ref(readFile(path));
    int i = 0;
    double maxDelta = 0;
    while (!ref.atEnd()) {
        ref.readNext();
        if (!ref.isStartElement() || ref.name() != "event") continue;
        CHECK(i < s.bars.size());
        const int millis = ref.attributes().value("position").toInt();
        const double delta = std::abs(millis - s.bars[i++].seconds * 1000);
        maxDelta = std::max(maxDelta, delta);
        if (delta > 0.5) std::fprintf(stderr, "bar index %d: expected %d ms, actual %.6f ms\n",
                                      i - 1, millis, s.bars[i - 1].seconds * 1000);
    }
    CHECK(!ref.hasError() && i == s.bars.size());
    CHECK(maxDelta <= 0.5);
    std::printf("MuseScore mpos: %d positions match to nearest ms, max delta %.6f ms.\n", i, maxDelta);
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    structure();
    inBar();
    tempoCurve();
    repeats();
    directions();
    invalidData();
    const auto args = app.arguments();
    if (args.size() == 4 && args[1] == "--mpos") compareMpos(parse(readFile(args[2])), args[3]);
    else if (args.size() != 1) return 2;
    std::puts("score tests passed");
}
