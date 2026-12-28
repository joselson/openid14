#include "id14.h"

#include <QtEndian>

#include "taper.h"

namespace id14 {

Address mixerCell(int channel, int mix, int side) {
    return {0x3c, quint16(0x0100 + channel * 6 + mix * 2 + side)};
}

Address headphones(int side) { return {0x0a, quint16(0x0205 + side)}; }

Address speakers() { return {0x36, 0x1200}; }

Address monitorSwitch(int which) {
    static constexpr quint16 values[SwitchCount] = {0x0000, 0x0300, 0x0400, 0x0500, 0x0700, 0x0c00};
    return {0x36, values[which]};
}

Address channelPhase(int channel) { return {0x0b, quint16(0x0d01 + channel)}; }

Address inputBoost(int channel) { return {0x0b, quint16(0x0b01 + channel)}; }

Address changeQueue() { return {0x3e, 0x0600}; }

bool readable(Address address) {
    if (address == speakers() || address == changeQueue())
        return true;
    for (int which = 0; which < SwitchCount; ++which)
        if (address == monitorSwitch(which))
            return true;
    // The kernel reads these itself on every plug-in.
    for (int channel = 0; channel < MicChannels; ++channel)
        if (address == inputBoost(channel))
            return true;
    return false;
}

QByteArray levelBytes(double db) {
    QByteArray bytes(2, 0);
    qToLittleEndian<qint16>(taper::toRaw(db), bytes.data());
    return bytes;
}

// The kernel reports a two-byte value from 0 to 1 for it, not decibels.
QByteArray boostBytes(bool on) { return QByteArray(1, on ? 1 : 0) + QByteArray(1, 0); }

} // namespace id14
