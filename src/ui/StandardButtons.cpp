// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/StandardButtons.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QEvent>
#include <QPointer>
#include <QPushButton>

namespace brs {

void StandardButtons::install()
{
    static QPointer<StandardButtons> self;
    if (self || !qApp)
        return;
    self = new StandardButtons(qApp);
    qApp->installEventFilter(self);
}

bool StandardButtons::eventFilter(QObject *o, QEvent *e)
{
    // Polish vem antes de a janela calcular o tamanho; Show pega o que entrou depois.
    if (e->type() == QEvent::Polish || e->type() == QEvent::Show) {
        if (auto *box = qobject_cast<QDialogButtonBox *>(o))
            translate(box);
    } else if (e->type() == QEvent::LanguageChange) {
        // O próprio Qt refaz os textos neste evento: o nosso entra em seguida.
        if (auto *box = qobject_cast<QDialogButtonBox *>(o))
            QMetaObject::invokeMethod(box, [box] { translate(box); }, Qt::QueuedConnection);
    }
    return false;
}

void StandardButtons::translate(QDialogButtonBox *box)
{
    const auto set = [box](QDialogButtonBox::StandardButton which, const QString &text) {
        if (QPushButton *b = box->button(which); b && b->text() != text)
            b->setText(text);
    };
    set(QDialogButtonBox::Ok, tr("OK"));
    set(QDialogButtonBox::Cancel, tr("Cancel"));
    set(QDialogButtonBox::Yes, tr("&Yes"));
    set(QDialogButtonBox::No, tr("&No"));
    set(QDialogButtonBox::Save, tr("Save"));
}

} // namespace brs
