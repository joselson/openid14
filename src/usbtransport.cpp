#include "usbtransport.h"

#include <QDebug>
#include <libusb.h>

namespace {
constexpr int Vendor = 0x2708, Product = 0x0008;
// libusb takes 0 as "wait forever".
constexpr unsigned TimeoutMs = 500;

int spareInterface(libusb_device *device) {
    libusb_config_descriptor *config = nullptr;
    if (libusb_get_active_config_descriptor(device, &config) != LIBUSB_SUCCESS)
        return -1;
    int found = -1;
    for (int i = 0; i < config->bNumInterfaces && found < 0; ++i) {
        const auto &setting = config->interface[i].altsetting[0];
        if (setting.bInterfaceClass == LIBUSB_CLASS_APPLICATION || setting.bInterfaceClass == LIBUSB_CLASS_VENDOR_SPEC)
            found = setting.bInterfaceNumber;
    }
    libusb_free_config_descriptor(config);
    return found;
}
} // namespace

id14::Transport::Result UsbTransport::open() {
    close();
    m_lost = false;
    if (libusb_init(&m_context) != LIBUSB_SUCCESS) {
        m_context = nullptr;
        return Failed;
    }

    libusb_device **list = nullptr;
    const ssize_t count = libusb_get_device_list(m_context, &list);
    Result result = Missing;
    for (ssize_t i = 0; i < count; ++i) {
        libusb_device_descriptor descriptor;
        if (libusb_get_device_descriptor(list[i], &descriptor) != LIBUSB_SUCCESS || descriptor.idVendor != Vendor
            || descriptor.idProduct != Product)
            continue;
        const int error = libusb_open(list[i], &m_handle);
        if (error != LIBUSB_SUCCESS) {
            m_handle = nullptr;
            result = error == LIBUSB_ERROR_ACCESS ? Denied : error == LIBUSB_ERROR_NO_DEVICE ? Missing : Failed;
            break;
        }
        // Without the spare interface this would have to take the audio one
        // away from the kernel, which stops all sound; refuse instead.
        const int spare = spareInterface(list[i]);
        const int claimed = spare < 0 ? int(LIBUSB_ERROR_NOT_FOUND) : libusb_claim_interface(m_handle, spare);
        if (claimed == LIBUSB_SUCCESS) {
            m_interface = spare;
            m_connection = QString("%1-%2").arg(libusb_get_bus_number(list[i])).arg(libusb_get_device_address(list[i]));
            result = Opened;
        } else {
            result = claimed == LIBUSB_ERROR_BUSY ? Busy : Failed;
        }
        break;
    }
    if (count >= 0)
        libusb_free_device_list(list, 1);
    if (result != Opened)
        close();
    return result;
}

void UsbTransport::close() {
    if (m_handle) {
        if (m_interface >= 0)
            libusb_release_interface(m_handle, m_interface);
        libusb_close(m_handle);
    }
    if (m_context)
        libusb_exit(m_context);
    m_handle = nullptr;
    m_context = nullptr;
    m_interface = -1;
}

int UsbTransport::transfer(quint8 type, id14::Address address, unsigned char *data, int length) {
    if (!m_handle)
        return LIBUSB_ERROR_NO_DEVICE;
    const int result = libusb_control_transfer(m_handle, type, 0x01, address.value,
                                               quint16(address.entity << 8 | m_interface), data, quint16(length), TimeoutMs);
    if (result == LIBUSB_ERROR_NO_DEVICE)
        m_lost = true;
    if (result != length)
        qWarning("%s entity 0x%02x value 0x%04x failed: %s", type & 0x80 ? "GET" : "SET", address.entity, address.value,
                 result < 0 ? libusb_error_name(result) : "short transfer");
    return result;
}

bool UsbTransport::set(id14::Address address, const QByteArray &data) {
    QByteArray copy = data;
    return transfer(0x21, address, reinterpret_cast<unsigned char *>(copy.data()), int(copy.size())) == copy.size();
}

std::optional<QByteArray> UsbTransport::read(id14::Address address, int length) {
    QByteArray data(length, 0);
    if (transfer(0xa1, address, reinterpret_cast<unsigned char *>(data.data()), length) != length)
        return std::nullopt;
    return data;
}

HotplugWatcher::HotplugWatcher(QObject *parent) : QObject(parent) {
    if (libusb_init(&m_context) != LIBUSB_SUCCESS) {
        m_context = nullptr;
        return;
    }
    const auto callback = [](libusb_context *, libusb_device *, libusb_hotplug_event event, void *self) -> int {
        auto *watcher = static_cast<HotplugWatcher *>(self);
        if (event == LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED)
            emit watcher->arrived();
        else
            emit watcher->left();
        return 0;
    };
    const int error = libusb_hotplug_register_callback(
        m_context, LIBUSB_HOTPLUG_EVENT_DEVICE_ARRIVED | LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT, 0, Vendor, Product,
        LIBUSB_HOTPLUG_MATCH_ANY, callback, this, nullptr);
    if (error != LIBUSB_SUCCESS) {
        qWarning("cannot watch for the interface being plugged in: %s", libusb_error_name(error));
        return;
    }
    m_thread = std::thread([this] {
        while (!m_stop)
            libusb_handle_events(m_context);
    });
}

HotplugWatcher::~HotplugWatcher() {
    m_stop = true;
    if (m_thread.joinable()) {
        libusb_interrupt_event_handler(m_context);
        m_thread.join();
    }
    if (m_context)
        libusb_exit(m_context);
}
