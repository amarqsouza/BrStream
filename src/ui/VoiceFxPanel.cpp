// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/VoiceFxPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include "app/Station.h"
#include "ui/InputSelector.h"
#include "ui/OutputSelector.h"
#include "ui/PlayerPanel.h"
#include "ui/VuMeter.h"

namespace brs {

VoiceFxPanel::VoiceFxPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    setFocusPolicy(Qt::StrongFocus);
    auto *root = new QHBoxLayout(this);
    auto *left = new QVBoxLayout;
    m_mic = new QPushButton(this);
    m_mic->setCheckable(true);
    m_mic->setMinimumHeight(56);
    QFont f = m_mic->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.3);
    m_mic->setFont(f);
    m_holdMode = new QCheckBox(this);
    left->addWidget(m_mic);
    left->addWidget(m_holdMode);
    m_inputLabel = new QLabel(this);
    m_input = new InputSelector(station, AudioInput::Mic, this);
    m_inputLabel->setBuddy(m_input);
    m_outputLabel = new QLabel(this);
    m_output = new OutputSelector(station, Source::Mic, false, this);
    // Entrada e saída ao lado do rótulo, para o painel não crescer em altura; num
    // painel estreito, o dropdown desce para baixo do rótulo.
    auto *routing = new QFormLayout;
    routing->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    routing->setRowWrapPolicy(QFormLayout::WrapLongRows);
    routing->addRow(m_inputLabel, m_input);
    routing->addRow(m_outputLabel, m_output);
    left->addLayout(routing);
    m_duck = new QCheckBox(this);
    m_gate = new QCheckBox(this);
    left->addWidget(m_duck);
    left->addWidget(m_gate);
    m_depthTitle = new QLabel(this);
    left->addWidget(m_depthTitle);
    auto *depth = new QFormLayout;
    for (int i = 0; i < 3; ++i) {
        m_depthLabels[size_t(i)] = new QLabel(this);
        m_depths[size_t(i)] = new QComboBox(this);
        m_depths[size_t(i)]->setSizeAdjustPolicy(QComboBox::AdjustToContents); // a largura acompanha a troca de idioma
        depth->addRow(m_depthLabels[size_t(i)], m_depths[size_t(i)]);
    }
    left->addLayout(depth);
    left->addStretch(1);
    root->addLayout(left, 1);

    auto *sliders = new QGridLayout;
    m_gainLabel = new QLabel(this);
    m_gain = new QSlider(Qt::Vertical, this);
    m_gain->setRange(-120, 240); // -12..+24 dB em décimos
    m_gainValue = new QLabel(this);
    m_faderLabel = new QLabel(this);
    m_fader = new QSlider(Qt::Vertical, this);
    m_fader->setRange(0, 1000);
    m_faderValue = new QLabel(this);
    m_vu = new VuMeter(Qt::Vertical, this);
    m_vu->setFixedWidth(18);
    sliders->addWidget(m_gainLabel, 0, 0, Qt::AlignHCenter);
    sliders->addWidget(m_faderLabel, 0, 1, Qt::AlignHCenter);
    sliders->addWidget(m_gain, 1, 0, Qt::AlignHCenter);
    sliders->addWidget(m_fader, 1, 1, Qt::AlignHCenter);
    sliders->addWidget(m_vu, 1, 2, Qt::AlignHCenter);
    sliders->addWidget(m_gainValue, 2, 0, Qt::AlignHCenter);
    sliders->addWidget(m_faderValue, 2, 1, Qt::AlignHCenter);
    root->addLayout(sliders);

    connect(m_mic, &QPushButton::toggled, this, [this](bool on) {
        if (!m_holdMode->isChecked())
            m_station.setMicOpen(on);
    });
    connect(m_mic, &QPushButton::pressed, this, [this] {
        if (m_holdMode->isChecked())
            m_station.setMicOpen(true);
    });
    connect(m_mic, &QPushButton::released, this, [this] {
        if (m_holdMode->isChecked()) {
            m_station.setMicOpen(false);
            const QSignalBlocker b(m_mic);
            m_mic->setChecked(false);
        }
    });
    connect(m_holdMode, &QCheckBox::toggled, this, [this](bool hold) {
        m_station.settings().setValue(QStringLiteral("voicefx/hold_mode"), hold);
        if (hold) {
            m_station.setMicOpen(false);
            const QSignalBlocker b(m_mic);
            m_mic->setChecked(false);
        }
    });
    connect(m_gain, &QSlider::valueChanged, this, [this](int v) {
        m_station.setMicGainDb(v / 10.0);
        m_gainValue->setText(QStringLiteral("%1 dB").arg(v / 10.0, 0, 'f', 1));
    });
    connect(m_fader, &QSlider::valueChanged, this, [this](int v) {
        m_station.setFader(Source::Mic, faderToGain(v));
        m_faderValue->setText(gainLabel(faderToGain(v)));
    });
    connect(m_duck, &QCheckBox::toggled, this, [this](bool on) { m_station.setDuckEnabled(on); });
    connect(m_gate, &QCheckBox::toggled, this, [this](bool on) { m_station.setMicGate(on); });
    const Source depthSources[3] = {Source::Player1, Source::Player2, Source::Sfx};
    for (int i = 0; i < 3; ++i) {
        connect(m_depths[size_t(i)], &QComboBox::activated, this, [this, i, depthSources](int idx) {
            const QVariant v = m_depths[size_t(i)]->itemData(idx);
            m_station.setDuckDepth(depthSources[i], v.isValid() ? std::optional<double>(v.toDouble()) : std::nullopt);
            if (depthSources[i] == Source::Sfx)
                m_station.settings().setValue(QStringLiteral("voicefx/sfx_duck_db"), v);
        });
    }
    connect(&station, &Station::snapshotUpdated, this, &VoiceFxPanel::updateFromSnapshot);
    connect(&station, &Station::mixerChanged, this, &VoiceFxPanel::sync);
    m_holdMode->setChecked(station.settings().value(QStringLiteral("voicefx/hold_mode"), false).toBool());
    retranslateUi();
    sync();
}

void VoiceFxPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

// Espaço com o foco no painel: mic enquanto pressionado (seção 13.4).
void VoiceFxPanel::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        m_station.setMicOpen(true);
        return;
    }
    QWidget::keyPressEvent(e);
}

void VoiceFxPanel::keyReleaseEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        m_station.setMicOpen(false);
        return;
    }
    QWidget::keyReleaseEvent(e);
}

void VoiceFxPanel::retranslateUi()
{
    m_holdMode->setText(tr("Only while pressed"));
    m_inputLabel->setText(tr("Mic input:"));
    m_outputLabel->setText(tr("Mic output:"));
    m_duck->setText(tr("Duck the music when the mic opens"));
    m_gate->setText(tr("Gate (below -50 dBFS doesn't hold the ducking)"));
    m_depthTitle->setText(tr("Ducking depth:"));
    m_depthLabels[0]->setText(tr("Player 1"));
    m_depthLabels[1]->setText(tr("Player 2"));
    m_depthLabels[2]->setText(tr("SFX"));
    for (auto *c : m_depths) {
        const QSignalBlocker b(c);
        c->clear();
        c->addItem(tr("Don't duck"));
        for (int db = 0; db >= -30; db -= 3)
            c->addItem(QStringLiteral("%1 dB").arg(db), double(db));
    }
    m_gainLabel->setText(tr("Gain"));
    m_faderLabel->setText(tr("Mic"));
    sync();
}

QComboBox *VoiceFxPanel::inputSelector() const { return m_input; }

void VoiceFxPanel::sync()
{
    const QSignalBlocker b1(m_mic), b2(m_gain), b3(m_fader), b4(m_duck), b5(m_gate);
    m_mic->setChecked(m_station.micOpen());
    m_mic->setText(m_station.micOpen() ? tr("MIC OPEN") : tr("Mic closed"));
    m_mic->setStyleSheet(m_station.micOpen() ? QStringLiteral("background:#c62828;color:white;") : QString());
    m_gain->setValue(int(std::lround(m_station.micGainDb() * 10.0)));
    m_gainValue->setText(QStringLiteral("%1 dB").arg(m_station.micGainDb(), 0, 'f', 1));
    m_fader->setValue(gainToFader(m_station.fader(Source::Mic)));
    m_faderValue->setText(gainLabel(m_station.fader(Source::Mic)));
    m_duck->setChecked(m_station.duckEnabled());
    m_gate->setChecked(m_station.micGate());
    const std::optional<double> depths[3] = {
        m_station.playerConfig(0).duckDb, m_station.playerConfig(1).duckDb,
        m_station.settings().value(QStringLiteral("voicefx/sfx_duck_db")).isValid()
            ? std::optional<double>(m_station.settings().value(QStringLiteral("voicefx/sfx_duck_db")).toDouble())
            : std::nullopt};
    for (int i = 0; i < 3; ++i) {
        const QSignalBlocker b(m_depths[size_t(i)]);
        if (!depths[i]) {
            m_depths[size_t(i)]->setCurrentIndex(0);
            continue;
        }
        // O valor mais próximo da lista.
        int best = 1;
        double dist = 1e9;
        for (int k = 1; k < m_depths[size_t(i)]->count(); ++k) {
            const double d = std::abs(m_depths[size_t(i)]->itemData(k).toDouble() - *depths[i]);
            if (d < dist) {
                dist = d;
                best = k;
            }
        }
        m_depths[size_t(i)]->setCurrentIndex(best);
    }
}

void VoiceFxPanel::updateFromSnapshot()
{
    const EngineSnapshot &s = m_station.snapshot();
    m_vu->setLevels(s.micInput.peak[0], s.micInput.peak[1], s.micInput.rms[0], s.micInput.rms[1]);
    if (s.micOpen != m_mic->isChecked())
        sync();
}

} // namespace brs
