// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — das portas físicas do JACK para a lista de placas (seção 5.3), separando
// placas de mesmo nome (duas USB do mesmo modelo).
#pragma once

#include <QHash>
#include <QStringList>

#include "engine/AudioBackend.h"

namespace brs {

// O PipeWire dá o mesmo nome às duas placas e só numera as portas repetidas:
//   Fone USB:playback_FL, Fone USB:playback_FR, Fone USB:playback_FL-42, Fone USB:playback_FR-43
// Cada placa ganha um nome próprio ("Fone USB", "Fone USB (2)"), que é dela enquanto ela
// estiver ligada: se a primeira for desconectada, a segunda não toma o nome (nem o som) dela.
// Entre uma execução e outra, vale a ordem em que o PipeWire as lista.
class DeviceNamer {
public:
    QList<AudioDevice> devices(const QStringList &ports);

private:
    QHash<QString, QString> m_ids; // porta → nome dado à placa dela
};

} // namespace brs
