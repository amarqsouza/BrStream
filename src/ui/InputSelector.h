// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — dropdown de entrada física (seção 5.3): lista só as entradas do
// computador (microfones, entradas de placa), a escolhida que sumiu e a opção
// de ligar à mão no qpwgraph. Usado pelo mic (Voice FX) e pela linha (mixer).
#pragma once

#include <QComboBox>

#include "engine/AudioBackend.h"

namespace brs {

class Station;

class InputSelector : public QComboBox {
    Q_OBJECT
public:
    InputSelector(Station &station, AudioInput which, QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *e) override;

private:
    void rebuild();

    Station &m_station;
    AudioInput m_which;
};

} // namespace brs
