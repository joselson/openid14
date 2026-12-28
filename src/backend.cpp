#include "backend.h"

#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QWindow>
#include <algorithm>
#include <array>

#include "taper.h"

using namespace id14;

namespace {

Control::Level readLevel(const QJsonObject &from) {
    Control::Level level;
    level.known = from.value("db").isDouble();
    const double db = from.value("db").toDouble(taper::Silence);
    level.db = db > taper::Floor ? std::min(db, 0.0) : taper::Silence;
    level.muted = from.value("muted").toBool();
    level.pan = qBound(-1.0, from.value("pan").toDouble(), 1.0);
    level.resume = from.value("resume").toBool();
    level.solo = from.value("solo").toBool();
    return level;
}

QJsonObject written(const Control::Level &level) {
    QJsonObject to;
    if (level.known)
        to["db"] = level.db;
    to["muted"] = level.muted;
    to["pan"] = level.pan;
    if (level.resume)
        to["resume"] = true;
    return to;
}

QString stripKey(const Control *strip) { return strip->kind() + QString::number(strip->number()); }

bool writeFile(const QString &path, const QJsonObject &content) {
    QDir().mkpath(QFileInfo(path).path());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(content).toJson()) >= 0 && file.commit())
        return true;
    qWarning("cannot save %s: %s", qPrintable(path), qPrintable(file.errorString()));
    return false;
}

} // namespace

Backend::Backend(std::shared_ptr<Transport> transport, const QString &stateFile, const QString &bootId,
                 const QString &presetsFile, QObject *parent)
    : QObject(parent), m_worker(new Worker(std::move(transport))), m_stateFile(stateFile), m_bootId(bootId),
      m_presetsFile(presetsFile) {
    qRegisterMetaType<Reading>();
    auto strip = [this](const QString &kind, int number, const QList<int> &channels) {
        m_strips << new Control(kind, number, channels, this);
    };
    strip("mic", 1, {0});
    strip("mic", 2, {1});
    strip("computer", 1, {10, 11});
    strip("computer", 3, {12, 13});
    strip("computer", 5, {14, 15});
    for (int i = 0; i < 8; ++i)
        strip("digital", i + 1, {2 + i});
    m_headphones = new Control("headphones", 0, {}, this);
    m_speakers = new Control("speakers", 0, {}, this);

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(500);
    connect(&m_saveTimer, &QTimer::timeout, this, &Backend::save);
    // On plug-in the system first sets permissions and restores its own saved
    // mixer values; wait for both, or they would undo or refuse ours.
    m_settleTimer.setSingleShot(true);
    m_settleTimer.setInterval(1500);
    connect(&m_settleTimer, &QTimer::timeout, this, &Backend::retry);

    for (Control *control : std::as_const(m_strips)) {
        auto sendStrip = [this, control] {
            Worker::Writes writes;
            addStrip(&writes, control, m_mix);
            send(writes);
            emit hearMicChanged();
        };
        connect(control, &Control::levelEdited, this, sendStrip);
        connect(control, &Control::muteEdited, this, sendStrip);
        connect(control, &Control::soloEdited, this, [this, control] {
            Worker::Writes writes;
            applySolo(m_mix, &writes);
            addStrip(&writes, control, m_mix);
            send(writes);
            emit hearMicChanged();
        });
        connect(control, &Control::boostEdited, this, [this, control] {
            Worker::Writes writes;
            addBoost(&writes, control);
            send(writes);
        });
        connect(control, &Control::phaseEdited, this, [this, control] {
            Worker::Writes writes;
            for (int channel : control->channels())
                writes[channelPhase(channel).key()] = QByteArray(1, control->phase() ? 1 : 0);
            send(writes);
        });
    }
    auto sendHeadphones = [this] {
        Worker::Writes writes;
        addHeadphones(&writes);
        send(writes);
        m_headphonesSent = m_sent;
    };
    connect(m_headphones, &Control::levelEdited, this, sendHeadphones);
    connect(m_headphones, &Control::muteEdited, this, sendHeadphones);
    connect(m_speakers, &Control::levelEdited, this,
            [this] { send({{id14::speakers().key(), levelBytes(m_speakers->db())}}); });
    // The interface has a real mute for the speakers, which keeps their level.
    connect(m_speakers, &Control::muteEdited, this,
            [this] { send({{monitorSwitch(Mute).key(), QByteArray(1, m_speakers->muted() ? 1 : 0)}}); });

    load();
    loadPresets();

    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &Worker::opened, this, &Backend::opened);
    connect(m_worker, &Worker::read, this, &Backend::take);
    connect(m_worker, &Worker::lost, this, [this] { setStatus("missing"); });
    connect(m_worker, &Worker::failed, this, [this] {
        m_troubled = true;
        emit statusChanged();
    });
    m_thread.start();
    QMetaObject::invokeMethod(m_worker, &Worker::open);
}

Backend::~Backend() {
    // Solo is for listening for a moment, so it doesn't outlast the window.
    if (connected() && clearSolos())
        save();
    if (m_saveTimer.isActive())
        save();
    // The last writes go out before the interface is let go.
    QMetaObject::invokeMethod(m_worker, &Worker::close, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
}

QString Backend::defaultStateFile() {
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (!QDir::isAbsolutePath(state))
        state = QDir::homePath() + "/.local/state";
    return state + "/openid14/state.json";
}

QString Backend::currentBootId() {
    QFile file("/proc/sys/kernel/random/boot_id");
    return file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.readAll().trimmed()) : QString();
}

QList<QObject *> Backend::strips() const { return QList<QObject *>(m_strips.begin(), m_strips.end()); }

void Backend::watch(QWindow *window) { window->installEventFilter(this); }

bool Backend::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::Expose) {
        const bool exposed = static_cast<QWindow *>(watched)->isExposed();
        if (exposed != m_exposed) {
            m_exposed = exposed;
            emit exposedChanged();
        }
    }
    return QObject::eventFilter(watched, event);
}

void Backend::setMix(int mix) {
    if (mix < 0 || mix >= MixCount || mix == m_mix)
        return;
    m_mix = mix;
    for (Control *strip : std::as_const(m_strips)) {
        strip->m_mix = mix;
        emit strip->changed();
    }
    emit mixChanged();
}

bool Backend::hearMic() const {
    for (const Control *strip : m_strips)
        for (int mix = 0; strip->isMic() && mix < MixCount; ++mix)
            if (strip->wanted(mix))
                return true;
    return false;
}

void Backend::toggleHearMic() {
    if (!connected())
        return;
    if (hearMic()) {
        silenceMics();
    } else {
        // Bring back what was heard before; failing that, any mic with a level
        // in the main mix; failing that, the first mic, quietly.
        auto unmute = [this](auto wanted) {
            bool any = false;
            for (Control *strip : std::as_const(m_strips)) {
                for (int mix = 0; strip->isMic() && mix < MixCount; ++mix) {
                    Control::Level &level = strip->m_levels[mix];
                    if (level.known && level.db > taper::Floor && wanted(level, mix)) {
                        level.muted = false;
                        level.resume = false;
                        any = true;
                    }
                }
            }
            return any;
        };
        if (!unmute([](const Control::Level &level, int) { return level.resume; })
            && !unmute([](const Control::Level &, int mix) { return mix == MainMix; })) {
            Control::Level &level = m_strips.first()->m_levels[MainMix];
            level.db = -20.0;
            level.known = true;
            level.muted = false;
        }
        Worker::Writes writes;
        for (const Control *strip : std::as_const(m_strips))
            for (int mix = 0; strip->isMic() && mix < MixCount; ++mix)
                if (strip->wanted(mix))
                    addStrip(&writes, strip, mix);
        send(writes);
    }
    for (Control *strip : std::as_const(m_strips))
        if (strip->isMic())
            emit strip->changed();
    emit hearMicChanged();
}

// Also covers a mic whose level was never set here: it may well be audible.
void Backend::silenceMics() {
    Worker::Writes writes;
    std::array<bool, MixCount> soloEnded{};
    for (Control *strip : std::as_const(m_strips)) {
        for (int mix = 0; strip->isMic() && mix < MixCount; ++mix) {
            Control::Level &level = strip->m_levels[mix];
            if (strip->wanted(mix))
                level.resume = true;
            level.muted = true;
            soloEnded[mix] |= level.solo;
            level.solo = false;
        }
    }
    for (int mix = 0; mix < MixCount; ++mix) {
        if (soloEnded[mix])
            applySolo(mix, &writes);
        for (const Control *strip : std::as_const(m_strips))
            if (strip->isMic())
                addStrip(&writes, strip, mix);
    }
    send(writes);
}

// Silences the channels that aren't on solo while any is, and brings them back
// once none is.
void Backend::applySolo(int mix, Worker::Writes *writes) {
    const bool any = std::any_of(m_strips.cbegin(), m_strips.cend(),
                                 [mix](const Control *strip) { return strip->m_levels[mix].solo; });
    for (Control *strip : std::as_const(m_strips)) {
        Control::Level &level = strip->m_levels[mix];
        const bool cut = any && !level.solo;
        // One never set here needs a level to be heard at, or to come back to.
        const bool presume = any && !level.known && strip->kind() == "computer";
        if (level.cut == cut && !presume)
            continue;
        level.cut = cut;
        if (presume) {
            level.db = strip->presumed();
            level.known = true;
        }
        addStrip(writes, strip, mix);
        emit strip->changed();
    }
}

// Ends every solo and gives the others their sound back. True if there was one.
bool Backend::clearSolos() {
    Worker::Writes writes;
    bool any = false;
    for (int mix = 0; mix < MixCount; ++mix) {
        bool here = false;
        for (Control *strip : std::as_const(m_strips)) {
            if (!strip->m_levels[mix].solo)
                continue;
            here = true;
            strip->m_levels[mix].solo = false;
            addStrip(&writes, strip, mix);
            emit strip->changed();
        }
        if (here)
            applySolo(mix, &writes);
        any |= here;
    }
    if (any) {
        send(writes);
        emit hearMicChanged();
    }
    return any;
}

void Backend::toggle(Switch which) {
    if (!connected())
        return;
    m_switches ^= 1u << which;
    send({{monitorSwitch(which).key(), QByteArray(1, on(which) ? 1 : 0)}});
    emit switchesChanged();
}

void Backend::follow(int intervalMs) {
    QMetaObject::invokeMethod(m_worker, [worker = m_worker, intervalMs] { worker->setPollInterval(intervalMs); });
}

void Backend::retry() {
    if (!connected())
        QMetaObject::invokeMethod(m_worker, &Worker::open);
}

void Backend::arrived() {
    if (!connected())
        setStatus("connecting");
    m_settleTimer.start();
}

void Backend::left() {
    m_settleTimer.stop();
    QMetaObject::invokeMethod(m_worker, &Worker::close);
    setStatus("missing");
}

void Backend::setStatus(const QString &status) {
    m_status = status;
    m_troubled = false;
    emit statusChanged();
}

void Backend::opened(int result, const QString &connection, const Reading &reading) {
    switch (result) {
    case Transport::Opened: break;
    case Transport::Missing: setStatus("missing"); return;
    case Transport::Denied: setStatus("denied"); return;
    case Transport::Busy: setStatus("busy"); return;
    default: setStatus("failed"); return;
    }
    setStatus("connected");
    const QString now = m_bootId + ' ' + connection;
    if (m_remembered && now != m_connection) {
        restore(reading);
    } else {
        take(reading);
        // Left over from a window that ended without closing.
        clearSolos();
    }
    m_connection = now;
    m_remembered = true;
    save();
}

void Backend::take(const Reading &reading) {
    // A knob turned after our last headphone write leaves its level unknown.
    // The old one is forgotten, or it could come back later, too loud.
    if (reading.headphonesTouched && reading.sequence >= m_headphonesSent) {
        m_headphones->m_levels[0] = {};
        m_headphones->m_touched = true;
        emit m_headphones->changed();
        m_saveTimer.start();
    }
    // Read before our last write arrived, so it would undo what was just set.
    if (reading.sequence < m_sent)
        return;
    Control::Level &speakers = m_speakers->m_levels[0];
    const bool muted = reading.switches & (1u << Mute);
    if (!speakers.known || taper::toRaw(speakers.db) != taper::toRaw(reading.speakersDb) || speakers.muted != muted) {
        speakers.db = reading.speakersDb > taper::Floor ? reading.speakersDb : taper::Silence;
        speakers.known = true;
        speakers.muted = muted;
        emit m_speakers->changed();
        m_saveTimer.start();
    }
    for (Control *strip : std::as_const(m_strips)) {
        std::optional<bool> boost;
        if (reading.boosts && strip->isMic())
            boost = *reading.boosts & (1u << strip->channels().first());
        if (strip->m_boost != boost) {
            strip->m_boost = boost;
            emit strip->changed();
            m_saveTimer.start();
        }
    }
    if (reading.switches != m_switches) {
        m_switches = reading.switches;
        emit switchesChanged();
        m_saveTimer.start();
    }
}

// A new connection: the interface forgot its levels, so give it ours back.
void Backend::restore(const Reading &reading) {
    Worker::Writes writes;
    clearSolos();
    silenceMics();
    for (const Control *strip : std::as_const(m_strips)) {
        for (int mix = 0; mix < MixCount; ++mix)
            if (!strip->isMic() && (strip->m_levels[mix].known || strip->m_levels[mix].muted))
                addStrip(&writes, strip, mix);
        if (strip->phase())
            for (int channel : strip->channels())
                writes[channelPhase(channel).key()] = QByteArray(1, 1);
    }

    for (Control *strip : std::as_const(m_strips)) {
        if (!strip->isMic())
            continue;
        if (!reading.boosts)
            strip->m_boost.reset();
        else if (strip->m_boost)
            addBoost(&writes, strip);
        else
            strip->m_boost = *reading.boosts & (1u << strip->channels().first());
    }

    // A level already set by hand since the interface was plugged in wins.
    if (reading.headphonesTouched) {
        m_headphones->m_levels[0] = {};
        m_headphones->m_touched = true;
    } else {
        m_headphones->m_touched = false;
        if (m_headphones->known() || m_headphones->muted()) {
            addHeadphones(&writes);
            m_headphonesSent = 0;
        }
    }
    Control::Level &speakers = m_speakers->m_levels[0];
    if (speakers.known && !(reading.speakersDb > taper::Floor)) {
        writes[id14::speakers().key()] = levelBytes(speakers.db);
    } else {
        speakers.db = reading.speakersDb > taper::Floor ? reading.speakersDb : taper::Silence;
        speakers.known = true;
    }

    // Talkback opens a mic, so it always starts off.
    m_switches &= ~(1u << Talk);
    for (int which = 0; which < SwitchCount; ++which)
        writes[monitorSwitch(which).key()] = QByteArray(1, on(Switch(which)) ? 1 : 0);
    speakers.muted = on(Mute);

    send(writes);
    m_headphonesSent = m_sent;
    for (Control *strip : std::as_const(m_strips))
        emit strip->changed();
    emit m_headphones->changed();
    emit m_speakers->changed();
    emit switchesChanged();
    emit hearMicChanged();
}

void Backend::addStrip(Worker::Writes *writes, const Control *strip, int mix) const {
    const Control::Level &level = strip->m_levels[mix];
    const double db = level.quiet() ? taper::Silence : level.db;
    const QList<int> &channels = strip->channels();
    for (int i = 0; i < channels.size(); ++i) {
        for (int side = 0; side < 2; ++side) {
            // Each half of a stereo pair plays on its own side only.
            const bool crossed = channels.size() == 2 && i != side;
            (*writes)[mixerCell(channels[i], mix, side).key()] =
                levelBytes(crossed ? taper::Silence : taper::panned(db, level.pan, side));
        }
    }
}

void Backend::addBoost(Worker::Writes *writes, const Control *mic) const {
    (*writes)[inputBoost(mic->channels().first()).key()] = boostBytes(mic->boost());
}

void Backend::addHeadphones(Worker::Writes *writes) const {
    const double db = m_headphones->muted() ? taper::Silence : m_headphones->db();
    for (int side = 0; side < 2; ++side)
        (*writes)[id14::headphones(side).key()] = levelBytes(db);
}

void Backend::send(const Worker::Writes &writes) {
    // Speaker mute is a switch as well as part of the speakers' control.
    if (writes.contains(monitorSwitch(Mute).key()))
        m_switches = m_speakers->muted() ? m_switches | 1u << Mute : m_switches & ~(1u << Mute);
    if (!connected())
        return;
    m_sent = m_worker->post(writes);
    m_saveTimer.start();
}

void Backend::load() {
    QFile file(m_stateFile);
    if (m_stateFile.isEmpty() || !file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject state = QJsonDocument::fromJson(file.readAll()).object();
    if (state.value("version").toInt() != 1)
        return;
    const QJsonObject strips = state.value("strips").toObject();
    for (Control *strip : std::as_const(m_strips)) {
        const QJsonObject saved = strips.value(stripKey(strip)).toObject();
        const QJsonArray mixes = saved.value("mixes").toArray();
        for (int mix = 0; mix < MixCount; ++mix)
            strip->m_levels[mix] = readLevel(mixes.at(mix).toObject());
        if (strip->isMic() && saved.value("boost").isBool())
            strip->m_boost = saved.value("boost").toBool();
        strip->m_phase = strip->hasPhase() && saved.value("phase").toBool();
    }
    for (int mix = 0; mix < MixCount; ++mix) {
        const bool any = std::any_of(m_strips.cbegin(), m_strips.cend(),
                                     [mix](const Control *strip) { return strip->m_levels[mix].solo; });
        for (Control *strip : std::as_const(m_strips))
            strip->m_levels[mix].cut = any && !strip->m_levels[mix].solo;
    }
    m_headphones->m_levels[0] = readLevel(state.value("headphones").toObject());
    m_headphones->m_touched = state.value("headphonesTouched").toBool();
    m_speakers->m_levels[0] = readLevel(state.value("speakers").toObject());
    m_switches = quint32(state.value("switches").toInt()) & ((1u << SwitchCount) - 1);
    m_connection = state.value("connection").toString();
    m_remembered = !m_connection.isEmpty();
}

void Backend::save() {
    m_saveTimer.stop();
    // Before the first connection there is nothing worth remembering.
    if (m_stateFile.isEmpty() || !m_remembered)
        return;
    const QJsonObject state{{"version", 1},
                            {"connection", m_connection},
                            {"strips", writtenStrips(true)},
                            {"headphones", written(m_headphones->m_levels[0])},
                            {"headphonesTouched", m_headphones->touched()},
                            {"speakers", written(m_speakers->m_levels[0])},
                            {"switches", int(m_switches)}};
    writeFile(m_stateFile, state);
}

QJsonObject Backend::writtenStrips(bool solos) const {
    QJsonObject strips;
    for (const Control *strip : m_strips) {
        QJsonArray mixes;
        for (const Control::Level &level : strip->m_levels) {
            QJsonObject to = written(level);
            if (solos && level.solo)
                to["solo"] = true;
            mixes << to;
        }
        QJsonObject to{{"mixes", mixes}, {"phase", strip->phase()}};
        if (strip->hasBoost())
            to["boost"] = strip->boost();
        strips[stripKey(strip)] = to;
    }
    return strips;
}

QString Backend::defaultPresetsFile() {
    QString data = qEnvironmentVariable("XDG_DATA_HOME");
    if (!QDir::isAbsolutePath(data))
        data = QDir::homePath() + "/.local/share";
    return data + "/openid14/presets.json";
}

QStringList Backend::presets() const {
    QStringList names = m_presets.keys();
    names.sort(Qt::CaseInsensitive);
    return names;
}

void Backend::loadPresets() {
    QFile file(m_presetsFile);
    if (m_presetsFile.isEmpty() || !file.exists())
        return;
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject all = QJsonDocument::fromJson(file.readAll()).object();
        if (all.value("version").toInt() == 1 && all.value("presets").isObject()) {
            m_presets = all.value("presets").toObject();
            return;
        }
    }
    qWarning("cannot read %s", qPrintable(m_presetsFile));
    m_presetsDamaged = true;
}

bool Backend::writePresets(const QJsonObject &presets) {
    // A file that couldn't be read may still be worth rescuing by hand.
    const QString aside = m_presetsFile + ".damaged";
    bool saved = !m_presetsDamaged || (!QFile::exists(aside) && QFile::rename(m_presetsFile, aside));
    if (saved) {
        m_presetsDamaged = false;
        saved = m_presetsFile.isEmpty() || writeFile(m_presetsFile, {{"version", 1}, {"presets", presets}});
    }
    if (saved)
        m_presets = presets;
    m_presetsTroubled = !saved;
    emit presetsChanged();
    return saved;
}

bool Backend::savePreset(const QString &name) {
    const QString called = name.simplified().left(60);
    if (called.isEmpty())
        return false;
    QJsonObject presets = m_presets;
    presets[called] = QJsonObject{{"strips", writtenStrips(false)}};
    return writePresets(presets);
}

bool Backend::deletePreset(const QString &name) {
    QJsonObject presets = m_presets;
    presets.remove(name);
    return writePresets(presets);
}

void Backend::loadPreset(const QString &name) {
    if (!connected() || !m_presets.contains(name))
        return;
    clearSolos();
    Worker::Writes writes;
    const QJsonObject strips = m_presets.value(name).toObject().value("strips").toObject();
    for (Control *strip : std::as_const(m_strips)) {
        const QJsonObject saved = strips.value(stripKey(strip)).toObject();
        const QJsonArray mixes = saved.value("mixes").toArray();
        for (int mix = 0; mix < MixCount; ++mix) {
            Control::Level level = readLevel(mixes.at(mix).toObject());
            // It didn't know this one either, so it has nothing to say.
            if (!level.known && !level.muted)
                continue;
            level.solo = false;
            strip->m_levels[mix] = level;
            addStrip(&writes, strip, mix);
        }
        if (saved.value("boost").isBool() && strip->hasBoost() && saved.value("boost").toBool() != strip->boost()) {
            strip->m_boost = !strip->boost();
            addBoost(&writes, strip);
        }
        if (saved.contains("phase") && strip->hasPhase() && saved.value("phase").toBool() != strip->phase()) {
            strip->m_phase = !strip->m_phase;
            for (int channel : strip->channels())
                writes[channelPhase(channel).key()] = QByteArray(1, strip->phase() ? 1 : 0);
        }
        emit strip->changed();
    }
    send(writes);
    emit hearMicChanged();
}
