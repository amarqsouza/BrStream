// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — dropdown de saída de uma fonte + faixa colorida impossível de
// confundir (seção 5.3.1): vermelha "NO AR", amarela "SÓ ESTÚDIO", azul "MONITOR".
#pragma once

#include <QWidget>

#include <functional>

#include "engine/EngineTypes.h"

class QComboBox;
class QLabel;

namespace brs {

class Station;

class OutputSelector : public QWidget {
    Q_OBJECT
public:
    OutputSelector(Station &station, Source source, bool showBand, QWidget *parent = nullptr);

    QComboBox *combo() const { return m_combo; }
    QLabel *band() const { return m_band; }
    // Abre o dropdown (atalhos F3/F4).
    void popup();

    // Pergunta "ir ao ar?"; os testes trocam por uma resposta automática.
    static std::function<bool(QWidget *parent, const QString &text, bool *dontAskAgain)> confirmHook;

protected:
    void changeEvent(QEvent *e) override;

private:
    void rebuild();
    void updateBand();
    void onActivated(int index);

    Station &m_station;
    Source m_source;
    QComboBox *m_combo;
    QLabel *m_band = nullptr;
    bool m_rebuilding = false;
};

} // namespace brs
