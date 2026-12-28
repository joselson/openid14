#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "taper.h"
#include <QDeadlineTimer>
#include <QMutex>
#include <QtEndian>
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

using namespace id14;

// An interface made of a table, which records every write in order.
class FakeTransport : public Transport {
public:
    struct Write {
        quint32 key;
        QByteArray data;
    };
    Result open() override {
        QMutexLocker lock(&mutex);
        gone = false;
        isOpen = result == Opened;
        return result;
    }
    void close() override {
        QMutexLocker lock(&mutex);
        isOpen = false;
    }
    bool set(Address address, const QByteArray &data) override {
        QMutexLocker lock(&mutex);
        if (unplugged) {
            gone = true;
            return false;
        }
        writes << Write{address.key(), data};
        if (refuse)
            return false;
        values[address.key()] = data;
        if (echo && address == id14::headphones(0))
            echoes << QDeadlineTimer(echoDelay);
        return true;
    }
    bool lost() const override { return gone; }
    QString connection() const override { return plug; }

    // The newest level or switch the interface was sent, or nothing.
    std::optional<int> raw(Address address) {
        QMutexLocker lock(&mutex);
        const QByteArray data = values.value(address.key());
        if (data.isEmpty())
            return std::nullopt;
        return data.size() == 1 ? int(data[0]) : int(qFromLittleEndian<qint16>(data.constData()));
    }
    int count() {
        QMutexLocker lock(&mutex);
        return int(writes.size());
    }
    void put(Address address, const QByteArray &data) {
        QMutexLocker lock(&mutex);
        values[address.key()] = data;
    }
    void turnKnob() {
        QMutexLocker lock(&mutex);
        changes << QByteArray::fromHex("0205000a") << QByteArray::fromHex("0206000a");
    }
    void unplug() {
        QMutexLocker lock(&mutex);
        unplugged = true;
    }
    // Power is gone, so everything it was told is too.
    void replug(const QString &name) {
        QMutexLocker lock(&mutex);
        unplugged = false;
        plug = name;
        values.clear();
        writes.clear();
        changes.clear();
    }

    QMutex mutex;
    QMap<quint32, QByteArray> values;
    QList<Write> writes;
    QList<QByteArray> changes;
    // When our own headphone writes get reported back as changes.
    QList<QDeadlineTimer> echoes;
    int echoDelay = 0;
    QList<quint32> reads;
    QString plug = "1-18";
    Result result = Opened;
    bool isOpen = false, refuse = false, echo = false, unplugged = false, noBoost = false;
    std::atomic_bool gone = false;

protected:
    std::optional<QByteArray> read(Address address, int length) override {
        QMutexLocker lock(&mutex);
        reads << address.key();
        if (unplugged) {
            gone = true;
            return std::nullopt;
        }
        if (noBoost && address.entity == 0x0b)
            return std::nullopt;
        while (!echoes.isEmpty() && echoes.first().hasExpired()) {
            echoes.removeFirst();
            changes << QByteArray::fromHex("0205000a");
        }
        if (address == changeQueue())
            return changes.isEmpty() ? QByteArray(4, char(0xff)) : changes.takeFirst();
        if (address == id14::speakers() && !values.contains(address.key()))
            return levelBytes(-122.9);
        return values.value(address.key(), QByteArray(length, 0));
    }
};

Control *control(const Backend &backend, const QString &kind, int number = 1) {
    if (kind == "headphones")
        return static_cast<Control *>(backend.headphones());
    if (kind == "speakers")
        return static_cast<Control *>(backend.speakers());
    for (QObject *strip : backend.strips())
        if (auto *found = static_cast<Control *>(strip); found->kind() == kind && found->number() == number)
            return found;
    return nullptr;
}

} // namespace

class Openid14Tests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void addressesAndBytes() {
        QCOMPARE(mixerCell(0, MainMix, 0).key(), 0x3c0100u);
        QCOMPARE(mixerCell(1, CueB, 1).key(), 0x3c010bu);
        QCOMPARE(mixerCell(13, CueB, 1).key(), 0x3c0153u);
        QCOMPARE(headphones(0).key(), 0x0a0205u);
        QCOMPARE(headphones(1).key(), 0x0a0206u);
        QCOMPARE(speakers().key(), 0x361200u);
        QCOMPARE(monitorSwitch(Mute).key(), 0x360400u);
        QCOMPARE(monitorSwitch(Alt).key(), 0x360c00u);
        QCOMPARE(channelPhase(1).key(), 0x0b0d02u);
        QCOMPARE(levelBytes(-1), QByteArray::fromHex("00ff"));
        QCOMPARE(levelBytes(-200), QByteArray::fromHex("0080"));
        // Never above 0 dB, whatever is asked for.
        QCOMPARE(levelBytes(0), QByteArray::fromHex("ffff"));
        QCOMPARE(levelBytes(12), QByteArray::fromHex("ffff"));
        QCOMPARE(levelBytes(qQNaN()), QByteArray::fromHex("0080"));
    }

    void readsThatHangTheFirmwareAreBlocked() {
        FakeTransport fake;
        QVERIFY(!fake.get({0x33, 0x0600}, 1));
        QVERIFY(!fake.get({0x36, 0x1000}, 2));
        QVERIFY(!fake.get(mixerCell(0, 0, 0), 2));
        QVERIFY(fake.reads.isEmpty());
        QVERIFY(fake.get(speakers(), 2));
    }

    void taperAndBalance() {
        QCOMPARE(taper::toDb(0), taper::Silence);
        QCOMPARE(taper::toDb(1), 0.0);
        QCOMPARE(taper::toDb(5), 0.0);
        QCOMPARE(taper::toDb(0.5), -20.0);
        double last = -200;
        for (int i = 1; i <= 100; ++i) {
            const double db = taper::toDb(i / 100.0);
            QVERIFY(db > last);
            QVERIFY(std::abs(taper::toPosition(db) - i / 100.0) < 1e-9);
            last = db;
        }
        QCOMPARE(taper::panned(-10, 0, 0), -10.0);
        QCOMPARE(taper::panned(-10, 1, 0), taper::Silence);
        QCOMPARE(taper::panned(-10, 1, 1), -10.0);
        QVERIFY(std::abs(taper::panned(-10, -0.5, 1) + 16.02) < 0.01);
    }

    void firstRunSendsNothing() {
        auto fake = std::make_shared<FakeTransport>();
        QTemporaryDir dir;
        Backend backend(fake, dir.filePath("state.json"), "boot");
        QTRY_VERIFY(backend.connected());
        QVERIFY(!control(backend, "headphones")->known());
        QVERIFY(!control(backend, "computer")->known());
        QVERIFY(control(backend, "speakers")->known());
        QTest::qWait(50);
        QCOMPARE(fake->count(), 0);
    }

    void stripsReachTheirCells() {
        auto fake = std::make_shared<FakeTransport>();
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());

        control(backend, "mic", 2)->moveTo(0.5);
        QTRY_COMPARE(fake->raw(mixerCell(1, MainMix, 1)), -5120);
        QCOMPARE(fake->raw(mixerCell(1, MainMix, 0)), -5120);
        QCOMPARE(fake->count(), 2);

        // A stereo pair keeps its sides apart.
        auto *computer = control(backend, "computer");
        computer->moveTo(0.5);
        QTRY_COMPARE(fake->raw(mixerCell(11, MainMix, 1)), -5120);
        QCOMPARE(fake->raw(mixerCell(10, MainMix, 0)), -5120);
        QCOMPARE(fake->raw(mixerCell(10, MainMix, 1)), -32768);
        QCOMPARE(fake->raw(mixerCell(11, MainMix, 0)), -32768);
        computer->setPan(1);
        QTRY_COMPARE(fake->raw(mixerCell(10, MainMix, 0)), -32768);
        QCOMPARE(fake->raw(mixerCell(11, MainMix, 1)), -5120);
        computer->setPan(0);
        computer->toggleMute();
        QTRY_COMPARE(fake->raw(mixerCell(11, MainMix, 1)), -32768);
        computer->toggleMute();
        QTRY_COMPARE(fake->raw(mixerCell(11, MainMix, 1)), -5120);

        backend.setMix(CueB);
        QVERIFY(!computer->known());
        computer->nudge(-3);
        QTRY_COMPARE(fake->raw(mixerCell(10, CueB, 0)), -768);
        QCOMPARE(fake->raw(mixerCell(10, MainMix, 0)), -5120);
        control(backend, "computer", 5)->moveTo(0.5);
        QTRY_COMPARE(fake->raw(mixerCell(15, CueB, 1)), -5120);
        QCOMPARE(fake->raw(mixerCell(14, CueB, 0)), -5120);
        QCOMPARE(mixerCell(15, CueB, 1).key(), 0x3c015fu);

        // Only the interface's own inputs have a phase switch.
        control(backend, "digital", 8)->togglePhase();
        QTRY_COMPARE(fake->raw(channelPhase(9)), 1);
        const int sent = fake->count();
        computer->togglePhase();
        QTest::qWait(30);
        QVERIFY(!computer->phase());
        QCOMPARE(fake->count(), sent);
    }

    void soloSilencesTheOthersAndGivesThemBack() {
        auto fake = std::make_shared<FakeTransport>();
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());
        auto *mic = control(backend, "mic");
        auto *first = control(backend, "computer");
        auto *second = control(backend, "computer", 3);
        first->moveTo(0.5);
        mic->moveTo(0.5);
        mic->toggleMute();

        // A muted channel on solo is heard, and nothing else is, not even
        // one whose level was never set here.
        mic->toggleSolo();
        QTRY_COMPARE(fake->raw(mixerCell(0, MainMix, 0)), -5120);
        QTRY_COMPARE(fake->raw(mixerCell(10, MainMix, 0)), -32768);
        QTRY_COMPARE(fake->raw(mixerCell(12, MainMix, 0)), -32768);
        QVERIFY(!fake->raw(mixerCell(10, CueA, 0)));
        QVERIFY(first->quiet());
        QVERIFY(!mic->quiet());
        QVERIFY(backend.hearMic());

        // Moving a silenced one changes where it comes back, not the silence.
        first->nudge(-4);
        QTest::qWait(30);
        QCOMPARE(fake->raw(mixerCell(10, MainMix, 0)), -32768);

        // Two can be on solo together.
        second->toggleSolo();
        QTRY_COMPARE(fake->raw(mixerCell(12, MainMix, 0)), -1);
        QCOMPARE(fake->raw(mixerCell(0, MainMix, 0)), -5120);

        // Turning the mic off ends its solo but not the other one.
        backend.toggleHearMic();
        QTRY_COMPARE(fake->raw(mixerCell(0, MainMix, 0)), -32768);
        QVERIFY(!mic->solo());
        QVERIFY(first->quiet());

        second->toggleSolo();
        QTRY_COMPARE(fake->raw(mixerCell(10, MainMix, 0)), -6144);
        QCOMPARE(fake->raw(mixerCell(12, MainMix, 0)), -1);
        QCOMPARE(fake->raw(mixerCell(0, MainMix, 0)), -32768);

        // Muting the one on solo ends it too.
        second->toggleSolo();
        QTRY_COMPARE(fake->raw(mixerCell(10, MainMix, 0)), -32768);
        second->toggleMute();
        QTRY_COMPARE(fake->raw(mixerCell(12, MainMix, 0)), -32768);
        QTRY_COMPARE(fake->raw(mixerCell(10, MainMix, 0)), -6144);
        QVERIFY(second->muted());
    }

    void micBoostIsReadSentAndRemembered() {
        QCOMPARE(inputBoost(0).key(), 0x0b0b01u);
        QCOMPARE(inputBoost(1).key(), 0x0b0b02u);
        QCOMPARE(boostBytes(true), QByteArray::fromHex("0100"));
        auto fake = std::make_shared<FakeTransport>();
        fake->put(inputBoost(1), boostBytes(true));
        QTemporaryDir dir;
        const QString state = dir.filePath("state.json");
        auto sent = [&](int channel) {
            QMutexLocker lock(&fake->mutex);
            return fake->values.value(inputBoost(channel).key());
        };
        {
            Backend backend(fake, state, "boot", dir.filePath("presets.json"));
            QTRY_VERIFY(backend.connected());
            auto *one = control(backend, "mic"), *two = control(backend, "mic", 2);
            QTRY_VERIFY(one->hasBoost());
            QVERIFY(!one->boost());
            QVERIFY(two->boost());
            QVERIFY(!control(backend, "computer")->hasBoost());
            QCOMPARE(fake->count(), 0);

            one->toggleBoost();
            QTRY_COMPARE(sent(0), boostBytes(true));
            QCOMPARE(fake->count(), 1);
            QVERIFY(backend.savePreset("loud"));
            // Changed elsewhere, such as in alsamixer, it follows.
            backend.follow(10);
            fake->put(inputBoost(1), boostBytes(false));
            QTRY_VERIFY(!two->boost());
            one->toggleBoost();
            QTRY_COMPARE(sent(0), boostBytes(false));
            backend.loadPreset("loud");
            QTRY_COMPARE(sent(0), boostBytes(true));
            QTRY_COMPARE(sent(1), boostBytes(true));
        }
        fake->replug("1-19");
        {
            Backend backend(fake, state, "boot");
            QTRY_VERIFY(backend.connected());
            QTRY_COMPARE(sent(0), boostBytes(true));
            QVERIFY(control(backend, "mic")->boost());
            QVERIFY(!backend.hearMic());
        }
        // An interface that won't tell still gets a working mixer.
        fake->noBoost = true;
        Backend backend(fake, state, "boot");
        QTRY_VERIFY(backend.connected());
        QVERIFY(!control(backend, "mic")->hasBoost());
        const int before = fake->count();
        control(backend, "mic")->toggleBoost();
        QTest::qWait(30);
        QCOMPARE(fake->count(), before);
    }

    void soloDoesNotOutlastTheWindow() {
        auto fake = std::make_shared<FakeTransport>();
        QTemporaryDir dir;
        const QString state = dir.filePath("state.json"), crashed = dir.filePath("crashed.json");
        {
            Backend backend(fake, state, "boot");
            QTRY_VERIFY(backend.connected());
            control(backend, "computer")->moveTo(0.5);
            control(backend, "computer", 3)->toggleSolo();
            QTRY_COMPARE(fake->raw(mixerCell(10, MainMix, 0)), -32768);
            // What a crash at this point would leave behind.
            QTRY_VERIFY(QFile::exists(state));
            QTest::qWait(700);
            QVERIFY(QFile::copy(state, crashed));
        }
        QCOMPARE(fake->raw(mixerCell(10, MainMix, 0)), -5120);
        {
            Backend backend(fake, state, "boot");
            QTRY_VERIFY(backend.connected());
            QVERIFY(!control(backend, "computer", 3)->solo());
        }
        fake->put(mixerCell(10, MainMix, 0), levelBytes(taper::Silence));
        Backend backend(fake, crashed, "boot");
        QTRY_VERIFY(backend.connected());
        QTRY_COMPARE(fake->raw(mixerCell(10, MainMix, 0)), -5120);
        QVERIFY(!control(backend, "computer", 3)->solo());
        QVERIFY(!control(backend, "computer")->quiet());
    }

    void presetsBringTheChannelsBack() {
        auto fake = std::make_shared<FakeTransport>();
        QTemporaryDir dir;
        const QString file = dir.filePath("data/presets.json");
        {
            Backend backend(fake, {}, "boot", file);
            QTRY_VERIFY(backend.connected());
            control(backend, "computer")->moveTo(0.5);
            control(backend, "computer")->setPan(-1);
            control(backend, "digital", 2)->togglePhase();
            control(backend, "headphones")->moveTo(0.25);
            backend.setMix(CueA);
            control(backend, "mic")->moveTo(0.75);
            backend.setMix(MainMix);
            // A solo is not part of it, nor is what it silences.
            control(backend, "computer", 3)->toggleSolo();
            QVERIFY(!backend.savePreset("   "));
            QVERIFY(backend.savePreset("  My   show "));
            QVERIFY(backend.savePreset("another"));
            QCOMPARE(backend.presets(), QStringList({"another", "My show"}));
        }
        Backend backend(fake, {}, "boot", file);
        QTRY_VERIFY(backend.connected());
        QCOMPARE(backend.presets(), QStringList({"another", "My show"}));
        control(backend, "headphones")->moveTo(0.5);
        control(backend, "computer")->moveTo(1);
        control(backend, "digital", 3)->moveTo(0.5);
        control(backend, "computer", 5)->toggleSolo();
        backend.loadPreset("nothing");
        backend.loadPreset("My show");
        QTRY_COMPARE(fake->raw(mixerCell(10, MainMix, 0)), -5120);
        QTRY_COMPARE(fake->raw(mixerCell(11, MainMix, 1)), -32768);
        QCOMPARE(control(backend, "computer")->pan(), -1.0);
        QTRY_COMPARE(fake->raw(mixerCell(0, CueA, 0)), -2560);
        QTRY_COMPARE(fake->raw(channelPhase(3)), 1);
        QVERIFY(control(backend, "digital", 2)->phase());
        QVERIFY(!control(backend, "computer", 5)->solo());
        QVERIFY(!control(backend, "computer")->quiet());
        // What the preset knew nothing about stays, as do the headphones.
        QCOMPARE(control(backend, "digital", 3)->db(), -20.0);
        QCOMPARE(control(backend, "headphones")->db(), -20.0);

        QVERIFY(backend.deletePreset("another"));
        QCOMPARE(backend.presets(), QStringList({"My show"}));
    }

    void damagedPresetsAreKeptAside() {
        auto fake = std::make_shared<FakeTransport>();
        QTemporaryDir dir;
        const QString file = dir.filePath("presets.json");
        write(file, "{ \"version\": 1, \"pres");
        Backend backend(fake, {}, "boot", file);
        QVERIFY(backend.presets().isEmpty());
        QVERIFY(backend.savePreset("New"));
        QFile aside(file + ".damaged");
        QVERIFY(aside.open(QIODevice::ReadOnly));
        QVERIFY(aside.readAll().endsWith("pres"));
        QCOMPARE(backend.presets(), QStringList({"New"}));

        // Somewhere it can't write, it says so and keeps what it had.
        Backend stuck(std::make_shared<FakeTransport>(), {}, "boot", "/proc/openid14/presets.json");
        QVERIFY(!stuck.savePreset("New"));
        QVERIFY(stuck.presetsTroubled());
        QVERIFY(stuck.presets().isEmpty());
    }

    void outputsMuteAndComeBack() {
        auto fake = std::make_shared<FakeTransport>();
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());
        auto *phones = control(backend, "headphones");
        // A never-set level starts from silence when nudged up.
        phones->nudge(1);
        QCOMPARE(phones->db(), -60.0);
        phones->moveTo(0.5);
        QTRY_COMPARE(fake->raw(headphones(1)), -5120);
        phones->toggleMute();
        QTRY_COMPARE(fake->raw(headphones(0)), -32768);
        QCOMPARE(phones->db(), -20.0);
        phones->toggleMute();
        QTRY_COMPARE(fake->raw(headphones(0)), -5120);

        control(backend, "speakers")->toggleMute();
        QTRY_COMPARE(fake->raw(monitorSwitch(Mute)), 1);
        backend.toggleDim();
        QTRY_COMPARE(fake->raw(monitorSwitch(Dim)), 1);
        QVERIFY(backend.dim());
    }

    void unmutingAnUnknownHeadphoneLevelStaysSilent() {
        auto fake = std::make_shared<FakeTransport>();
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());
        auto *phones = control(backend, "headphones");
        phones->toggleMute();
        phones->toggleMute();
        QTRY_COMPARE(fake->raw(headphones(0)), -32768);
        QVERIFY(phones->known() && phones->silent());
    }

    void hearMicStartsQuietAndSilencesEveryMix() {
        auto fake = std::make_shared<FakeTransport>();
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());
        backend.toggleHearMic();
        QVERIFY(backend.hearMic());
        QTRY_COMPARE(fake->raw(mixerCell(0, MainMix, 0)), -5120);
        QVERIFY(!fake->raw(mixerCell(1, MainMix, 0)));

        backend.setMix(CueA);
        control(backend, "mic", 2)->moveTo(0.75);
        QTRY_COMPARE(fake->raw(mixerCell(1, CueA, 0)), -2560);
        backend.toggleHearMic();
        QVERIFY(!backend.hearMic());
        for (int channel = 0; channel < 2; ++channel)
            for (int mix = 0; mix < MixCount; ++mix)
                for (int side = 0; side < 2; ++side)
                    QTRY_COMPARE(fake->raw(mixerCell(channel, mix, side)), -32768);
        backend.toggleHearMic();
        QTRY_COMPARE(fake->raw(mixerCell(1, CueA, 0)), -2560);
        QCOMPARE(fake->raw(mixerCell(0, MainMix, 0)), -5120);
        QCOMPARE(fake->raw(mixerCell(1, MainMix, 0)), -32768);
    }

    void followsTheFrontPanel() {
        auto fake = std::make_shared<FakeTransport>();
        fake->echo = true;
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());
        backend.follow(10);
        fake->put(speakers(), levelBytes(-12));
        fake->put(monitorSwitch(Mono), QByteArray(1, 1));
        QTRY_COMPARE(control(backend, "speakers")->db(), -12.0);
        QTRY_VERIFY(backend.mono());

        // Our own write, reported back, isn't a hand on the knob.
        auto *phones = control(backend, "headphones");
        phones->moveTo(0.5);
        QTRY_COMPARE(fake->raw(headphones(0)), -5120);
        QTest::qWait(1100);
        QVERIFY(phones->known());
        fake->turnKnob();
        QTRY_VERIFY(phones->touched());
        QVERIFY(!phones->known());
    }

    // The iD14 reports our own headphone writes as changes, a while later.
    void aLateReportOfOurOwnWriteIsNotTheKnob() {
        auto fake = std::make_shared<FakeTransport>();
        fake->echo = true;
        fake->echoDelay = 250;
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());
        backend.follow(10);
        auto *phones = control(backend, "headphones");
        for (int i = 1; i <= 20; ++i) {
            phones->moveTo(i / 40.0);
            QTest::qWait(30);
            QVERIFY(phones->known());
        }
        QTest::qWait(500);
        QVERIFY(phones->known());
        QCOMPARE(phones->db(), -20.0);
        QTest::qWait(1000);
        fake->turnKnob();
        QTRY_VERIFY(phones->touched());
    }

    void closingRightAfterAMoveKeepsTheLevel() {
        auto fake = std::make_shared<FakeTransport>();
        fake->echo = true;
        fake->echoDelay = 250;
        QTemporaryDir dir;
        {
            Backend backend(fake, dir.filePath("state.json"), "boot");
            QTRY_VERIFY(backend.connected());
            control(backend, "headphones")->moveTo(0.5);
        }
        QTest::qWait(300);
        Backend backend(fake, dir.filePath("state.json"), "boot");
        QTRY_VERIFY(backend.connected());
        QVERIFY(control(backend, "headphones")->known());
    }

    void rapidMovesEndOnTheLastOne() {
        auto fake = std::make_shared<FakeTransport>();
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());
        backend.follow(5);
        auto *out = control(backend, "speakers");
        for (int i = 1; i <= 500; ++i) {
            out->moveTo(i / 1000.0);
            QCOMPARE(out->position(), i / 1000.0);
            if (i % 50 == 0)
                QTest::qWait(5);
            QVERIFY(std::abs(out->position() - i / 1000.0) < 0.001);
        }
        QTRY_COMPARE(fake->raw(speakers()), -5120);
        QTest::qWait(50);
        QCOMPARE(out->db(), -20.0);
    }

    void sameConnectionRemembersAndSendsNothing() {
        auto fake = std::make_shared<FakeTransport>();
        QTemporaryDir dir;
        {
            Backend backend(fake, dir.filePath("state.json"), "boot");
            QTRY_VERIFY(backend.connected());
            control(backend, "headphones")->moveTo(0.5);
            control(backend, "mic")->moveTo(0.5);
            control(backend, "computer")->setPan(0.5);
        }
        // The last moves went out before the app closed.
        QCOMPARE(fake->raw(headphones(0)), -5120);
        const int before = fake->count();
        Backend backend(fake, dir.filePath("state.json"), "boot");
        QTRY_VERIFY(backend.connected());
        QTest::qWait(50);
        QCOMPARE(fake->count(), before);
        QCOMPARE(control(backend, "headphones")->db(), -20.0);
        QCOMPARE(control(backend, "computer")->pan(), 0.5);
        QVERIFY(backend.hearMic());
    }

    void newConnectionRestoresWithTheMicsOff_data() {
        QTest::addColumn<QString>("plug");
        QTest::addColumn<QString>("boot");
        QTest::newRow("replug") << "1-19" << "boot";
        QTest::newRow("reboot") << "1-18" << "next boot";
    }
    void newConnectionRestoresWithTheMicsOff() {
        QFETCH(QString, plug);
        QFETCH(QString, boot);
        auto fake = std::make_shared<FakeTransport>();
        QTemporaryDir dir;
        {
            Backend backend(fake, dir.filePath("state.json"), "boot");
            QTRY_VERIFY(backend.connected());
            control(backend, "headphones")->moveTo(0.5);
            control(backend, "speakers")->moveTo(0.75);
            control(backend, "computer")->moveTo(0.5);
            control(backend, "mic")->moveTo(0.75);
            backend.toggleTalk();
            backend.toggleMono();
        }
        fake->replug(plug);
        Backend backend(fake, dir.filePath("state.json"), boot);
        QTRY_VERIFY(backend.connected());
        QTRY_COMPARE(fake->raw(headphones(0)), -5120);
        QTRY_COMPARE(fake->raw(monitorSwitch(Mono)), 1);
        QCOMPARE(fake->raw(speakers()), -2560);
        QCOMPARE(fake->raw(mixerCell(10, MainMix, 0)), -5120);
        QCOMPARE(fake->raw(monitorSwitch(Talk)), 0);
        for (int channel = 0; channel < 2; ++channel)
            for (int mix = 0; mix < MixCount; ++mix)
                for (int side = 0; side < 2; ++side)
                    QCOMPARE(fake->raw(mixerCell(channel, mix, side)), -32768);
        // Never audible on the way there, either.
        for (const auto &write : std::as_const(fake->writes))
            if (write.key < 0x3c010c && write.key >= 0x3c0100)
                QCOMPARE(write.data, levelBytes(-128));
        QVERIFY(!backend.hearMic());
        backend.toggleHearMic();
        QTRY_COMPARE(fake->raw(mixerCell(0, MainMix, 0)), -2560);
    }

    void aKnobTurnedByHandIsNeverOverridden() {
        auto fake = std::make_shared<FakeTransport>();
        QTemporaryDir dir;
        {
            Backend backend(fake, dir.filePath("state.json"), "boot");
            QTRY_VERIFY(backend.connected());
            backend.follow(10);
            control(backend, "headphones")->moveTo(1);
            QTRY_COMPARE(fake->raw(headphones(0)), -1);
            QTest::qWait(1100);
            fake->turnKnob();
            QTRY_VERIFY(control(backend, "headphones")->touched());
        }
        fake->replug("1-19");
        {
            Backend backend(fake, dir.filePath("state.json"), "boot");
            QTRY_VERIFY(backend.connected());
            QTRY_COMPARE(fake->raw(monitorSwitch(Mono)), 0);
            QVERIFY(!fake->raw(headphones(0)));
            control(backend, "headphones")->moveTo(1);
            control(backend, "speakers")->moveTo(1);
        }
        // Turned after plugging in, before the app opened.
        fake->replug("1-20");
        fake->turnKnob();
        fake->put(speakers(), levelBytes(-40));
        Backend backend(fake, dir.filePath("state.json"), "boot");
        QTRY_VERIFY(backend.connected());
        QTRY_COMPARE(fake->raw(monitorSwitch(Mono)), 0);
        QVERIFY(!fake->raw(headphones(0)));
        QCOMPARE(fake->raw(speakers()), -10240);
        QCOMPARE(control(backend, "speakers")->db(), -40.0);
    }

    void unplugAndPlugBackIn() {
        auto fake = std::make_shared<FakeTransport>();
        Backend backend(fake, {}, "boot");
        QTRY_VERIFY(backend.connected());
        control(backend, "headphones")->moveTo(0.5);
        control(backend, "mic")->moveTo(0.5);
        QTRY_COMPARE(fake->raw(headphones(0)), -5120);
        backend.follow(10);
        fake->unplug();
        QTRY_COMPARE(backend.status(), QString("missing"));
        fake->replug("1-19");
        backend.arrived();
        QTRY_VERIFY_WITH_TIMEOUT(backend.connected(), 5000);
        QTRY_COMPARE(fake->raw(headphones(0)), -5120);
        QCOMPARE(fake->raw(mixerCell(0, MainMix, 0)), -32768);
    }

    void saysWhyItCannotConnect() {
        auto fake = std::make_shared<FakeTransport>();
        fake->result = Transport::Busy;
        Backend backend(fake, {}, "boot");
        QTRY_COMPARE(backend.status(), QString("busy"));
        backend.toggleHearMic();
        QVERIFY(!backend.hearMic());
        fake->result = Transport::Opened;
        backend.retry();
        QTRY_VERIFY(backend.connected());
        fake->refuse = true;
        control(backend, "headphones")->moveTo(0.5);
        QTRY_VERIFY(backend.troubled());
    }

    void aDamagedStateFileIsIgnored() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("state.json"), "{\"version\":1,\"connection\":\"boot x\",\"headphones\":{\"db\":40}}"));
        auto fake = std::make_shared<FakeTransport>();
        {
            Backend backend(fake, dir.filePath("state.json"), "boot");
            QTRY_VERIFY(backend.connected());
            QTRY_COMPARE(fake->raw(headphones(0)), -1);
        }
        QVERIFY(write(dir.filePath("state.json"), "not json"));
        fake->replug("1-30");
        Backend backend(fake, dir.filePath("state.json"), "boot");
        QTRY_VERIFY(backend.connected());
        QTest::qWait(50);
        QCOMPARE(fake->count(), 0);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowAnswersKeysAndMouse() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        auto fake = std::make_shared<FakeTransport>();
        Backend backend(fake, {}, "boot");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        backend.watch(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTRY_VERIFY(backend.connected());
        auto find = [&](const QString &name) { return item(window->contentItem(), name); };
        auto centre = [](QQuickItem *of) { return of->mapToScene({of->width() / 2, of->height() / 2}).toPoint(); };

        auto *phones = control(backend, "headphones");
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(phones->db(), -60.0);
        QTest::keyClick(window, Qt::Key_M);
        QVERIFY(phones->muted());
        QTest::keyClick(window, Qt::Key_M, Qt::ShiftModifier);
        QVERIFY(control(backend, "speakers")->muted());
        QVERIFY(phones->muted());
        QTest::keyClick(window, Qt::Key_D);
        QVERIFY(backend.dim());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.hearMic());
        // The outputs come first, then the channels, the last one at the end.
        for (int i = 0; i < 9; ++i)
            QTest::keyClick(window, Qt::Key_Right);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(control(backend, "computer", 5)->db(), -1.0);
        QTest::keyClick(window, Qt::Key_S);
        QVERIFY(control(backend, "computer", 5)->solo());
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(item(find("computer5"), "solo")));
        QVERIFY(!control(backend, "computer", 5)->solo());

        QTest::mouseClick(window, Qt::LeftButton, {}, centre(item(find("mic2"), "boost")));
        QVERIFY(control(backend, "mic", 2)->boost());
        QTest::keyClick(window, Qt::Key_B);
        QVERIFY(!control(backend, "mic", 2)->boost());

        // A click on the track moves nothing; a drag moves from where it was.
        auto *strip = find("computer1");
        QVERIFY(strip);
        auto *fader = item(strip, "fader");
        const QPoint from = centre(fader);
        QTest::mouseClick(window, Qt::LeftButton, {}, from);
        QCOMPARE(control(backend, "computer")->position(), 1.0);
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        QTest::mouseMove(window, from - QPoint(20, 0));
        QTest::mouseMove(window, from - QPoint(40, 0));
        QTest::mouseRelease(window, Qt::LeftButton, {}, from - QPoint(40, 0));
        QVERIFY(control(backend, "computer")->known());
        QVERIFY(control(backend, "computer")->position() > 0.5);
        QVERIFY(control(backend, "computer")->position() < 1.0);
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(item(strip, "mute")));
        QVERIFY(control(backend, "computer")->muted());

        // The dial turns from where it is, clicked or dragged, and its tab
        // decides which output that is.
        auto *speakers = control(backend, "speakers");
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(find("speakers")));
        speakers->moveTo(0.5);
        phones->moveTo(0.5);
        const QPoint middle = centre(find("dial"));
        const int out = int(find("dial")->width() / 2) - 4;
        QTest::mouseClick(window, Qt::LeftButton, {}, middle + QPoint(out, 0));
        QCOMPARE(speakers->position(), 0.5);
        QTest::mousePress(window, Qt::LeftButton, {}, middle - QPoint(0, out));
        QTest::mouseMove(window, middle + QPoint(int(out * 0.7), -int(out * 0.7)));
        QTest::mouseMove(window, middle + QPoint(out, 0));
        QTest::mouseRelease(window, Qt::LeftButton, {}, middle + QPoint(out, 0));
        QVERIFY(qAbs(speakers->position() - (0.5 + 90.0 / 270.0)) < 0.02);
        QCOMPARE(phones->position(), 0.5);
        const bool wasMuted = speakers->muted();
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(find("outputMute")));
        QCOMPARE(speakers->muted(), !wasMuted);

        // Everything stays inside the window at every size.
        for (const QSize size : {QSize(370, 1300), QSize(1300, 370), QSize(1332, 1300), QSize(340, 700), QSize(760, 600)}) {
            window->resize(size);
            QTRY_COMPARE(window->size(), size);
            QTest::qWait(50);
            for (const QString name : {"hearMic", "presetsKey", "showAll", "strips", "headphones", "speakers", "dial", "outputMute", "dim"}) {
                auto *shown = find(name);
                QVERIFY2(shown, qPrintable(name));
                const QRectF at = shown->mapRectToScene({0, 0, shown->width(), shown->height()});
                QVERIFY2(at.left() >= 0 && at.right() <= size.width() && at.width() > 20,
                         qPrintable(QString("%1 at %2x%3").arg(name).arg(size.width()).arg(size.height())));
                if (size.height() >= 700)
                    QVERIFY2(at.top() >= 0 && at.bottom() <= size.height(),
                             qPrintable(QString("%1 at %2x%3").arg(name).arg(size.width()).arg(size.height())));
            }
            QVERIFY(item(find("mic1"), "fader")->width() >= 120);
        }

        QVERIFY(!find("digital8"));
        QTest::keyClick(window, Qt::Key_A);
        QTRY_VERIFY(find("digital8"));
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(find("mix1")));
        QCOMPARE(backend.mix(), 1);
        QTest::keyClick(window, Qt::Key_A);
        QCOMPARE(backend.mix(), 0);

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // The mixer doesn't answer keys from behind the help.
        QTest::keyClick(window, Qt::Key_D);
        QVERIFY(backend.dim());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Typing a name works no mixer keys, and Enter saves it.
        auto *presets = window->findChild<QObject *>("presets");
        QTest::keyClick(window, Qt::Key_P);
        QTRY_VERIFY(presets->property("opened").toBool());
        const bool dimmed = backend.dim();
        for (const char key : QByteArray("mad"))
            QTest::keyClick(window, key);
        QCOMPARE(backend.dim(), dimmed);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.presets(), QStringList({"mad"}));
        QTRY_VERIFY(!presets->property("visible").toBool());
        // One click on the bin asks, the second deletes; a click on the name
        // uses it.
        auto overlay = [&](const QString &name) {
            QQuickItem *root = window->contentItem();
            while (root->parentItem())
                root = root->parentItem();
            return item(root, name);
        };
        control(backend, "computer")->moveTo(0.1);
        QTest::keyClick(window, Qt::Key_P);
        QTRY_VERIFY(presets->property("opened").toBool());
        QTRY_VERIFY(overlay("preset mad"));
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(overlay("preset mad")));
        QVERIFY(control(backend, "computer")->position() > 0.5);
        QTRY_VERIFY(!presets->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_P);
        QTRY_VERIFY(presets->property("opened").toBool());
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(overlay("delete mad")));
        QCOMPARE(backend.presets().size(), 1);
        QTest::qWait(50);
        QTest::mouseClick(window, Qt::LeftButton, {}, centre(overlay("delete mad")));
        QVERIFY(backend.presets().isEmpty());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!presets->property("visible").toBool());

        QVERIFY(!find("notice")->isVisible());
        fake->unplug();
        QTRY_VERIFY(find("notice")->isVisible());
        const int sent = fake->count();
        QTest::keyClick(window, Qt::Key_M);
        QTest::qWait(50);
        QCOMPARE(fake->count(), sent);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(Openid14Tests)
#include "openid14_tests.moc"
