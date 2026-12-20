// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — editor de faixa (seção 13.3): forma de onda com marcadores
// arrastáveis de cue_in, intro, fade_out e cue_out, ouvir a partir de cada
// marcador (na placa de monitoramento padrão), tags e categorias.
#pragma once

#include <QDialog>

#include <array>
#include <cstdint>

#include "library/Library.h"

class QCheckBox;
class QDoubleSpinBox;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QTimeEdit;

namespace brs {

class Station;
class WaveformView;

class TrackEditor : public QDialog {
    Q_OBJECT
public:
    // trackId < 0: o arquivo entra na biblioteca (categoria "Avulsas") para ser editado.
    TrackEditor(Station &station, int64_t trackId, const QString &path, QWidget *parent = nullptr);
    ~TrackEditor() override;

    int64_t trackId() const { return m_track.id; }
    WaveformView *waveform() const { return m_wave; }
    void setMarkerMs(int marker, int64_t ms);
    bool save();

private:
    void loadWaveform();
    void syncSpins();

    Station &m_station;
    TrackRecord m_track;
    WaveformView *m_wave;
    std::array<QTimeEdit *, 4> m_spins{};
    QLineEdit *m_title;
    QLineEdit *m_artist;
    QLineEdit *m_album;
    QSpinBox *m_year;
    QLineEdit *m_genre;
    QCheckBox *m_noFade;
    QDoubleSpinBox *m_weight;
    QListWidget *m_categories;
};

} // namespace brs
