// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/OutputSelector.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QLabel>
#include <QMessageBox>
#include <QBoxLayout>
#include <QVBoxLayout>

#include "app/Station.h"

namespace brs {

std::function<bool(QWidget *, const QString &, bool *)> OutputSelector::confirmHook =
    [](QWidget *parent, const QString &text, bool *dontAsk) {
        QMessageBox box(QMessageBox::Warning, QObject::tr("Go on air?"), text, QMessageBox::Yes | QMessageBox::No, parent);
        box.setDefaultButton(QMessageBox::No);
        auto *cb = new QCheckBox(QObject::tr("Don't ask again"), &box);
        box.setCheckBox(cb);
        const bool yes = box.exec() == QMessageBox::Yes;
        if (dontAsk)
            *dontAsk = cb->isChecked();
        return yes;
    };

OutputSelector::OutputSelector(Station &station, Source source, bool showBand, QWidget *parent)
    : QWidget(parent), m_station(station), m_source(source)
{
    // Com a faixa (players): faixa e dropdown na mesma linha, para sobrar
    // altura para a fila. Sem a faixa: só o dropdown.
    auto *lay = new QBoxLayout(showBand ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom, this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    if (showBand) {
        m_band = new QLabel(this);
        m_band->setAlignment(Qt::AlignCenter);
        m_band->setMinimumHeight(28);
        QFont f = m_band->font();
        f.setBold(true);
        f.setPointSizeF(f.pointSizeF() * 1.25);
        m_band->setFont(f);
        m_band->setWordWrap(true);
        lay->addWidget(m_band, 1);
    }
    m_combo = new QComboBox(this);
    if (showBand) {
        m_combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    } else {
        m_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        m_combo->setMinimumContentsLength(14);
    }
    lay->addWidget(m_combo);
    connect(m_combo, &QComboBox::activated, this, &OutputSelector::onActivated);
    connect(&station, &Station::devicesChanged, this, &OutputSelector::rebuild);
    connect(&station, &Station::outputsChanged, this, &OutputSelector::rebuild);
    rebuild();
}

void OutputSelector::popup() { m_combo->showPopup(); }

void OutputSelector::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        rebuild();
    QWidget::changeEvent(e);
}

void OutputSelector::rebuild()
{
    m_rebuilding = true;
    m_combo->clear();
    QStringList outs;
    if (m_source != Source::Preview)
        outs << QStringLiteral("main") << QStringLiteral("main_stream") << QStringLiteral("stream");
    else
        outs << QStringLiteral("main");
    // Ao lado da faixa, a largura é a das saídas fixas: os nomes das placas são longos e
    // tomariam o lugar dela. A lista aberta e a dica mostram o nome inteiro.
    if (m_band) {
        for (const QString &o : std::as_const(outs))
            m_combo->addItem(Station::outputLabel(o), o);
        m_combo->setMaximumWidth(QWIDGETSIZE_MAX);
        m_combo->setMaximumWidth(m_combo->sizeHint().width());
        m_combo->clear();
    }
    // As placas extras só existem como monitoramento (nunca levam ao streaming).
    for (const auto &d : m_station.devices())
        if (d.id != m_station.mainDevice())
            outs << QStringLiteral("monitor:") + d.id;
    const QString cur = m_station.sourceOutput(m_source);
    if (!outs.contains(cur))
        outs << cur; // placa desconectada: continua listada
    for (const QString &o : std::as_const(outs))
        m_combo->addItem(Station::outputLabel(o), o);
    m_combo->setCurrentIndex(std::max(0, m_combo->findData(cur)));
    m_combo->setToolTip(m_combo->currentText());
    m_combo->view()->setMinimumWidth(m_combo->view()->sizeHintForColumn(0) + 24);
    m_rebuilding = false;
    updateBand();
}

void OutputSelector::updateBand()
{
    if (!m_band)
        return;
    const QString out = m_station.sourceOutput(m_source);
    QString text, style;
    bool missing = out.startsWith(QLatin1String("monitor:"));
    if (missing) {
        missing = true;
        for (const auto &d : m_station.devices())
            if (QStringLiteral("monitor:") + d.id == out)
                missing = false;
    }
    if (out == QLatin1String("main_stream") || out == QLatin1String("stream")) {
        text = tr("ON AIR");
        style = QStringLiteral("background:#c62828;color:white;");
    } else if (out == QLatin1String("main")) {
        text = tr("STUDIO ONLY");
        style = QStringLiteral("background:#f9a825;color:black;");
    } else if (missing) {
        text = tr("NO OUTPUT — card disconnected");
        style = QStringLiteral("background:#424242;color:#ffcc80;");
    } else if (out.startsWith(QLatin1String("monitor:"))) {
        text = tr("MONITOR — %1").arg(out.mid(8));
        style = QStringLiteral("background:#1565c0;color:white;");
    } else {
        text = tr("NO OUTPUT");
        style = QStringLiteral("background:#424242;color:white;");
    }
    m_band->setText(text);
    m_band->setStyleSheet(style + QStringLiteral("border-radius:4px;padding:2px 4px;"));
}

void OutputSelector::onActivated(int index)
{
    if (m_rebuilding)
        return;
    const QString out = m_combo->itemData(index).toString();
    Station::OutputResult r = m_station.setSourceOutput(m_source, out, false);
    if (r == Station::OutputResult::NeedsConfirmation) {
        bool dontAsk = false;
        const bool yes = confirmHook(this, tr("This source is playing. Put it on the air now?"), &dontAsk);
        if (dontAsk)
            m_station.settings().setValue(QStringLiteral("audio/confirm_on_air"), false);
        if (yes)
            r = m_station.setSourceOutput(m_source, out, true);
    }
    rebuild(); // volta à saída real se não aplicou
}

} // namespace brs
