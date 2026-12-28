#include "worker.h"

#include <QThread>
#include <QtEndian>

#include "taper.h"

// How long after a headphone write a reported change is taken for its echo.
static constexpr int EchoMs = 1000;

Worker::Worker(std::shared_ptr<id14::Transport> transport) : m_transport(std::move(transport)), m_timer(this) {
    connect(&m_timer, &QTimer::timeout, this, &Worker::poll);
}

quint64 Worker::post(const Writes &writes) {
    QMutexLocker lock(&m_mutex);
    for (auto it = writes.begin(); it != writes.end(); ++it)
        m_pending[it.key()] = it.value();
    if (!m_scheduled) {
        m_scheduled = true;
        QMetaObject::invokeMethod(this, &Worker::flush, Qt::QueuedConnection);
    }
    return ++m_posted;
}

void Worker::open() {
    if (m_open)
        return;
    {
        // Nothing meant for an earlier connection may reach this one.
        QMutexLocker lock(&m_mutex);
        m_pending.clear();
    }
    m_errors = 0;
    m_boosts = true;
    m_echo = QDeadlineTimer();
    Reading reading;
    int result = m_transport->open();
    if (result == id14::Transport::Opened) {
        m_open = true;
        if (!take(&reading)) {
            result = m_transport->lost() ? id14::Transport::Missing : id14::Transport::Failed;
            m_open = false;
            m_transport->close();
        }
    }
    emit opened(result, m_open ? m_transport->connection() : QString(), reading);
}

void Worker::close() {
    if (m_open) {
        flush();
        // Collect the echo of a last headphone write, or the next start would
        // find it waiting and take it for the knob.
        bool ignored = false;
        while (!m_echo.hasExpired() && drainChanges(&ignored))
            QThread::msleep(50);
    }
    m_open = false;
    m_transport->close();
}

void Worker::setPollInterval(int ms) {
    if (ms > 0)
        m_timer.start(ms);
    else
        m_timer.stop();
}

void Worker::flush() {
    Writes writes;
    quint64 sequence;
    {
        QMutexLocker lock(&m_mutex);
        writes.swap(m_pending);
        m_scheduled = false;
        sequence = m_posted;
    }
    if (!m_open) {
        m_flushed = sequence;
        return;
    }
    bool refused = false;
    for (auto it = writes.begin(); it != writes.end(); ++it) {
        if (m_transport->set(id14::Address::fromKey(it.key()), it.value()))
            continue;
        if (m_transport->lost()) {
            drop();
            return;
        }
        refused = true;
    }
    m_flushed = sequence;
    // The interface may report our own headphone write as a change, some time
    // later, and that must not be taken for a hand on the knob.
    if (writes.contains(id14::headphones(0).key()))
        m_echo.setRemainingTime(EchoMs);
    if (refused)
        emit failed();
}

void Worker::poll() {
    if (!m_open)
        return;
    Reading reading;
    if (take(&reading)) {
        m_errors = 0;
        emit read(reading);
    } else if (m_transport->lost()) {
        drop();
    } else if (++m_errors == 5) {
        emit failed();
    }
}

bool Worker::take(Reading *reading) {
    reading->sequence = m_flushed;
    const auto level = m_transport->get(id14::speakers(), 2);
    if (!level)
        return false;
    reading->speakersDb = qFromLittleEndian<qint16>(level->constData()) / 256.0;
    for (int which = 0; which < id14::SwitchCount; ++which) {
        const auto on = m_transport->get(id14::monitorSwitch(which), 1);
        if (!on)
            return false;
        if (on->at(0))
            reading->switches |= 1u << which;
    }
    // The mixer works without these, so a refusal only leaves them out.
    quint32 boosts = 0;
    for (int channel = 0; m_boosts && channel < id14::MicChannels; ++channel) {
        const auto on = m_transport->get(id14::inputBoost(channel), 2);
        if (!on && m_transport->lost())
            return false;
        if (!on)
            m_boosts = false;
        else if (on->at(0) || on->at(1))
            boosts |= 1u << channel;
    }
    if (m_boosts)
        reading->boosts = boosts;
    if (!drainChanges(&reading->headphonesTouched))
        return false;
    if (!m_echo.hasExpired())
        reading->headphonesTouched = false;
    return true;
}

bool Worker::drainChanges(bool *headphones) {
    // The interface queues one entry per change made on its front panel:
    // control, channel, unused, entity. All 0xff means the queue is empty.
    for (int i = 0; i < 64; ++i) {
        const auto entry = m_transport->get(id14::changeQueue(), 4);
        if (!entry)
            return false;
        const auto *bytes = reinterpret_cast<const uchar *>(entry->constData());
        if (bytes[0] == 0xff && bytes[3] == 0xff)
            return true;
        if (bytes[3] == 0x0a && bytes[0] == 0x02 && (bytes[1] == 5 || bytes[1] == 6))
            *headphones = true;
    }
    return true;
}

void Worker::drop() {
    m_open = false;
    m_transport->close();
    emit lost();
}
