// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — Ferramentas → Configurações.
#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QSpinBox;
class QTableWidget;

namespace brs {

class Station;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(Station &station, QWidget *parent = nullptr);
    void apply();

private:
    QWidget *generalTab();
    QWidget *audioTab();
    QWidget *autoDjTab();
    QWidget *streamTab();

    Station &m_station;
    // Geral
    QComboBox *m_clock;
    QCheckBox *m_showDate;
    QComboBox *m_dropMode;
    QCheckBox *m_autoResume;
    QLineEdit *m_playlistsDir;
    // Áudio
    QComboBox *m_mainDevice;
    QComboBox *m_monitorDevice;
    QComboBox *m_mainUse;
    QCheckBox *m_confirmOnAir;
    QSpinBox *m_crossfade;
    QComboBox *m_fadeOut;
    QComboBox *m_fadeIn;
    // Auto DJ
    QComboBox *m_autoPlayer;
    QSpinBox *m_minQueue;
    QComboBox *m_emergency;
    QSpinBox *m_ruleTitle;
    QSpinBox *m_ruleArtist;
    QSpinBox *m_ruleAlbum;
    QComboBox *m_defaultClock;
    // Transmissão e gravação
    QSpinBox *m_standby;
    QSpinBox *m_silence;
    QCheckBox *m_beep;
    QLineEdit *m_metaFormat;
    QLineEdit *m_stationText;
    QLineEdit *m_recDir;
    QCheckBox *m_recSplit;
};

} // namespace brs
