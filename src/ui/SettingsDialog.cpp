// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/SettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "app/Station.h"
#include "ui/InputSelector.h"

namespace brs {

SettingsDialog::SettingsDialog(Station &station, QWidget *parent) : QDialog(parent), m_station(station)
{
    setWindowTitle(tr("Settings"));
    auto *root = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    tabs->addTab(generalTab(), tr("General"));
    tabs->addTab(audioTab(), tr("Audio"));
    tabs->addTab(autoDjTab(), tr("Auto DJ"));
    tabs->addTab(streamTab(), tr("Broadcast and recording"));
    root->addWidget(tabs);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, [this] {
        apply();
        accept();
    });
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(bb);
    resize(640, 560);
}

QWidget *SettingsDialog::generalTab()
{
    QSettings &s = m_station.settings();
    auto *w = new QWidget(this);
    auto *f = new QFormLayout(w);
    m_clock = new QComboBox(w);
    m_clock->addItem(tr("24 hours (14:05:32)"), true);
    m_clock->addItem(tr("12 hours AM/PM (2:05:32 PM)"), false);
    m_clock->setCurrentIndex(s.value(QStringLiteral("general/clock_24h"), true).toBool() ? 0 : 1);
    m_showDate = new QCheckBox(tr("Show the date under the clock"), w);
    m_showDate->setChecked(s.value(QStringLiteral("general/show_date"), true).toBool());
    m_dropMode = new QComboBox(w);
    m_dropMode->addItem(tr("Import into the library (\"Avulsas\")"), QStringLiteral("import"));
    m_dropMode->addItem(tr("Play without adding to the library"), QStringLiteral("transient"));
    m_dropMode->addItem(tr("Ask on every drop"), QStringLiteral("ask"));
    m_dropMode->setCurrentIndex(std::max(0, m_dropMode->findData(s.value(QStringLiteral("drops/import_mode"), QStringLiteral("import")))));
    m_autoResume = new QCheckBox(tr("After a crash, resume the interrupted tracks automatically"), w);
    m_autoResume->setChecked(s.value(QStringLiteral("recovery/auto_resume"), false).toBool());
    m_playlistsDir = new QLineEdit(m_station.playlistsDir(), w);
    auto *browse = new QPushButton(tr("…"), w);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Playlists folder"), m_playlistsDir->text());
        if (!d.isEmpty())
            m_playlistsDir->setText(d);
    });
    auto *pl = new QHBoxLayout;
    pl->addWidget(m_playlistsDir, 1);
    pl->addWidget(browse);
    f->addRow(tr("Clock format"), m_clock);
    f->addRow(QString(), m_showDate);
    f->addRow(tr("Files dropped from outside the library"), m_dropMode);
    f->addRow(QString(), m_autoResume);
    f->addRow(tr("Playlists folder"), pl);
    return w;
}

QWidget *SettingsDialog::audioTab()
{
    QSettings &s = m_station.settings();
    auto *w = new QWidget(this);
    auto *f = new QFormLayout(w);
    m_mainDevice = new QComboBox(w);
    m_mainDevice->addItem(tr("First available card"), QString());
    m_monitorDevice = new QComboBox(w);
    m_monitorDevice->addItem(tr("Main card"), QStringLiteral("main"));
    for (const auto &d : m_station.devices()) {
        m_mainDevice->addItem(d.name, d.id);
        m_monitorDevice->addItem(d.name, d.id);
    }
    // A placa escolhida que está desligada continua na lista: abrir as Configurações e
    // clicar em OK não pode trocá-la por outra.
    const auto choose = [](QComboBox *c, const QString &id) {
        if (!id.isEmpty() && c->findData(id) < 0)
            c->addItem(InputSelector::tr("%1 (unplugged)").arg(id), id);
        c->setCurrentIndex(std::max(0, c->findData(id)));
    };
    choose(m_mainDevice, m_station.mainDevice());
    choose(m_monitorDevice, m_station.monitorDevice());
    m_mainUse = new QComboBox(w);
    m_mainUse->addItem(tr("Studio speakers / return (air processing only on the stream)"), QStringLiteral("studio"));
    m_mainUse->addItem(tr("FM transmitter feed (main card also processed)"), QStringLiteral("transmitter"));
    m_mainUse->setCurrentIndex(std::max(0, m_mainUse->findData(s.value(QStringLiteral("audio/main_card_use"), QStringLiteral("studio")))));
    m_confirmOnAir = new QCheckBox(tr("Ask before putting a playing source on the air"), w);
    m_confirmOnAir->setChecked(s.value(QStringLiteral("audio/confirm_on_air"), true).toBool());
    m_crossfade = new QSpinBox(w);
    m_crossfade->setRange(0, 15000);
    m_crossfade->setSingleStep(250);
    m_crossfade->setSuffix(QStringLiteral(" ms"));
    m_crossfade->setValue(m_station.crossfadeMs());
    auto curves = [w](QComboBox *c, int def) {
        c->addItem(tr("Linear"), int(FadeCurve::Linear));
        c->addItem(tr("Logarithmic"), int(FadeCurve::Log));
        c->addItem(tr("S-curve"), int(FadeCurve::SCurve));
        c->setCurrentIndex(std::max(0, c->findData(def)));
        (void)w;
    };
    m_fadeOut = new QComboBox(w);
    m_fadeIn = new QComboBox(w);
    curves(m_fadeOut, s.value(QStringLiteral("mixer/fade_out_curve"), int(FadeCurve::Log)).toInt());
    curves(m_fadeIn, s.value(QStringLiteral("mixer/fade_in_curve"), int(FadeCurve::Linear)).toInt());
    f->addRow(tr("Main card"), m_mainDevice);
    f->addRow(tr("Default monitoring card"), m_monitorDevice);
    f->addRow(tr("The main card feeds"), m_mainUse);
    f->addRow(QString(), m_confirmOnAir);
    f->addRow(tr("Crossfade between tracks"), m_crossfade);
    f->addRow(tr("Fade-out curve"), m_fadeOut);
    f->addRow(tr("Fade-in curve"), m_fadeIn);
    return w;
}


QWidget *SettingsDialog::autoDjTab()
{
    Library &lib = m_station.library();
    auto *w = new QWidget(this);
    auto *v = new QVBoxLayout(w);
    auto *f = new QFormLayout;
    m_autoPlayer = new QComboBox(w);
    m_autoPlayer->addItem(tr("Player 1"), 0);
    m_autoPlayer->addItem(tr("Player 2"), 1);
    m_autoPlayer->setCurrentIndex(m_station.autoDjPlayer());
    m_minQueue = new QSpinBox(w);
    m_minQueue->setRange(1, 20);
    m_minQueue->setValue(lib.setting(QStringLiteral("autodj.min_queue"), 3).toInt());
    m_emergency = new QComboBox(w);
    m_emergency->addItem(tr("(none)"), qlonglong(-1));
    for (const auto &c : lib.categories())
        m_emergency->addItem(c.name, qlonglong(c.id));
    m_emergency->setCurrentIndex(std::max(0, m_emergency->findData(lib.setting(QStringLiteral("autodj.emergency_category"), -1).toLongLong())));
    const SeparationRules &r = m_station.rotation().globalRules();
    m_ruleTitle = new QSpinBox(w);
    m_ruleArtist = new QSpinBox(w);
    m_ruleAlbum = new QSpinBox(w);
    for (QSpinBox *sb : {m_ruleTitle, m_ruleArtist, m_ruleAlbum}) {
        sb->setRange(0, 24 * 60);
        sb->setSuffix(tr(" min"));
    }
    m_ruleTitle->setValue(r.titleMinutes);
    m_ruleArtist->setValue(r.artistMinutes);
    m_ruleAlbum->setValue(r.albumMinutes);
    f->addRow(tr("Auto DJ feeds"), m_autoPlayer);
    f->addRow(tr("Keep at least"), m_minQueue);
    f->addRow(tr("Emergency category (Auto DJ on, nothing to play)"), m_emergency);
    f->addRow(tr("Same title every"), m_ruleTitle);
    f->addRow(tr("Same artist every"), m_ruleArtist);
    f->addRow(tr("Same album every"), m_ruleAlbum);
    v->addLayout(f);
    // O clockwheel padrão vale nas horas sem nada na grade semanal; os slots
    // são editados no painel Clockwheels.
    auto *cf = new QFormLayout;
    m_defaultClock = new QComboBox(w);
    m_defaultClock->addItem(tr("(none)"), qlonglong(-1));
    for (const Clockwheel &c : m_station.clockwheels().all())
        m_defaultClock->addItem(c.name, qlonglong(c.id));
    const int64_t def = lib.setting(QStringLiteral("autodj.default_clockwheel"), -1).toLongLong();
    m_defaultClock->setCurrentIndex(std::max(0, m_defaultClock->findData(qlonglong(def))));
    cf->addRow(tr("Default clockwheel (hours without one in the weekly grid)"), m_defaultClock);
    v->addLayout(cf);
    v->addWidget(new QLabel(tr("Clockwheel slots and the weekly grid are edited in the Clockwheels panel."), w));
    v->addStretch(1);
    return w;
}

QWidget *SettingsDialog::streamTab()
{
    QSettings &s = m_station.settings();
    auto *w = new QWidget(this);
    auto *f = new QFormLayout(w);
    m_standby = new QSpinBox(w);
    m_standby->setRange(-1, 24 * 3600);
    m_standby->setSpecialValueText(tr("always connected"));
    m_standby->setSuffix(tr(" s"));
    m_standby->setValue(s.value(QStringLiteral("stream/standby_seconds"), 300).toInt());
    m_silence = new QSpinBox(w);
    m_silence->setRange(2, 600);
    m_silence->setSuffix(tr(" s"));
    m_silence->setValue(s.value(QStringLiteral("stream/silence_alert_seconds"), 10).toInt());
    m_beep = new QCheckBox(tr("Beep on the monitoring card on ERROR or SILENCE ON AIR"), w);
    m_beep->setChecked(s.value(QStringLiteral("stream/beep_on_alert"), false).toBool());
    m_metaFormat = new QLineEdit(s.value(QStringLiteral("stream/metadata_format"), QStringLiteral("%artist% - %title%")).toString(), w);
    m_stationText = new QLineEdit(s.value(QStringLiteral("stream/station_text"), QStringLiteral("BrStream")).toString(), w);
    m_recDir = new QLineEdit(s.value(QStringLiteral("recording/dir"), QDir::homePath() + QStringLiteral("/Gravações")).toString(), w);
    m_recSplit = new QCheckBox(tr("Start a new file every hour"), w);
    m_recSplit->setChecked(s.value(QStringLiteral("recording/split_hourly"), false).toBool());
    f->addRow(tr("Keep streaming silence with both players stopped for"), m_standby);
    f->addRow(tr("Silence-on-air alert after"), m_silence);
    f->addRow(QString(), m_beep);
    f->addRow(tr("Title sent to the server"), m_metaFormat);
    f->addRow(tr("Text for jingles and commercials"), m_stationText);
    f->addRow(tr("Recordings folder"), m_recDir);
    f->addRow(QString(), m_recSplit);
    return w;
}

void SettingsDialog::apply()
{
    QSettings &s = m_station.settings();
    Library &lib = m_station.library();
    s.setValue(QStringLiteral("general/clock_24h"), m_clock->currentData().toBool());
    s.setValue(QStringLiteral("general/show_date"), m_showDate->isChecked());
    s.setValue(QStringLiteral("drops/import_mode"), m_dropMode->currentData());
    s.setValue(QStringLiteral("recovery/auto_resume"), m_autoResume->isChecked());
    s.setValue(QStringLiteral("playlists/dir"), m_playlistsDir->text());
    m_station.setMainDevice(m_mainDevice->currentData().toString());
    m_station.setMonitorDevice(m_monitorDevice->currentData().toString());
    s.setValue(QStringLiteral("audio/main_card_use"), m_mainUse->currentData());
    m_station.setDspParams(m_station.dspParams()); // transmissor FM: o DSP do ar vale na principal também
    s.setValue(QStringLiteral("audio/confirm_on_air"), m_confirmOnAir->isChecked());
    s.setValue(QStringLiteral("mixer/fade_out_curve"), m_fadeOut->currentData());
    s.setValue(QStringLiteral("mixer/fade_in_curve"), m_fadeIn->currentData());
    m_station.setCrossfade(m_crossfade->value(), FadeCurve(m_fadeOut->currentData().toInt()),
                           FadeCurve(m_fadeIn->currentData().toInt()));
    m_station.setAutoDjPlayer(m_autoPlayer->currentData().toInt());
    lib.setSetting(QStringLiteral("autodj.min_queue"), m_minQueue->value());
    m_station.autoDj().setMinQueue(m_minQueue->value());
    lib.setSetting(QStringLiteral("autodj.emergency_category"), m_emergency->currentData());
    m_station.autoDj().setEmergencyCategory(m_emergency->currentData().toLongLong());
    SeparationRules r;
    r.titleMinutes = m_ruleTitle->value();
    r.artistMinutes = m_ruleArtist->value();
    r.albumMinutes = m_ruleAlbum->value();
    m_station.rotation().setGlobalRules(r);
    lib.setSetting(QStringLiteral("rules.title_minutes"), r.titleMinutes);
    lib.setSetting(QStringLiteral("rules.artist_minutes"), r.artistMinutes);
    lib.setSetting(QStringLiteral("rules.album_minutes"), r.albumMinutes);
    lib.setSetting(QStringLiteral("autodj.default_clockwheel"), m_defaultClock->currentData().toLongLong());
    s.setValue(QStringLiteral("stream/standby_seconds"), m_standby->value());
    m_station.setStandbyTolerance(m_standby->value());
    s.setValue(QStringLiteral("stream/silence_alert_seconds"), m_silence->value());
    s.setValue(QStringLiteral("stream/beep_on_alert"), m_beep->isChecked());
    s.setValue(QStringLiteral("stream/metadata_format"), m_metaFormat->text());
    s.setValue(QStringLiteral("stream/station_text"), m_stationText->text());
    s.setValue(QStringLiteral("recording/dir"), m_recDir->text());
    s.setValue(QStringLiteral("recording/split_hourly"), m_recSplit->isChecked());
}

} // namespace brs
