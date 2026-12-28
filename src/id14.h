#pragma once

#include <QByteArray>
#include <QString>
#include <optional>

// The USB control protocol of the Audient iD14 MKII. Adapted from MixiD's
// driver.h (https://github.com/TheOnlyJoey/MixiD, MIT License).
namespace id14 {

enum Mix { MainMix, CueA, CueB, MixCount };
enum Switch { Mono, Phase, Mute, Dim, Talk, Alt, SwitchCount };

// One control on the interface: its entity (a unit in the USB audio topology)
// and its value field (the selector and channel).
struct Address {
    quint8 entity = 0;
    quint16 value = 0;
    quint32 key() const { return quint32(entity) << 16 | value; }
    static Address fromKey(quint32 key) { return {quint8(key >> 16), quint16(key)}; }
    bool operator==(const Address &other) const { return key() == other.key(); }
};

constexpr int MixerChannels = 16; // 0-1 mics, 2-9 digital, 10-15 computer
constexpr int MicChannels = 2;
constexpr int PhaseChannels = 10; // the computer's channels have no phase switch
Address mixerCell(int channel, int mix, int side);
Address headphones(int side);
Address speakers();
Address monitorSwitch(int which);
Address channelPhase(int channel);
Address inputBoost(int channel); // +10 dB ahead of everything, recordings included
Address changeQueue();

// Reading some other controls (the routing entity 0x33, the monitor's 0x10)
// hangs the firmware until it is power-cycled, so only these may be read.
bool readable(Address address);

QByteArray levelBytes(double db);
QByteArray boostBytes(bool on);

class Transport {
public:
    enum Result { Opened, Missing, Denied, Busy, Failed };

    virtual ~Transport() = default;
    virtual Result open() = 0;
    virtual void close() = 0;
    virtual bool set(Address address, const QByteArray &data) = 0;
    // True once a request found the interface unplugged.
    virtual bool lost() const = 0;
    // Different after every plug-in, but not across reboots.
    virtual QString connection() const = 0;

    std::optional<QByteArray> get(Address address, int length) {
        return readable(address) ? read(address, length) : std::nullopt;
    }

protected:
    virtual std::optional<QByteArray> read(Address address, int length) = 0;
};

} // namespace id14
