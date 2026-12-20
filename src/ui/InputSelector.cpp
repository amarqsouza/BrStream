// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/InputSelector.h"

#include <QAbstractItemView>
#include <QEvent>
#include <QStandardItemModel>

#include <algorithm>

#include "app/Station.h"

namespace brs {

InputSelector::InputSelector(Station &station, AudioInput which, QWidget *parent)
    : QComboBox(parent), m_station(station), m_which(which)
{
    // Nomes de placa são longos: o dropdown não alarga o painel; a lista aberta
    // e a dica mostram o nome inteiro.
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setMinimumContentsLength(14);
    connect(this, &QComboBox::activated, this, [this](int idx) {
        const QVariant v = itemData(idx);
        if (v.isValid())
            m_station.setInputChoice(m_which, v.toString());
    });
    connect(&station, &Station::devicesChanged, this, &InputSelector::rebuild);
    rebuild();
}

void InputSelector::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        rebuild();
    QComboBox::changeEvent(e);
}

void InputSelector::rebuild()
{
    const QSignalBlocker b(this);
    clear();
    const QString chosen = m_station.inputChoice(m_which);
    const QString manual = QString::fromLatin1(Station::kInputManual);
    const QList<AudioDevice> devs = m_station.inputDevices();
    for (const auto &d : devs)
        addItem(d.name, d.id);
    if (devs.isEmpty() && chosen.isEmpty()) {
        addItem(tr("No input found"));
        if (auto *m = qobject_cast<QStandardItemModel *>(model()))
            m->item(0)->setEnabled(false);
    }
    if (!chosen.isEmpty() && chosen != manual && findData(chosen) < 0)
        addItem(tr("%1 (unplugged)").arg(chosen), chosen);
    addItem(tr("None (connect by hand in qpwgraph)"), manual);
    setCurrentIndex(chosen.isEmpty() ? 0 : std::max(0, findData(chosen)));
    setToolTip(currentText());
    view()->setMinimumWidth(view()->sizeHintForColumn(0) + 24);
}

} // namespace brs
