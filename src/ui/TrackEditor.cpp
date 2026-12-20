// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/TrackEditor.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QThreadPool>
#include <QTimeEdit>
#include <QVBoxLayout>

#include "app/Station.h"
#include "library/WaveformCache.h"
#include "ui/WaveformView.h"

namespace brs {

namespace {
QTime msToTime(int64_t ms) { return QTime(0, 0).addMSecs(int(std::max<int64_t>(0, ms))); }
int64_t timeToMs(const QTime &t) { return QTime(0, 0).msecsTo(t); }
} // namespace

TrackEditor::TrackEditor(Station &station, int64_t trackId, const QString &path, QWidget *parent)
    : QDialog(parent), m_station(station)
{
    setWindowTitle(tr("Track editor"));
    Library &lib = station.library();
    std::optional<TrackRecord> t = trackId >= 0 ? lib.trackById(trackId) : lib.trackByPath(path);
    if (!t) {
        TrackRecord rec = trackFromInfo(path, station.media().quickTags(path));
        lib.addOrUpdateTrack(rec);
        if (auto c = lib.categoryByName(QStringLiteral("Avulsas")))
            lib.addToCategory(rec.id, c->id);
        t = lib.trackById(rec.id);
    }
    if (t)
        m_track = *t;

    auto *root = new QVBoxLayout(this);
    auto *name = new QLabel(QFileInfo(m_track.path).fileName(), this);
    name->setStyleSheet(QStringLiteral("font-weight:bold;"));
    root->addWidget(name);
    m_wave = new WaveformView(this);
    m_wave->setEditable(true);
    m_wave->setMinimumHeight(120);
    root->addWidget(m_wave);

    // Pontos: cue_in, intro, fade_out, cue_out — com "ouvir a partir daqui".
    auto *grid = new QGridLayout;
    const QString names[4] = {tr("Cue in"), tr("Intro end"), tr("Fade out"), tr("Cue out")};
    for (int m = 0; m < 4; ++m) {
        m_spins[size_t(m)] = new QTimeEdit(this);
        m_spins[size_t(m)]->setDisplayFormat(QStringLiteral("mm:ss.zzz"));
        auto *listen = new QPushButton(tr("▶ Listen"), this);
        grid->addWidget(new QLabel(names[m], this), m, 0);
        grid->addWidget(m_spins[size_t(m)], m, 1);
        grid->addWidget(listen, m, 2);
        connect(listen, &QPushButton::clicked, this, [this, m] {
            m_station.preview(m_track.path, std::max<int64_t>(0, timeToMs(m_spins[size_t(m)]->time())));
        });
        connect(m_spins[size_t(m)], &QTimeEdit::timeChanged, this,
                [this, m](const QTime &tm) { m_wave->setMarker(WaveformView::Marker(m), timeToMs(tm)); });
    }
    auto *stop = new QPushButton(tr("■ Stop"), this);
    grid->addWidget(stop, 4, 2);
    connect(stop, &QPushButton::clicked, &m_station, &Station::stopPreview);
    root->addLayout(grid);
    connect(m_wave, &WaveformView::markerMoved, this, [this](int m, int64_t ms) { setMarkerMs(m, ms); });
    connect(m_wave, &WaveformView::clicked, this, [this](int64_t ms) { m_station.preview(m_track.path, ms); });

    auto *tags = new QFormLayout;
    m_title = new QLineEdit(m_track.title, this);
    m_artist = new QLineEdit(m_track.artist, this);
    m_album = new QLineEdit(m_track.album, this);
    m_year = new QSpinBox(this);
    m_year->setRange(0, 3000);
    m_year->setValue(m_track.year);
    m_genre = new QLineEdit(m_track.genre, this);
    m_noFade = new QCheckBox(tr("No crossfade (hard cut)"), this);
    m_noFade->setChecked(m_track.noFade);
    m_weight = new QDoubleSpinBox(this);
    m_weight->setRange(0.0, 10.0);
    m_weight->setSingleStep(0.1);
    m_weight->setValue(m_track.weight);
    tags->addRow(tr("Title"), m_title);
    tags->addRow(tr("Artist"), m_artist);
    tags->addRow(tr("Album"), m_album);
    tags->addRow(tr("Year"), m_year);
    tags->addRow(tr("Genre"), m_genre);
    tags->addRow(tr("Rotation weight"), m_weight);
    tags->addRow(QString(), m_noFade);
    m_categories = new QListWidget(this);
    const auto mine = lib.categoriesOf(m_track.id);
    for (const auto &c : lib.categories()) {
        auto *it = new QListWidgetItem(c.name, m_categories);
        it->setData(Qt::UserRole, qlonglong(c.id));
        it->setCheckState(std::find(mine.begin(), mine.end(), c.id) != mine.end() ? Qt::Checked : Qt::Unchecked);
    }
    auto *bottom = new QHBoxLayout;
    bottom->addLayout(tags, 1);
    auto *catBox = new QVBoxLayout;
    catBox->addWidget(new QLabel(tr("Categories"), this));
    catBox->addWidget(m_categories);
    bottom->addLayout(catBox);
    root->addLayout(bottom);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, [this] {
        if (save())
            accept();
    });
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(bb);

    m_wave->setDurationMs(std::max<int64_t>(1, m_track.durationMs));
    syncSpins();
    loadWaveform();
    resize(760, 560);
}

TrackEditor::~TrackEditor() { m_station.stopPreview(); }

void TrackEditor::syncSpins()
{
    const int64_t dur = std::max<int64_t>(0, m_track.durationMs);
    const int64_t pts[4] = {m_track.cueInMs, m_track.introMs, m_track.fadeOutMs >= 0 ? m_track.fadeOutMs : -1,
                            m_track.cueOutMs >= 0 ? m_track.cueOutMs : dur};
    for (int m = 0; m < 4; ++m) {
        m_spins[size_t(m)]->setMaximumTime(msToTime(std::max<int64_t>(dur, 1)));
        m_spins[size_t(m)]->setTime(msToTime(pts[m]));
        m_wave->setMarker(WaveformView::Marker(m), pts[m]);
    }
}

void TrackEditor::setMarkerMs(int marker, int64_t ms)
{
    if (marker < 0 || marker > 3)
        return;
    m_spins[size_t(marker)]->setTime(msToTime(ms));
    m_wave->setMarker(WaveformView::Marker(marker), ms);
}

void TrackEditor::loadWaveform()
{
    const QByteArray peaks = waveform::load(m_station.paths().cacheDir, m_track.path);
    if (!peaks.isEmpty()) {
        m_wave->setPeaks(peaks);
        return;
    }
    // Ainda sem forma de onda: analisa em segundo plano.
    QPointer<TrackEditor> self(this);
    const QString path = m_track.path, cache = m_station.paths().cacheDir;
    MediaProvider *media = &m_station.media();
    QThreadPool::globalInstance()->start([self, path, cache, media] {
        const TrackInfo info = media->analyze(path);
        if (info.waveform.empty())
            return;
        waveform::save(cache, path, info.waveform);
        QMetaObject::invokeMethod(qApp, [self, cache, path] {
            if (self)
                self->m_wave->setPeaks(waveform::load(cache, path));
        });
    });
}

bool TrackEditor::save()
{
    Library &lib = m_station.library();
    const int64_t in = timeToMs(m_spins[0]->time());
    const int64_t intro = timeToMs(m_spins[1]->time());
    const int64_t fade = m_wave->marker(WaveformView::FadeOut) >= 0 ? timeToMs(m_spins[2]->time()) : -1;
    const int64_t out = timeToMs(m_spins[3]->time());
    if (!lib.setCuePoints(m_track.id, in, intro > in ? intro : 0, fade > in ? fade : -1, out > in ? out : -1))
        return false;
    m_track.title = m_title->text();
    m_track.artist = m_artist->text();
    m_track.album = m_album->text();
    m_track.year = m_year->value();
    m_track.genre = m_genre->text();
    m_track.noFade = m_noFade->isChecked();
    m_track.weight = m_weight->value();
    lib.setTrackFields(m_track);
    for (int i = 0; i < m_categories->count(); ++i) {
        const int64_t cat = m_categories->item(i)->data(Qt::UserRole).toLongLong();
        if (m_categories->item(i)->checkState() == Qt::Checked)
            lib.addToCategory(m_track.id, cat);
        else
            lib.removeFromCategory(m_track.id, cat);
    }
    Q_EMIT m_station.libraryChanged();
    return true;
}

} // namespace brs
