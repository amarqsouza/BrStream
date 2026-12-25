// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Das portas do JACK para a lista de placas: duas placas de mesmo nome são duas placas.
#include <QtTest>

#include "engine/DeviceNamer.h"

using namespace brs;

namespace {
QStringList ids(const QList<AudioDevice> &l)
{
    QStringList out;
    for (const auto &d : l)
        out << d.id;
    return out;
}
const QStringList kFirst{"Fone:playback_FL", "Fone:playback_FR"};
const QStringList kSecond{"Fone:playback_FL-42", "Fone:playback_FR-43"};
const QStringList kOnboard{"Onboard:playback_FL", "Onboard:playback_FR"};
} // namespace

class TestDevices : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void differentNames()
    {
        DeviceNamer n;
        const auto l = n.devices(kOnboard + kFirst);
        QCOMPARE(ids(l), (QStringList{"Onboard", "Fone"}));
        QCOMPARE(l[1].ports, kFirst);
    }

    void equalCardsAreTwo()
    {
        DeviceNamer n;
        const auto l = n.devices(kFirst + kSecond);
        QCOMPARE(ids(l), (QStringList{"Fone", "Fone (2)"}));
        QCOMPARE(l[0].ports, kFirst);
        QCOMPARE(l[1].ports, kSecond);
    }

    // A primeira sai: a segunda não pode tomar o nome dela, ou o som passaria de uma para a
    // outra sem ninguém pedir. Quando a primeira volta (com outros números), o nome é dela.
    void theOtherCardKeepsItsName()
    {
        DeviceNamer n;
        n.devices(kFirst + kSecond);
        QCOMPARE(ids(n.devices(kSecond)), QStringList{"Fone (2)"});
        const auto l = n.devices(kSecond + QStringList{"Fone:playback_FL", "Fone:playback_FR"});
        QCOMPARE(ids(l), (QStringList{"Fone (2)", "Fone"}));
        n.devices(kFirst);
        const auto back = n.devices(kFirst + QStringList{"Fone:playback_FL-77", "Fone:playback_FR-78"});
        QCOMPARE(ids(back), (QStringList{"Fone", "Fone (2)"}));
    }

    // As portas de uma placa que sai também somem uma a uma: o que sobra dela não se mistura
    // com a outra.
    void portsLeaveOneByOne()
    {
        DeviceNamer n;
        n.devices(kFirst + kSecond);
        const auto half = n.devices(QStringList{"Fone:playback_FR"} + kSecond);
        QCOMPARE(ids(half), (QStringList{"Fone", "Fone (2)"}));
        QCOMPARE(half[1].ports, kSecond);
        QCOMPARE(ids(n.devices(kSecond)), QStringList{"Fone (2)"});
    }

    // O JACK pode listar o canal direito antes: os lados não se invertem.
    void leftIsAlwaysFirst()
    {
        DeviceNamer n;
        QCOMPARE(n.devices({"Fone:playback_FR", "Fone:playback_FL"})[0].ports, kFirst);
        DeviceNamer s; // caixas 5.1: esquerdo e direito na frente, o resto na ordem
        QCOMPARE(s.devices({"S:playback_FC", "S:playback_FR", "S:playback_LFE", "S:playback_FL"})[0].ports,
                 (QStringList{"S:playback_FL", "S:playback_FR", "S:playback_FC", "S:playback_LFE"}));
    }

    // As portas de uma placa que volta aparecem uma a uma.
    void portsArriveOneByOne()
    {
        DeviceNamer n;
        n.devices(kFirst);
        QCOMPARE(ids(n.devices(kFirst + QStringList{"Fone:playback_FL-42"})), (QStringList{"Fone", "Fone (2)"}));
        QCOMPARE(n.devices(kFirst + kSecond)[1].ports, kSecond);
        // O lado que chega depois pode vir antes na lista.
        DeviceNamer m;
        m.devices(QStringList{"Fone:playback_FL"} + kSecond);
        const auto l = m.devices(QStringList{"Fone:playback_FR", "Fone:playback_FL"} + kSecond);
        QCOMPARE(ids(l), (QStringList{"Fone", "Fone (2)"}));
        QCOMPARE(l[0].ports, kFirst);
        QCOMPARE(ids(n.devices(kFirst + kSecond)), (QStringList{"Fone", "Fone (2)"}));
    }

    void threeAndMono()
    {
        DeviceNamer n;
        QCOMPARE(ids(n.devices({"Mic:capture_MONO", "Mic:capture_MONO-50", "Mic:capture_MONO-61"})),
                 (QStringList{"Mic", "Mic (2)", "Mic (3)"}));
        QVERIFY(n.devices({}).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestDevices)
#include "tst_devices.moc"
