#pragma once

#include <QByteArray>
#include <QStringList>
#include <QVector>

namespace tempoaxis {

// All times are seconds from the beginning of the score (including rests),
// before applying a clip offset. Each beat list includes the downbeat.
struct Beat {
    double seconds = 0;
    int beat = 1;
};

struct Bar {
    int number = 1;
    double seconds = 0;
    double endSeconds = 0;
    QVector<Beat> beats;
};

struct Mark {
    QString name;
    double seconds = 0;
    int bar = 1;
};

struct Score {
    QVector<Bar> bars; // Playback order. Repeated bars keep their written number.
    QVector<Mark> marks;
    double duration = 0;
    QStringList warnings;
};

// Expects the uncompressed master MSCX file, not a part or a ZIP archive.
// On failure, returns false, sets a diagnostic and leaves out untouched.
bool parseScore(const QByteArray &mscx, Score &out, QString &error);

} // namespace tempoaxis
