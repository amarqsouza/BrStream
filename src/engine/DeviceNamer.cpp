// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/DeviceNamer.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cstdlib>

namespace brs {

namespace {

// "Fone USB:playback_FL-42" → "playback_FL"
QString channelOf(const QString &port)
{
    static const QRegularExpression repeated(QStringLiteral("-\\d+$"));
    return port.section(QLatin1Char(':'), 1).remove(repeated);
}

// O número de repetida (0 = a primeira).
int numberOf(const QString &port)
{
    const QString name = port.section(QLatin1Char(':'), 1);
    return name == channelOf(port) ? 0 : name.section(QLatin1Char('-'), -1).toInt();
}

int distance(const QString &a, const QString &b) { return std::abs(numberOf(a) - numberOf(b)); }

int side(const QString &port)
{
    const QString c = channelOf(port).section(QLatin1Char('_'), -1);
    return c == QLatin1String("FL") ? 0 : (c == QLatin1String("FR") ? 1 : 2);
}

} // namespace

QList<AudioDevice> DeviceNamer::devices(const QStringList &ports)
{
    struct Group {
        QString client;
        QString id;           // vazio = placa nova, ainda sem nome
        qsizetype order;      // posição na lista do JACK
        QStringList channels; // nomes das portas, sem o número de repetida
        QStringList ports;
    };
    QList<Group> groups;
    // Primeiro as portas que já se conhecem, cada uma na placa de sempre: ao ligar e ao
    // desligar, as portas aparecem e somem uma a uma, e metade de uma placa não pode se
    // misturar com a outra. Depois as novas: cada uma completa uma placa de mesmo nome que não
    // tem esse canal (a de número mais próximo, porque o PipeWire numera em sequência), ou
    // começa outra placa.
    for (const bool knownOnes : {true, false}) {
        for (qsizetype i = 0; i < ports.size(); ++i) {
            const QString &port = ports[i];
            const QString known = m_ids.value(port);
            if (known.isEmpty() == knownOnes)
                continue;
            const QString client = port.section(QLatin1Char(':'), 0, 0);
            const QString channel = channelOf(port);
            auto g = groups.end();
            for (auto it = groups.begin(); it != groups.end(); ++it) {
                if (knownOnes ? it->id != known : it->client != client || it->channels.contains(channel))
                    continue;
                if (g == groups.end() || distance(port, it->ports.first()) < distance(port, g->ports.first()))
                    g = it;
            }
            if (g == groups.end()) {
                groups.push_back({client, known, i, {}, {}});
                g = groups.end() - 1;
            }
            g->order = std::min(g->order, i);
            g->channels << channel;
            g->ports << port;
        }
    }
    std::sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) { return a.order < b.order; });

    // As novas pegam o primeiro nome livre.
    QSet<QString> taken;
    for (const Group &g : std::as_const(groups))
        taken.insert(g.id);
    m_ids.clear();
    QList<AudioDevice> out;
    for (Group &g : groups) {
        for (int n = 1; g.id.isEmpty(); ++n) {
            const QString candidate = n == 1 ? g.client : QStringLiteral("%1 (%2)").arg(g.client).arg(n);
            if (!taken.contains(candidate))
                g.id = candidate;
        }
        taken.insert(g.id);
        for (const QString &port : std::as_const(g.ports))
            m_ids.insert(port, g.id);
        // Esquerdo e direito na frente, nesta ordem: o JACK pode listar o direito antes.
        std::stable_sort(g.ports.begin(), g.ports.end(), [](const QString &a, const QString &b) { return side(a) < side(b); });
        out.push_back({g.id, g.id, g.ports});
    }
    return out;
}

} // namespace brs
