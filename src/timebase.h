#pragma once
#include "score.h"
#include <QString>
#include <cmath>

namespace tempoaxis {
struct Rate {
    int nominal = 0;
    int drop = 0;
    double fps = 0;
    static Rate from(const QString &rate, bool drop);
    qint64 parse(const QString &tc) const;
    QString format(qint64 frame) const;
    qint64 day() const { return (qint64(nominal)*3600 - drop*54)*24; }
};

struct Timeline {
    QByteArray key;
    Rate rate;
    qint64 start = 0;      // Resolve frame number, used for clip-relative origins
    qint64 frames = 0;
    qint64 startCode = 0;  // Actual SMPTE timecode in continuous frame units
    QString currentCode;
    bool valid() const { return !key.isEmpty() && rate.fps > 0 && startCode >= 0; }
    qint64 relative(const QString &tc) const;
    QString code(qint64 frame) const { return rate.format(startCode+frame); }
};
struct Grid {
    const Score *score = nullptr;
    double fps = 0;
    double offsetMs = 0;
    double frameAt(double seconds) const { return (seconds + offsetMs/1000.) * fps; }
    qint64 nearest(double seconds) const { return std::llround(frameAt(seconds)); }
    double secondsAt(double frame) const { return frame/fps - offsetMs/1000.; }
    int indexFor(int bar, int occurrence = 1) const;
    int currentIndex(qint64 frame) const;
    int currentBeat(int index, qint64 frame) const;
    bool resolvePosition(const QString &input, qint64 &frame, QString &error) const;
};
} // namespace tempoaxis
