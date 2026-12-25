// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Placas que somem e voltam, e placas de nome igual, no JACK de verdade: um PipeWire só do
// teste, numa pasta própria, com placas virtuais. Não encosta no som do computador.
#include <QtTest>

#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <atomic>
#include <csignal>
#include <jack/jack.h>
#include <vector>
#include <sys/prctl.h>

#include "engine/AudioEngine.h"
#include "engine/JackBackend.h"

using namespace brs;

namespace {

class PrivatePipeWire {
public:
    QTemporaryDir dir;
    QProcess proc;

    bool start()
    {
        for (const char *v : {"XDG_RUNTIME_DIR", "PIPEWIRE_RUNTIME_DIR"})
            qputenv(v, dir.path().toLocal8Bit());
        qunsetenv("PIPEWIRE_REMOTE");
        qputenv("DBUS_SESSION_BUS_ADDRESS", "disabled:");
        proc.setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
        proc.setStandardOutputFile(QProcess::nullDevice());
        proc.setStandardErrorFile(QProcess::nullDevice());
        proc.start(QStringLiteral("pipewire"), QStringList());
        if (!proc.waitForStarted(3000))
            return false;
        for (int i = 0; i < 100 && !QFile::exists(dir.filePath(QStringLiteral("pipewire-0"))); ++i)
            QTest::qWait(20);
        return QFile::exists(dir.filePath(QStringLiteral("pipewire-0")));
    }
    ~PrivatePipeWire()
    {
        proc.terminate();
        proc.waitForFinished(3000);
    }

};

// Placas de mentira: um cliente JACK com portas marcadas como físicas. Duas placas iguais
// aparecem como o PipeWire as mostra: um nome só, e as portas repetidas com um número.
class Cards {
public:
    explicit Cards(const char *name) : m_client(jack_client_open(name, JackNoStartServer, nullptr))
    {
        if (m_client)
            jack_activate(m_client);
    }
    ~Cards()
    {
        if (m_client)
            jack_client_close(m_client);
    }
    bool ok() const { return m_client; }
    // Ligar: as portas aparecem uma a uma, com `gapMs` entre elas.
    std::vector<jack_port_t *> plug(const std::vector<const char *> &ports, int gapMs = 0)
    {
        std::vector<jack_port_t *> out;
        for (const char *p : ports) {
            out.push_back(jack_port_register(m_client, p, JACK_DEFAULT_AUDIO_TYPE,
                                             JackPortIsInput | JackPortIsPhysical | JackPortIsTerminal, 0));
            if (gapMs > 0)
                QTest::qWait(gapMs);
        }
        return out;
    }
    void unplug(const std::vector<jack_port_t *> &ports)
    {
        for (jack_port_t *p : ports)
            jack_port_unregister(m_client, p);
    }

private:
    jack_client_t *m_client;
};

QStringList ids(const JackBackend &j)
{
    QStringList out;
    for (const auto &d : j.playbackDevices())
        out << d.id;
    return out;
}

} // namespace

class TestJackCards : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void unplugAndReplug()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("pipewire")).isEmpty())
            QSKIP("PipeWire não instalado");
        PrivatePipeWire pw;
        if (!pw.start())
            QSKIP("não deu para subir um PipeWire separado");
        Cards usb("Fone USB");
        if (!usb.ok())
            QSKIP("JACK indisponível (rode com pw-jack)");
        const auto first = usb.plug({"playback_FL", "playback_FR"});
        usb.plug({"playback_FL-42", "playback_FR-43"});

        AudioEngine engine;
        JackBackend jack(QStringLiteral("brstream-teste"));
        std::atomic<int> changes{0};
        jack.onDevicesChanged = [&] { ++changes; };
        QVERIFY(jack.setMainDevice(QStringLiteral("Fone USB"))); // antes de abrir: só guarda
        QVERIFY2(jack.start(&engine), qPrintable(jack.errorString()));

        // Duas placas de mesmo nome são duas placas, e cada uma tem as suas portas.
        QTRY_COMPARE(ids(jack), (QStringList{"Fone USB", "Fone USB (2)"}));
        const auto devs = jack.playbackDevices();
        QCOMPARE(devs[0].ports.size(), 2);
        QCOMPARE(devs[1].ports.size(), 2);
        QVERIFY(jack.setMainDevice(QStringLiteral("Fone USB")));
        const QStringList onFirst{"L<" + devs[0].ports[0], "R<" + devs[0].ports[1]};
        const QStringList onSecond{"L<" + devs[1].ports[0], "R<" + devs[1].ports[1]};
        QTRY_COMPARE(jack.mainConnections(), onFirst);
        QVERIFY(jack.setMainDevice(QStringLiteral("Fone USB (2)")));
        QTRY_COMPARE(jack.mainConnections(), onSecond); // trocar solta a anterior
        QVERIFY(jack.setMainDevice(QStringLiteral("Fone USB")));
        QTRY_COMPARE(jack.mainConnections(), onFirst);

        // A placa em uso some: silêncio. O som não passa para a outra.
        usb.unplug(first);
        QTRY_COMPARE(ids(jack), QStringList{"Fone USB (2)"});
        jack.restoreDevices();
        QTest::qWait(200);
        QVERIFY2(jack.mainConnections().isEmpty(), qPrintable(jack.mainConnections().join(' ')));

        // Volta: religa sozinha, um canal em cada lado, seja qual for a hora da olhada.
        jack.onDevicesChanged = [&] { ++changes; QMetaObject::invokeMethod(this, [&] { jack.restoreDevices(); }, Qt::QueuedConnection); };
        usb.plug({"playback_FL", "playback_FR"}, 150); // o canal direito só aparece 150 ms depois
        QTRY_COMPARE(jack.mainConnections().size(), 2);
        QTest::qWait(300);
        QStringList now;
        for (const auto &d : jack.playbackDevices())
            if (d.id == QLatin1String("Fone USB"))
                now = {"L<" + d.ports.value(0), "R<" + d.ports.value(1)};
        QCOMPARE(now.size(), 2);
        QVERIFY2(now[0].contains(QLatin1String("playback_FL")) && now[1].contains(QLatin1String("playback_FR")),
                 qPrintable(now.join(QLatin1String(" | ")) + QLatin1String(" || ") + ids(jack).join(QLatin1String(" | "))));
        QCOMPARE(jack.mainConnections(), now);
        QVERIFY(changes.load() > 0);

        // "Primeira disponível" fica na placa em que já está.
        QVERIFY(jack.setMainDevice(QString()));
        QTest::qWait(100);
        const QStringList chosen = jack.mainConnections();
        QCOMPARE(chosen.size(), 2);
        Cards other("Outra Placa");
        other.plug({"playback_FL", "playback_FR"});
        QTRY_COMPARE(ids(jack).size(), 3);
        QTest::qWait(200);
        QCOMPARE(jack.mainConnections(), chosen);
        jack.onDevicesChanged = nullptr;
        jack.stop();
    }
};

QTEST_GUILESS_MAIN(TestJackCards)
#include "tst_jackcards.moc"
