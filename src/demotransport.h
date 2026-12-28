#pragma once

#include <QMap>

#include "id14.h"

// An interface that isn't there, for looking at the window without one.
class DemoTransport : public id14::Transport {
public:
    Result open() override {
        return qEnvironmentVariableIsSet("OPENID14_DEMO_MISSING") ? Missing : Opened;
    }
    void close() override {}
    bool set(id14::Address address, const QByteArray &data) override {
        m_values[address.key()] = data;
        return true;
    }
    bool lost() const override { return false; }
    QString connection() const override { return "demo"; }

protected:
    std::optional<QByteArray> read(id14::Address address, int length) override {
        if (address == id14::changeQueue())
            return QByteArray(length, char(0xff));
        if (address == id14::speakers() && !m_values.contains(address.key()))
            return id14::levelBytes(-18);
        if (address == id14::inputBoost(0) && !m_values.contains(address.key()))
            return id14::boostBytes(true);
        return m_values.value(address.key(), QByteArray(length, 0));
    }

private:
    QMap<quint32, QByteArray> m_values;
};
