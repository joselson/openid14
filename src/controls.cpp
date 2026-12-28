#include "controls.h"

#include "taper.h"

double Control::position() const { return taper::toPosition(known() ? db() : presumed()); }

bool Control::silent() const { return !(db() > taper::Floor); }

bool Control::wanted(int mix) const {
    const Level &l = m_levels[mix];
    return l.known && (l.solo || !l.muted) && l.db > taper::Floor;
}

double Control::presumed() const {
    // The interface plays the computer at full level until told otherwise.
    // Everything else starts from silence, so its first move is never loud.
    return m_kind == "computer" ? 0.0 : taper::Silence;
}

void Control::moveTo(double position) { setDb(taper::toDb(position)); }

void Control::nudge(double db) {
    const double from = known() ? level().db : presumed();
    if (from > taper::Floor)
        setDb(from + db);
    else if (db > 0)
        setDb(-60.0);
}

void Control::setDb(double db) {
    Level &l = m_levels[m_mix];
    l.db = db > taper::Floor ? std::min(db, 0.0) : taper::Silence;
    l.known = true;
    m_touched = false;
    emit changed();
    emit levelEdited();
}

void Control::toggleMute() {
    Level &l = m_levels[m_mix];
    // On solo it is heard, so muting it ends the solo.
    const bool wasSolo = l.solo;
    l.muted = !muted();
    l.solo = false;
    // Unmuting needs a level to go back to, even one that was never set here.
    if (!l.muted && !l.known && m_kind != "speakers") {
        l.db = presumed();
        l.known = true;
    }
    l.resume = false;
    emit changed();
    if (wasSolo)
        emit soloEdited();
    else
        emit muteEdited();
}

void Control::toggleSolo() {
    if (!isStrip())
        return;
    Level &l = m_levels[m_mix];
    l.solo = !l.solo;
    emit changed();
    emit soloEdited();
}

void Control::setPan(double pan) {
    Level &l = m_levels[m_mix];
    l.pan = qBound(-1.0, pan, 1.0);
    if (!l.known) {
        l.db = presumed();
        l.known = true;
    }
    emit changed();
    emit levelEdited();
}

void Control::togglePhase() {
    if (!hasPhase())
        return;
    m_phase = !m_phase;
    emit changed();
    emit phaseEdited();
}

void Control::toggleBoost() {
    if (!hasBoost())
        return;
    m_boost = !boost();
    emit changed();
    emit boostEdited();
}
