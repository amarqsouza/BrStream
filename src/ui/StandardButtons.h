// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — Sim, Não, Cancelar etc. no idioma do programa (seção 13.5). O texto desses
// botões é do Qt (em inglês) ou do KDE (no idioma do sistema), e não acompanha a troca.
#pragma once

#include <QObject>

class QDialogButtonBox;

namespace brs {

class StandardButtons : public QObject {
    Q_OBJECT
public:
    // Vale para todas as janelas do programa. Chamar de novo não faz nada.
    static void install();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    using QObject::QObject;
    static void translate(QDialogButtonBox *box);
};

} // namespace brs
