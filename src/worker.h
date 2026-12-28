#pragma once

#include <QDeadlineTimer>
#include <QMap>
#include <QMutex>
#include <QObject>
#include <QTimer>
#include <memory>
#include <optional>

#include "id14.h"

// What can be read from the interface.
struct Reading {
    double speakersDb = 0;
    quint32 switches = 0; // one bit per id14::Switch
    // One bit per mic with its +10 dB boost on, or nothing if they can't be read.
    std::optional<quint32> boosts;
    // The headphone level was changed on the interface. Its new value can't
    // be read, only that it changed.
    bool headphonesTouched = false;
    // The last write that had reached the interface before this was read.
    quint64 sequence = 0;
};
Q_DECLARE_METATYPE(Reading)

// Owns all USB traffic, on its own thread, so a slow interface never freezes
// the window.
class Worker : public QObject {
    Q_OBJECT

public:
    using Writes = QMap<quint32, QByteArray>; // id14::Address::key() to data

    explicit Worker(std::shared_ptr<id14::Transport> transport);

    // Safe from any thread. A control written again before the last value went
    // out is sent once, with the newest value. Returns the write's sequence.
    quint64 post(const Writes &writes);

public slots:
    void open();
    void close();
    void setPollInterval(int ms); // 0 stops

signals:
    void opened(int result, const QString &connection, const Reading &reading);
    void read(const Reading &reading);
    void lost();
    void failed(); // the interface is there but refused or ignored a request

private:
    void flush();
    void poll();
    bool take(Reading *reading);
    bool drainChanges(bool *headphones);
    void drop();

    std::shared_ptr<id14::Transport> m_transport;
    QTimer m_timer;
    bool m_open = false;
    int m_errors = 0;
    bool m_boosts = true;
    QDeadlineTimer m_echo;
    QMutex m_mutex;
    Writes m_pending;
    bool m_scheduled = false;
    quint64 m_posted = 0;
    quint64 m_flushed = 0;
};
