#pragma once

#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <memory>

#include "controls.h"
#include "worker.h"

// The mixer's state: what the window shows, what is sent to the interface,
// and what is remembered for next time.
class QWindow;

class Backend : public QObject {
    Q_OBJECT
    // connecting, connected, missing, denied, busy, or failed
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY statusChanged)
    // A request was refused while connected.
    Q_PROPERTY(bool troubled READ troubled NOTIFY statusChanged)
    Q_PROPERTY(QList<QObject *> strips READ strips CONSTANT)
    Q_PROPERTY(QObject *headphones READ headphones CONSTANT)
    Q_PROPERTY(QObject *speakers READ speakers CONSTANT)
    // False while the window is on another workspace or covered.
    Q_PROPERTY(bool exposed READ exposed NOTIFY exposedChanged)
    Q_PROPERTY(int mix READ mix WRITE setMix NOTIFY mixChanged)
    Q_PROPERTY(bool hearMic READ hearMic NOTIFY hearMicChanged)
    // The saved setups' names, in order.
    Q_PROPERTY(QStringList presets READ presets NOTIFY presetsChanged)
    // The last change to them couldn't be written.
    Q_PROPERTY(bool presetsTroubled READ presetsTroubled NOTIFY presetsChanged)
    Q_PROPERTY(bool mono READ mono NOTIFY switchesChanged)
    Q_PROPERTY(bool phase READ phase NOTIFY switchesChanged)
    Q_PROPERTY(bool dim READ dim NOTIFY switchesChanged)
    Q_PROPERTY(bool talk READ talk NOTIFY switchesChanged)
    Q_PROPERTY(bool alt READ alt NOTIFY switchesChanged)

public:
    // An empty state file remembers nothing. bootId tells a reboot apart from
    // the same connection; tests pass their own.
    // Without a presets file, presets last as long as the window.
    Backend(std::shared_ptr<id14::Transport> transport, const QString &stateFile, const QString &bootId,
            const QString &presetsFile = {}, QObject *parent = nullptr);
    ~Backend() override;

    static QString defaultStateFile();
    static QString currentBootId();
    static QString defaultPresetsFile();

    QString status() const { return m_status; }
    bool connected() const { return m_status == "connected"; }
    bool troubled() const { return m_troubled; }
    QList<QObject *> strips() const;
    QObject *headphones() const { return m_headphones; }
    QObject *speakers() const { return m_speakers; }
    bool exposed() const { return m_exposed; }
    void watch(QWindow *window);
    bool eventFilter(QObject *watched, QEvent *event) override;
    int mix() const { return m_mix; }
    void setMix(int mix);
    bool hearMic() const;
    QStringList presets() const;
    bool presetsTroubled() const { return m_presetsTroubled; }
    bool mono() const { return on(id14::Mono); }
    bool phase() const { return on(id14::Phase); }
    bool dim() const { return on(id14::Dim); }
    bool talk() const { return on(id14::Talk); }
    bool alt() const { return on(id14::Alt); }

    Q_INVOKABLE void retry();
    Q_INVOKABLE void toggleHearMic();
    // A preset holds every channel in all three mixes. The headphone and
    // speaker levels stay out of it, so loading one never turns them up.
    Q_INVOKABLE bool savePreset(const QString &name); // replaces one of that name
    Q_INVOKABLE void loadPreset(const QString &name);
    Q_INVOKABLE bool deletePreset(const QString &name);
    Q_INVOKABLE void toggleMono() { toggle(id14::Mono); }
    Q_INVOKABLE void togglePhase() { toggle(id14::Phase); }
    Q_INVOKABLE void toggleDim() { toggle(id14::Dim); }
    Q_INVOKABLE void toggleTalk() { toggle(id14::Talk); }
    Q_INVOKABLE void toggleAlt() { toggle(id14::Alt); }
    // How closely to follow the front panel; the window lowers it when it is
    // in the background and stops it when hidden.
    Q_INVOKABLE void follow(int intervalMs);

    void arrived();
    void left();

signals:
    void statusChanged();
    void exposedChanged();
    void mixChanged();
    void hearMicChanged();
    void presetsChanged();
    void switchesChanged();

private:
    bool on(id14::Switch which) const { return m_switches & (1u << which); }
    void toggle(id14::Switch which);
    void setStatus(const QString &status);
    void opened(int result, const QString &connection, const Reading &reading);
    void take(const Reading &reading);
    void restore(const Reading &reading);
    void silenceMics();
    bool clearSolos();
    void applySolo(int mix, Worker::Writes *writes);
    QJsonObject writtenStrips(bool solos) const;
    void loadPresets();
    bool writePresets(const QJsonObject &presets);
    void addStrip(Worker::Writes *writes, const Control *strip, int mix) const;
    void addBoost(Worker::Writes *writes, const Control *mic) const;
    void addHeadphones(Worker::Writes *writes) const;
    void send(const Worker::Writes &writes);
    void load();
    void save();

    QThread m_thread;
    Worker *m_worker;
    QString m_stateFile;
    QString m_bootId;
    QString m_status = "connecting";
    bool m_troubled = false;
    bool m_exposed = true;
    QList<Control *> m_strips;
    Control *m_headphones;
    Control *m_speakers;
    int m_mix = id14::MainMix;
    quint32 m_switches = 0;
    quint64 m_sent = 0;
    quint64 m_headphonesSent = 0;
    // The boot and connection the remembered values belong to.
    QString m_connection;
    bool m_remembered = false;
    QString m_presetsFile;
    QJsonObject m_presets;
    bool m_presetsTroubled = false;
    bool m_presetsDamaged = false;
    QTimer m_saveTimer;
    QTimer m_settleTimer;
};
