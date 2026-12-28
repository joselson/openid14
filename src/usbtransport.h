#pragma once

#include <QObject>
#include <atomic>
#include <thread>

#include "id14.h"

struct libusb_context;
struct libusb_device_handle;

// Talks to the real interface through its spare firmware-update interface, so
// the kernel's audio driver keeps the audio ones and sound keeps playing.
class UsbTransport : public id14::Transport {
public:
    ~UsbTransport() override { close(); }
    Result open() override;
    void close() override;
    bool set(id14::Address address, const QByteArray &data) override;
    bool lost() const override { return m_lost; }
    QString connection() const override { return m_connection; }

protected:
    std::optional<QByteArray> read(id14::Address address, int length) override;

private:
    int transfer(quint8 type, id14::Address address, unsigned char *data, int length);

    libusb_context *m_context = nullptr;
    libusb_device_handle *m_handle = nullptr;
    int m_interface = -1;
    bool m_lost = false;
    QString m_connection;
};

// Announces the interface being plugged in or out, from libusb's own events.
class HotplugWatcher : public QObject {
    Q_OBJECT

public:
    explicit HotplugWatcher(QObject *parent = nullptr);
    ~HotplugWatcher() override;

signals:
    void arrived();
    void left();

private:
    libusb_context *m_context = nullptr;
    std::atomic_bool m_stop = false;
    std::thread m_thread;
};
