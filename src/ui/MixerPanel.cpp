// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/MixerPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

#include "app/Station.h"
#include "ui/InputSelector.h"
#include "ui/PlayerPanel.h"
#include "ui/VuMeter.h"

namespace brs {

CrossfaderSlider::CrossfaderSlider(QWidget *parent) : QSlider(Qt::Horizontal, parent)
{
    setRange(-1000, 1000);
    setValue(0);
    setPageStep(100);
    setTickPosition(QSlider::TicksBelow);
    setTickInterval(500);
    // Trava magnética no meio: ±3% do curso.
    connect(this, &QSlider::valueChanged, this, [this](int v) {
        if (v != 0 && std::abs(v) <= 30)
            setValue(0);
    });
}

void CrossfaderSlider::mouseDoubleClickEvent(QMouseEvent *) { setValue(0); }

MixerPanel::MixerPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QVBoxLayout(this);
    auto *xfRow = new QHBoxLayout;
    m_xfLeft = new QLabel(this);
    m_xfRight = new QLabel(this);
    m_xf = new CrossfaderSlider(this);
    m_xfValue = new QLabel(this);
    m_xfValue->setMinimumWidth(90);
    xfRow->addWidget(m_xfLeft);
    xfRow->addWidget(m_xf, 1);
    xfRow->addWidget(m_xfRight);
    xfRow->addWidget(m_xfValue);
    root->addLayout(xfRow);
    auto *xfOpts = new QHBoxLayout;
    m_xfCurve = new QComboBox(this);
    m_xfCurve->setSizeAdjustPolicy(QComboBox::AdjustToContents); // a largura acompanha a troca de idioma
    m_xfMonitors = new QCheckBox(this);
    xfOpts->addWidget(m_xfCurve);
    xfOpts->addWidget(m_xfMonitors);
    xfOpts->addStretch(1);
    root->addLayout(xfOpts);

    auto *strips = new QHBoxLayout;
    const Source sources[5] = {Source::Player1, Source::Player2, Source::Sfx, Source::Mic, Source::Line};
    for (int i = 0; i < 5; ++i) {
        Strip &st = m_strips[size_t(i)];
        auto *col = new QVBoxLayout;
        st.name = new QLabel(this);
        st.name->setAlignment(Qt::AlignCenter);
        QFont f = st.name->font();
        f.setBold(true);
        st.name->setFont(f);
        st.output = new QLabel(this);
        st.output->setAlignment(Qt::AlignCenter);
        st.output->setWordWrap(true);
        QFont small = st.output->font();
        small.setPointSizeF(small.pointSizeF() * 0.85);
        st.output->setFont(small);
        st.duck = new QLabel(this);
        st.duck->setAlignment(Qt::AlignCenter);
        st.duck->setStyleSheet(QStringLiteral("color:#ff9800;font-weight:bold;"));
        st.fader = new QSlider(Qt::Vertical, this);
        st.fader->setRange(0, 1000);
        st.gain = new QLabel(this);
        st.gain->setAlignment(Qt::AlignCenter);
        st.vu = new VuMeter(Qt::Vertical, this);
        st.vu->setFixedWidth(18);
        // Abaixo disso o fader fica inútil: melhor o painel rolar.
        st.fader->setMinimumHeight(90);
        st.vu->setMinimumHeight(90);
        auto *fv = new QHBoxLayout;
        fv->addWidget(st.fader);
        fv->addWidget(st.vu);
        col->addWidget(st.name);
        col->addWidget(st.output);
        col->addLayout(fv, 1);
        col->addWidget(st.gain);
        col->addWidget(st.duck);
        strips->addLayout(col);
        const Source src = sources[i];
        connect(st.fader, &QSlider::valueChanged, this, [this, src, i](int v) {
            m_station.setFader(src, faderToGain(v));
            m_strips[size_t(i)].gain->setText(gainLabel(faderToGain(v)));
        });
    }
    // Master: o único que afeta tudo, separado e identificado (seção 5.6.1).
    auto *mcol = new QVBoxLayout;
    m_masterLabel = new QLabel(this);
    m_masterLabel->setAlignment(Qt::AlignCenter);
    m_masterLabel->setStyleSheet(QStringLiteral("font-weight:bold;color:#c62828;"));
    m_master = new QSlider(Qt::Vertical, this);
    m_master->setRange(0, 1000);
    m_masterGain = new QLabel(this);
    m_masterGain->setAlignment(Qt::AlignCenter);
    mcol->addWidget(m_masterLabel);
    mcol->addWidget(m_master, 1, Qt::AlignHCenter);
    mcol->addWidget(m_masterGain);
    strips->addSpacing(12);
    strips->addLayout(mcol);
    // VUs do streaming e da placa principal.
    auto *vus = new QGridLayout;
    m_vuStream = new VuMeter(Qt::Vertical, this);
    m_vuMain = new VuMeter(Qt::Vertical, this);
    m_vuStream->setFixedWidth(22);
    m_vuMain->setFixedWidth(22);
    m_master->setMinimumHeight(90);
    m_vuStream->setMinimumHeight(90);
    m_vuMain->setMinimumHeight(90);
    m_vuStreamLabel = new QLabel(this);
    m_vuMainLabel = new QLabel(this);
    vus->addWidget(m_vuStream, 0, 0, Qt::AlignHCenter);
    vus->addWidget(m_vuMain, 0, 1, Qt::AlignHCenter);
    vus->addWidget(m_vuStreamLabel, 1, 0);
    vus->addWidget(m_vuMainLabel, 1, 1);
    strips->addSpacing(12);
    strips->addLayout(vus);
    root->addLayout(strips, 1);
    // Entrada física do canal Linha (um mixer de mesa, por exemplo).
    auto *lineRow = new QHBoxLayout;
    m_lineInputLabel = new QLabel(this);
    m_lineInput = new InputSelector(station, AudioInput::Line, this);
    m_lineInputLabel->setBuddy(m_lineInput);
    lineRow->addWidget(m_lineInputLabel);
    lineRow->addWidget(m_lineInput, 1); // metade do espaço livre: o nome aparece inteiro
    lineRow->addStretch(1);
    root->addLayout(lineRow);

    connect(m_xf, &QSlider::valueChanged, this, [this](int v) {
        if (v != m_xf->value())
            return; // emissão atrasada: a trava do centro já mudou o valor
        m_station.setCrossfader(float(v) / 1000.0f);
        updateFromSnapshot();
    });
    connect(m_xfCurve, &QComboBox::activated, this,
            [this](int i) { m_station.setCrossfaderCurve(CrossfaderCurve(m_xfCurve->itemData(i).toInt())); });
    connect(m_xfMonitors, &QCheckBox::toggled, this, [this](bool on) {
        m_station.setCrossfaderOnMonitors(on);
        m_station.settings().setValue(QStringLiteral("mixer/crossfader_on_monitors"), on);
    });
    connect(m_master, &QSlider::valueChanged, this, [this](int v) {
        m_station.setMaster(faderToGain(v));
        m_masterGain->setText(gainLabel(faderToGain(v)));
    });
    connect(&station, &Station::snapshotUpdated, this, &MixerPanel::updateFromSnapshot);
    connect(&station, &Station::mixerChanged, this, &MixerPanel::syncFromStation);
    connect(&station, &Station::outputsChanged, this, &MixerPanel::retranslateUi);
    retranslateUi();
    syncFromStation();
}

QComboBox *MixerPanel::lineInputSelector() const { return m_lineInput; }

void MixerPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void MixerPanel::retranslateUi()
{
    m_xfLeft->setText(tr("Player 1"));
    m_xfRight->setText(tr("Player 2"));
    m_xf->setToolTip(tr("Crossfader: double-click to center"));
    const QSignalBlocker b(m_xfCurve);
    m_xfCurve->clear();
    m_xfCurve->addItem(tr("Linear curve"), int(CrossfaderCurve::Linear));
    m_xfCurve->addItem(tr("Smooth curve"), int(CrossfaderCurve::Smooth));
    m_xfCurve->addItem(tr("Fast cut"), int(CrossfaderCurve::FastCut));
    m_xfCurve->setCurrentIndex(std::max(0, m_xfCurve->findData(int(m_station.crossfaderCurve()))));
    m_xfMonitors->setText(tr("Crossfader also on monitors"));
    const QString names[5] = {tr("Player 1"), tr("Player 2"), tr("SFX"), tr("Mic"), tr("Line")};
    const Source sources[5] = {Source::Player1, Source::Player2, Source::Sfx, Source::Mic, Source::Line};
    for (int i = 0; i < 5; ++i) {
        m_strips[size_t(i)].name->setText(names[i]);
        m_strips[size_t(i)].output->setText(Station::outputLabel(m_station.sourceOutput(sources[i])));
        m_strips[size_t(i)].gain->setText(gainLabel(faderToGain(m_strips[size_t(i)].fader->value())));
    }
    m_masterLabel->setText(tr("Master"));
    m_masterGain->setText(gainLabel(faderToGain(m_master->value())));
    m_vuStreamLabel->setText(tr("Stream"));
    m_vuMainLabel->setText(tr("Main"));
    m_lineInputLabel->setText(tr("Line input:"));
    updateFromSnapshot();
}

void MixerPanel::syncFromStation()
{
    const Source sources[5] = {Source::Player1, Source::Player2, Source::Sfx, Source::Mic, Source::Line};
    for (int i = 0; i < 5; ++i) {
        QSlider *f = m_strips[size_t(i)].fader;
        const int v = gainToFader(m_station.fader(sources[i]));
        if (f->value() != v) {
            const QSignalBlocker b(f);
            f->setValue(v);
            m_strips[size_t(i)].gain->setText(gainLabel(m_station.fader(sources[i])));
        }
    }
    const int xv = int(std::lround(m_station.crossfader() * 1000.0f));
    if (m_xf->value() != xv) {
        const QSignalBlocker b(m_xf);
        m_xf->setValue(xv);
    }
    const int mv = gainToFader(m_station.master());
    if (m_master->value() != mv) {
        const QSignalBlocker b(m_master);
        m_master->setValue(mv);
        m_masterGain->setText(gainLabel(m_station.master()));
    }
    updateFromSnapshot();
}

void MixerPanel::updateFromSnapshot()
{
    const EngineSnapshot &s = m_station.snapshot();
    const float x = m_station.crossfader();
    const CrossfaderGains g = crossfaderGains(x, m_station.crossfaderCurve());
    if (std::abs(x) < 0.001f)
        m_xfValue->setText(tr("center"));
    else
        m_xfValue->setText(x < 0 ? tr("P2 %1").arg(gainLabel(g.player2)) : tr("P1 %1").arg(gainLabel(g.player1)));
    const Source sources[5] = {Source::Player1, Source::Player2, Source::Sfx, Source::Mic, Source::Line};
    for (int i = 0; i < 5; ++i) {
        const int si = int(sources[i]);
        const MeterValues &m = s.sources[si];
        m_strips[size_t(i)].vu->setLevels(m.peak[0], m.peak[1], m.rms[0], m.rms[1]);
        const float duck = s.duckGain[si];
        m_strips[size_t(i)].duck->setText(duck < 0.999f ? gainLabel(duck) : QString());
    }
    const MeterValues &st = s.buses[kBusStream];
    const MeterValues &mn = s.buses[kBusMain];
    m_vuStream->setLevels(st.peak[0], st.peak[1], st.rms[0], st.rms[1]);
    m_vuMain->setLevels(mn.peak[0], mn.peak[1], mn.rms[0], mn.rms[1]);
}

} // namespace brs
