#pragma once
#include "timebase.h"
#include <QHash>
#include <QProcess>
#include <QTimer>
#include <functional>

namespace tempoaxis {
struct Reply {
    QList<QByteArray> data;
    QByteArray error;
    bool ok() const {return error.isEmpty();}
    QString message() const;
    int number(int i) const {return data.value(i).toInt();}
};

class Bridge final : public QObject {
public:
    using Handler=std::function<void(const Reply &)>;
    explicit Bridge(const QString &home, QObject *parent);
    ~Bridge() override;
    void request(const QByteArray &fields,Handler handler);
    void shutdown();
    bool busy() const { return !pending.isEmpty(); }
private:
    QString script;
    QProcess worker;
    QTimer deadline;
    int next = 0;
    QHash<int,Handler> pending;
    void drain();
    void fail(const QByteArray &error);
};
} // namespace tempoaxis
