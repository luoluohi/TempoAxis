#pragma once
#include "score.h"

namespace tempoaxis {
struct LoadedScore {
    Score score;
    QString path, error;
    QByteArray sha256;
    bool ok() const { return error.isEmpty() && !score.bars.isEmpty(); }
};
bool masterXml(const QByteArray &zip, QByteArray &xml, QString &why);
LoadedScore loadScore(const QString &path);
} // namespace tempoaxis
