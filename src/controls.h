#pragma once

#include <QObject>
#include <array>
#include <optional>

#include "id14.h"

// One level the user can move: a channel in a mix, or an output. What the
// fader, its readout, its mute and its pan need, for QML.
class Control : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString kind READ kind CONSTANT)
    Q_PROPERTY(int number READ number CONSTANT)
    // Fader travel, 0 to 1.
    Q_PROPERTY(double position READ position NOTIFY changed)
    Q_PROPERTY(double db READ db NOTIFY changed)
    Q_PROPERTY(bool silent READ silent NOTIFY changed)
    // False while the level can't be known: it was never set from here.
    Q_PROPERTY(bool known READ known NOTIFY changed)
    // The level was changed on the interface, which can't report the new one.
    Q_PROPERTY(bool touched READ touched NOTIFY changed)
    Q_PROPERTY(bool muted READ muted NOTIFY changed)
    Q_PROPERTY(double pan READ pan NOTIFY changed)
    Q_PROPERTY(bool phase READ phase NOTIFY changed)
    Q_PROPERTY(bool hasPhase READ hasPhase CONSTANT)
    // A mic's +10 dB, which recordings get too. Not there until it was read.
    Q_PROPERTY(bool boost READ boost NOTIFY changed)
    Q_PROPERTY(bool hasBoost READ hasBoost NOTIFY changed)
    Q_PROPERTY(bool solo READ solo NOTIFY changed)
    // Not heard: muted, or another channel in the mix is on solo.
    Q_PROPERTY(bool quiet READ quiet NOTIFY changed)

public:
    struct Level {
        double db = -128.0;
        bool known = false;
        bool muted = false;
        double pan = 0.0;
        // This mic was being heard before "hear my mic" was turned off.
        bool resume = false;
        // Heard on its own, even while muted.
        bool solo = false;
        // Silent because another channel in this mix is on solo.
        bool cut = false;

        bool quiet() const { return !solo && (muted || cut); }
    };

    // channels: the mixer channels a strip moves, one or a stereo pair; none
    // for an output.
    Control(const QString &kind, int number, QList<int> channels, QObject *parent)
        : QObject(parent), m_kind(kind), m_number(number), m_channels(std::move(channels)) {}

    QString kind() const { return m_kind; }
    int number() const { return m_number; }
    const QList<int> &channels() const { return m_channels; }
    double position() const;
    double db() const { return level().db; }
    bool silent() const;
    bool known() const { return level().known; }
    bool touched() const { return m_touched; }
    bool muted() const { return level().muted && !level().solo; }
    double pan() const { return level().pan; }
    bool phase() const { return m_phase; }
    bool hasPhase() const { return isStrip() && m_channels.last() < id14::PhaseChannels; }
    bool boost() const { return m_boost.value_or(false); }
    bool hasBoost() const { return isMic() && m_boost.has_value(); }
    bool solo() const { return level().solo; }
    bool quiet() const { return level().quiet(); }

    bool isMic() const { return m_kind == "mic"; }
    bool isStrip() const { return !m_channels.isEmpty(); }
    // Has a level and isn't muted here, whatever other channels are on solo.
    bool wanted(int mix) const;
    // Which level a never-set control is presumed to have.
    double presumed() const;

    const Level &level() const { return m_levels[m_mix]; }

    Q_INVOKABLE void moveTo(double position);
    Q_INVOKABLE void nudge(double db);
    Q_INVOKABLE void toggleMute();
    Q_INVOKABLE void toggleSolo();
    Q_INVOKABLE void setPan(double pan);
    Q_INVOKABLE void togglePhase();
    Q_INVOKABLE void toggleBoost();

signals:
    void changed();
    // The user changed it here, so the interface must follow.
    void levelEdited();
    void muteEdited();
    void soloEdited();
    void phaseEdited();
    void boostEdited();

private:
    friend class Backend;
    void setDb(double db);

    QString m_kind;
    int m_number;
    QList<int> m_channels;
    std::array<Level, id14::MixCount> m_levels;
    int m_mix = 0;
    bool m_phase = false;
    std::optional<bool> m_boost;
    bool m_touched = false;
};
