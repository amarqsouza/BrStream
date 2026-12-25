// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/DspPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include "app/Station.h"
#include "library/Playlist.h"

namespace brs {

namespace {
QDoubleSpinBox *spin(QWidget *parent, double lo, double hi, double step, int decimals, const QString &suffix)
{
    auto *s = new QDoubleSpinBox(parent);
    s->setRange(lo, hi);
    s->setSingleStep(step);
    s->setDecimals(decimals);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    return s;
}
QProgressBar *grBar(QWidget *parent)
{
    auto *b = new QProgressBar(parent);
    b->setRange(0, 200); // 0..20 dB em décimos
    b->setTextVisible(false);
    b->setMaximumHeight(10);
    b->setStyleSheet(QStringLiteral("QProgressBar::chunk{background:#ff9800;}"));
    return b;
}
} // namespace

DspPanel::DspPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *outer = new QVBoxLayout(this);
    auto *bar = new QHBoxLayout;
    m_labels[0] = new QLabel(this);
    m_preset = new QComboBox(this);
    m_preset->setSizeAdjustPolicy(QComboBox::AdjustToContents); // a largura acompanha a troca de idioma
    m_save = new QPushButton(this);
    m_delete = new QPushButton(this);
    bar->addWidget(m_labels[0]);
    bar->addWidget(m_preset, 1);
    bar->addWidget(m_save);
    bar->addWidget(m_delete);
    outer->addLayout(bar);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto *content = new QWidget(scroll);
    auto *root = new QVBoxLayout(content);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);

    // 1. Equalizador
    m_eqBox = new QGroupBox(content);
    m_eqBox->setCheckable(true);
    auto *eq = new QGridLayout(m_eqBox);
    for (int i = 0; i < DspParams::kEqBands; ++i) {
        m_eqOn[size_t(i)] = new QCheckBox(QString::number(i + 1), m_eqBox);
        m_eqType[size_t(i)] = new QComboBox(m_eqBox);
        m_eqType[size_t(i)]->setSizeAdjustPolicy(QComboBox::AdjustToContents); // a largura acompanha a troca de idioma
        m_eqFreq[size_t(i)] = spin(m_eqBox, 20, 20000, 10, 0, QStringLiteral(" Hz"));
        m_eqGain[size_t(i)] = spin(m_eqBox, -15, 15, 0.5, 1, QStringLiteral(" dB"));
        m_eqQ[size_t(i)] = spin(m_eqBox, 0.3, 10, 0.1, 2, QString());
        eq->addWidget(m_eqOn[size_t(i)], i, 0);
        eq->addWidget(m_eqType[size_t(i)], i, 1);
        eq->addWidget(m_eqFreq[size_t(i)], i, 2);
        eq->addWidget(m_eqGain[size_t(i)], i, 3);
        eq->addWidget(m_eqQ[size_t(i)], i, 4);
    }
    root->addWidget(m_eqBox);

    // 2. AGC
    m_agcBox = new QGroupBox(content);
    m_agcBox->setCheckable(true);
    auto *agc = new QGridLayout(m_agcBox);
    m_agcTarget = spin(m_agcBox, -30, -10, 0.5, 1, QStringLiteral(" LUFS"));
    m_agcMax = spin(m_agcBox, 0, 12, 0.5, 1, QStringLiteral(" dB"));
    m_agcRelease = spin(m_agcBox, 3, 10, 0.5, 1, QStringLiteral(" s"));
    m_agcGain = new QLabel(m_agcBox);
    for (int k = 1; k <= 3; ++k)
        m_labels[size_t(k)] = new QLabel(m_agcBox);
    agc->addWidget(m_labels[1], 0, 0);
    agc->addWidget(m_agcTarget, 0, 1);
    agc->addWidget(m_labels[2], 0, 2);
    agc->addWidget(m_agcMax, 0, 3);
    agc->addWidget(m_labels[3], 1, 0);
    agc->addWidget(m_agcRelease, 1, 1);
    agc->addWidget(m_agcGain, 1, 2, 1, 2);
    root->addWidget(m_agcBox);

    // 3. Multibanda
    m_compBox = new QGroupBox(content);
    m_compBox->setCheckable(true);
    auto *comp = new QGridLayout(m_compBox);
    m_labels[4] = new QLabel(m_compBox);
    m_bands = new QSpinBox(m_compBox);
    m_bands->setRange(3, DspParams::kMaxBands);
    comp->addWidget(m_labels[4], 0, 0);
    comp->addWidget(m_bands, 0, 1);
    m_labels[5] = new QLabel(m_compBox);
    comp->addWidget(m_labels[5], 1, 0);
    for (int k = 0; k < DspParams::kMaxBands - 1; ++k) {
        m_xo[size_t(k)] = spin(m_compBox, 40, 16000, 10, 0, QStringLiteral(" Hz"));
        comp->addWidget(m_xo[size_t(k)], 1, 1 + k);
    }
    for (int c = 0; c < 6; ++c) {
        m_labels[size_t(6 + c)] = new QLabel(m_compBox);
        comp->addWidget(m_labels[size_t(6 + c)], 2, c);
    }
    for (int b = 0; b < DspParams::kMaxBands; ++b) {
        m_thr[size_t(b)] = spin(m_compBox, -60, 0, 0.5, 1, QStringLiteral(" dB"));
        m_ratio[size_t(b)] = spin(m_compBox, 1, 20, 0.1, 1, QStringLiteral(":1"));
        m_att[size_t(b)] = spin(m_compBox, 0.1, 200, 0.5, 1, QStringLiteral(" ms"));
        m_rel[size_t(b)] = spin(m_compBox, 5, 2000, 5, 0, QStringLiteral(" ms"));
        m_makeup[size_t(b)] = spin(m_compBox, 0, 18, 0.5, 1, QStringLiteral(" dB"));
        m_bandGr[size_t(b)] = grBar(m_compBox);
        comp->addWidget(m_thr[size_t(b)], 3 + b, 0);
        comp->addWidget(m_ratio[size_t(b)], 3 + b, 1);
        comp->addWidget(m_att[size_t(b)], 3 + b, 2);
        comp->addWidget(m_rel[size_t(b)], 3 + b, 3);
        comp->addWidget(m_makeup[size_t(b)], 3 + b, 4);
        comp->addWidget(m_bandGr[size_t(b)], 3 + b, 5);
    }
    root->addWidget(m_compBox);

    // 4. Limitador
    m_limBox = new QGroupBox(content);
    m_limBox->setCheckable(true);
    auto *lim = new QGridLayout(m_limBox);
    m_ceiling = spin(m_limBox, -6, 0, 0.1, 1, QStringLiteral(" dBTP"));
    m_limRelease = spin(m_limBox, 10, 1000, 5, 0, QStringLiteral(" ms"));
    m_limGr = grBar(m_limBox);
    m_labels[12] = new QLabel(m_limBox);
    m_labels[13] = new QLabel(m_limBox);
    m_labels[14] = new QLabel(m_limBox);
    lim->addWidget(m_labels[12], 0, 0);
    lim->addWidget(m_ceiling, 0, 1);
    lim->addWidget(m_labels[13], 0, 2);
    lim->addWidget(m_limRelease, 0, 3);
    lim->addWidget(m_labels[14], 1, 0);
    lim->addWidget(m_limGr, 1, 1, 1, 3);
    root->addWidget(m_limBox);
    root->addStretch(1);

    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(40);
    connect(m_debounce, &QTimer::timeout, this, &DspPanel::apply);
    auto changed = [this] {
        if (!m_loading)
            m_debounce->start();
    };
    for (QGroupBox *g : {m_eqBox, m_agcBox, m_compBox, m_limBox})
        connect(g, &QGroupBox::toggled, this, changed);
    for (auto *w : findChildren<QDoubleSpinBox *>())
        connect(w, &QDoubleSpinBox::valueChanged, this, changed);
    for (auto *w : m_eqOn)
        connect(w, &QCheckBox::toggled, this, changed);
    for (auto *w : m_eqType)
        connect(w, &QComboBox::currentIndexChanged, this, changed);
    connect(m_bands, &QSpinBox::valueChanged, this, [this, changed](int n) {
        for (int k = 0; k < DspParams::kMaxBands - 1; ++k)
            m_xo[size_t(k)]->setEnabled(k < n - 1);
        for (int b = 0; b < DspParams::kMaxBands; ++b)
            for (QWidget *w : std::initializer_list<QWidget *>{m_thr[size_t(b)], m_ratio[size_t(b)], m_att[size_t(b)],
                                                               m_rel[size_t(b)], m_makeup[size_t(b)], m_bandGr[size_t(b)]})
                w->setEnabled(b < n);
        changed();
    });
    connect(m_preset, &QComboBox::activated, this, [this](int i) {
        m_station.loadDspPreset(m_preset->itemData(i).toString());
        loadFromStation();
    });
    connect(m_save, &QPushButton::clicked, this, [this] {
        bool ok = false;
        QString name = QInputDialog::getText(this, tr("Save preset"), tr("Preset name:"), QLineEdit::Normal, QString(), &ok);
        if (!ok || name.isEmpty())
            return;
        name = playlist::fileNameFor(name); // o nome que vale é o do arquivo
        QString err;
        if (!m_station.saveDspPreset(name, &err))
            QMessageBox::warning(this, tr("Save preset"), err);
        rebuildPresets();
        m_preset->setCurrentIndex(std::max(0, m_preset->findData(name)));
    });
    connect(m_delete, &QPushButton::clicked, this, [this] {
        const QString name = m_preset->currentData().toString();
        if (name == QLatin1String("neutral") || name == QLatin1String("light") || name == QLatin1String("loud"))
            return; // os incluídos não se apagam
        m_station.deleteDspPreset(name);
        rebuildPresets();
    });
    connect(&station, &Station::snapshotUpdated, this, &DspPanel::updateMeters);
    retranslateUi();
    loadFromStation();
}

void DspPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void DspPanel::retranslateUi()
{
    m_labels[0]->setText(tr("Preset:"));
    m_save->setText(tr("Save as…"));
    m_delete->setText(tr("Delete"));
    m_eqBox->setTitle(tr("1. Equalizer"));
    m_agcBox->setTitle(tr("2. AGC (slow leveling)"));
    m_compBox->setTitle(tr("3. Multiband compressor"));
    m_limBox->setTitle(tr("4. Final limiter"));
    m_labels[1]->setText(tr("Target"));
    m_labels[2]->setText(tr("Max. gain"));
    m_labels[3]->setText(tr("Release"));
    m_labels[4]->setText(tr("Bands"));
    m_labels[5]->setText(tr("Crossovers"));
    const QString cols[6] = {tr("Threshold"), tr("Ratio"), tr("Attack"), tr("Release"), tr("Makeup"), tr("Reduction")};
    for (int c = 0; c < 6; ++c)
        m_labels[size_t(6 + c)]->setText(cols[c]);
    m_labels[12]->setText(tr("Ceiling"));
    m_labels[13]->setText(tr("Release"));
    m_labels[14]->setText(tr("Reduction"));
    for (auto *c : m_eqType) {
        const QSignalBlocker b(c);
        const int cur = c->currentIndex();
        c->clear();
        c->addItems({tr("Peak"), tr("Low shelf"), tr("High shelf")});
        c->setCurrentIndex(std::max(0, cur));
    }
    rebuildPresets();
}

void DspPanel::rebuildPresets()
{
    const QSignalBlocker b(m_preset);
    const QString cur = m_preset->currentData().toString();
    m_preset->clear();
    for (const QString &n : m_station.dspPresetNames())
        m_preset->addItem(Station::dspPresetLabel(n), n);
    m_preset->setCurrentIndex(std::max(0, m_preset->findData(cur)));
    // O Qt guarda a largura mínima do idioma anterior. O limite é para nomes longos do usuário.
    m_preset->setMinimumWidth(std::min(260, m_preset->sizeHint().width()));
}

void DspPanel::loadFromStation()
{
    m_loading = true;
    const DspParams &p = m_station.dspParams();
    m_eqBox->setChecked(p.eqOn);
    for (int i = 0; i < DspParams::kEqBands; ++i) {
        const auto &b = p.eq[size_t(i)];
        m_eqOn[size_t(i)]->setChecked(b.enabled);
        m_eqType[size_t(i)]->setCurrentIndex(b.type);
        m_eqFreq[size_t(i)]->setValue(b.freq);
        m_eqGain[size_t(i)]->setValue(b.gainDb);
        m_eqQ[size_t(i)]->setValue(b.q);
    }
    m_agcBox->setChecked(p.agcOn);
    m_agcTarget->setValue(p.agcTargetLufs);
    m_agcMax->setValue(p.agcMaxGainDb);
    m_agcRelease->setValue(p.agcReleaseSec);
    m_compBox->setChecked(p.compOn);
    m_bands->setValue(p.bands);
    for (int k = 0; k < DspParams::kMaxBands - 1; ++k)
        m_xo[size_t(k)]->setValue(p.crossovers[size_t(k)]);
    for (int b = 0; b < DspParams::kMaxBands; ++b) {
        const auto &c = p.comp[size_t(b)];
        m_thr[size_t(b)]->setValue(c.thresholdDb);
        m_ratio[size_t(b)]->setValue(c.ratio);
        m_att[size_t(b)]->setValue(c.attackMs);
        m_rel[size_t(b)]->setValue(c.releaseMs);
        m_makeup[size_t(b)]->setValue(c.makeupDb);
    }
    m_limBox->setChecked(p.limiterOn);
    m_ceiling->setValue(p.ceilingDbtp);
    m_limRelease->setValue(p.limiterReleaseMs);
    m_loading = false;
}

DspParams DspPanel::paramsFromUi() const
{
    DspParams p;
    p.eqOn = m_eqBox->isChecked();
    for (int i = 0; i < DspParams::kEqBands; ++i)
        p.eq[size_t(i)] = {m_eqOn[size_t(i)]->isChecked(), m_eqType[size_t(i)]->currentIndex(),
                           float(m_eqFreq[size_t(i)]->value()), float(m_eqGain[size_t(i)]->value()),
                           float(m_eqQ[size_t(i)]->value())};
    p.agcOn = m_agcBox->isChecked();
    p.agcTargetLufs = float(m_agcTarget->value());
    p.agcMaxGainDb = float(m_agcMax->value());
    p.agcReleaseSec = float(m_agcRelease->value());
    p.compOn = m_compBox->isChecked();
    p.bands = m_bands->value();
    for (int k = 0; k < DspParams::kMaxBands - 1; ++k)
        p.crossovers[size_t(k)] = float(m_xo[size_t(k)]->value());
    for (int b = 0; b < DspParams::kMaxBands; ++b)
        p.comp[size_t(b)] = {float(m_thr[size_t(b)]->value()), float(m_ratio[size_t(b)]->value()),
                             float(m_att[size_t(b)]->value()), float(m_rel[size_t(b)]->value()),
                             float(m_makeup[size_t(b)]->value())};
    p.limiterOn = m_limBox->isChecked();
    p.ceilingDbtp = float(m_ceiling->value());
    p.limiterReleaseMs = float(m_limRelease->value());
    return p;
}

void DspPanel::apply() { m_station.setDspParams(paramsFromUi()); }

void DspPanel::updateMeters()
{
    const DspMeters &m = m_station.snapshot().dspStream;
    for (int b = 0; b < DspParams::kMaxBands; ++b)
        m_bandGr[size_t(b)]->setValue(int(std::min(20.0f, m.bandGrDb[size_t(b)]) * 10));
    m_limGr->setValue(int(std::min(20.0f, m.limiterGrDb) * 10));
    m_agcGain->setText(m_station.dspParams().agcOn ? tr("gain %1 dB").arg(m.agcGainDb, 0, 'f', 1) : QString());
}

} // namespace brs
