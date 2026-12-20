// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/PlayerPanel.h"

#include "ui/DuotoneIcon.h"
#include "ui/ElidedLabel.h"
#include "ui/FlowLayout.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

#include "app/Station.h"
#include "automation/Schedule.h"
#include "library/Playlist.h"
#include "library/WaveformCache.h"
#include "ui/MimeTypes.h"
#include "ui/OutputSelector.h"
#include "ui/QueueModel.h"
#include "ui/QueueView.h"
#include "ui/VuMeter.h"
#include "ui/WaveformView.h"

namespace brs {

float faderToGain(int v)
{
    if (v <= 0)
        return 0.0f;
    const float db = -60.0f + 66.0f * float(v) / 1000.0f;
    return std::pow(10.0f, db / 20.0f);
}

int gainToFader(double g)
{
    if (g <= 0.0)
        return 0;
    const double db = 20.0 * std::log10(g);
    return std::clamp(int(std::lround((db + 60.0) / 66.0 * 1000.0)), 0, 1000);
}

QString gainLabel(double g)
{
    if (g <= 0.0)
        return QStringLiteral("-∞");
    double db = std::round(20.0 * std::log10(g) * 10.0) / 10.0;
    if (db == 0.0)
        db = 0.0; // sem "-0.0"
    return QStringLiteral("%1 dB").arg(db, 0, 'f', 1);
}

PlayerPanel::PlayerPanel(Station &station, int player, QWidget *parent)
    : QWidget(parent), m_station(station), m_player(player)
{
    setAcceptDrops(true);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(4);

    // Faixa de saída (NO AR / SÓ ESTÚDIO / MONITOR) com o dropdown ao lado.
    m_output = new OutputSelector(station, playerSource(player), true, this);
    root->addWidget(m_output);

    // Tudo o que vem antes da fila é compacto: a altura sobra para a fila.
    auto *top = new QHBoxLayout;
    auto *info = new QVBoxLayout;
    info->setSpacing(2);
    m_title = new ElidedLabel(this);
    QFont tf = m_title->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.25);
    tf.setBold(true);
    m_title->setFont(tf);
    info->addWidget(m_title);
    // Artista à esquerda, próxima faixa à direita.
    auto *sub = new QHBoxLayout;
    m_artist = new ElidedLabel(this);
    m_next = new ElidedLabel(this);
    m_next->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_next->setForegroundRole(QPalette::PlaceholderText);
    sub->addWidget(m_artist, 1);
    sub->addWidget(m_next, 1);
    info->addLayout(sub);
    m_wave = new WaveformView(this);
    m_wave->setMinimumHeight(44);
    m_wave->setMaximumHeight(56);
    m_wave->setSeekable(true);
    m_wave->setToolTip(tr("Click or drag to jump to another point of the track"));
    info->addWidget(m_wave);

    // Decorrido | ▶ ❚❚ ■ ⏭ | intro | 🔁 🎧 | restante, como num player comum.
    m_elapsed = new QLabel(this);
    m_intro = new QLabel(this);
    m_remaining = new QLabel(this);
    QFont mono(QStringLiteral("monospace"));
    mono.setPointSizeF(tf.pointSizeF());
    mono.setBold(true);
    for (QLabel *l : {m_elapsed, m_remaining, m_intro})
        l->setFont(mono);
    const int timeWidth = QFontMetrics(mono).horizontalAdvance(QStringLiteral("-88:88:88"));
    m_elapsed->setMinimumWidth(timeWidth);
    m_remaining->setMinimumWidth(timeWidth);
    m_elapsed->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_remaining->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_intro->setAlignment(Qt::AlignCenter);
    m_intro->setStyleSheet(QStringLiteral("color:#e6a700;"));
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(2);
    // Botões de ícone com os símbolos universais; o texto fica na dica.
    auto iconButton = [this](Glyph g, const QColor &c) {
        auto *b = new QToolButton(this);
        b->setIcon(duotoneIcon(g, c));
        b->setIconSize(QSize(32, 32));
        b->setAutoRaise(true);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    m_play = iconButton(Glyph::Play, glyphcolor::play);
    m_pause = iconButton(Glyph::Pause, glyphcolor::pause);
    m_stop = iconButton(Glyph::Stop, glyphcolor::stop);
    m_nextBtn = iconButton(Glyph::Next, glyphcolor::next);
    m_loop = iconButton(Glyph::LoopOff, glyphcolor::loop);
    m_listen = iconButton(Glyph::Headphones, glyphcolor::listen);
    buttons->addWidget(m_elapsed);
    for (QToolButton *b : {m_play, m_pause, m_stop, m_nextBtn})
        buttons->addWidget(b);
    buttons->addWidget(m_intro, 1);
    buttons->addWidget(m_loop);
    buttons->addWidget(m_listen);
    buttons->addWidget(m_remaining);
    info->addLayout(buttons);
    top->addLayout(info, 1);

    auto *meter = new QVBoxLayout;
    m_vu = new VuMeter(Qt::Vertical, this);
    m_vu->setFixedWidth(22);
    // VU e fader acompanham a altura dos controles ao lado; não a ditam.
    m_vu->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
    m_vu->setMinimumHeight(60);
    m_xfLabel = new QLabel(this);
    m_duckLabel = new QLabel(this);
    m_duckLabel->setStyleSheet(QStringLiteral("color:#ff9800;font-weight:bold;"));
    m_xfLabel->setStyleSheet(QStringLiteral("color:#64b5f6;"));
    meter->addWidget(m_vu, 1, Qt::AlignHCenter);
    meter->addWidget(m_xfLabel);
    meter->addWidget(m_duckLabel);
    top->addLayout(meter);
    auto *faderBox = new QVBoxLayout;
    m_fader = new QSlider(Qt::Vertical, this);
    m_fader->setRange(0, 1000);
    m_fader->setValue(gainToFader(station.fader(playerSource(player))));
    m_fader->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Ignored);
    m_fader->setMinimumHeight(60);
    m_faderLabel = new QLabel(this);
    m_faderLabel->setAlignment(Qt::AlignCenter);
    faderBox->addWidget(m_fader, 1, Qt::AlignHCenter);
    faderBox->addWidget(m_faderLabel);
    top->addLayout(faderBox);
    root->addLayout(top);

    // Opções da fila numa linha; em painel estreito (ou idioma de texto
    // longo) a segunda parte desce para a linha de baixo.
    m_openPl = new QToolButton(this);
    m_savePl = new QToolButton(this);
    m_openPl->setIcon(duotoneIcon(Glyph::FolderOpen, glyphcolor::file));
    m_savePl->setIcon(duotoneIcon(Glyph::Save, glyphcolor::file));
    for (QToolButton *b : {m_openPl, m_savePl}) {
        b->setIconSize(QSize(22, 22));
        b->setAutoRaise(true);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
    }
    m_endLabel = new QLabel(this);
    m_endAction = new QComboBox(this);
    // Largura do item escolhido (não do mais longo): cabe na linha das opções.
    m_endAction->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    connect(m_endAction, &QComboBox::currentIndexChanged, this, &PlayerPanel::fitEndCombo);
    m_stopOther = new QCheckBox(this);
    m_stopOtherFade = new QSpinBox(this);
    m_stopOtherFade->setRange(0, 30);
    m_stopOtherFade->setSuffix(QStringLiteral(" s"));
    auto *queueOpts = new QWidget(this);
    auto *ql = new QHBoxLayout(queueOpts);
    ql->setContentsMargins(0, 0, 0, 0);
    ql->setSpacing(4);
    ql->addWidget(m_openPl);
    ql->addWidget(m_savePl);
    ql->addSpacing(8);
    ql->addWidget(m_endLabel);
    ql->addWidget(m_endAction);
    auto *otherOpts = new QWidget(this);
    auto *ol = new QHBoxLayout(otherOpts);
    ol->setContentsMargins(0, 0, 0, 0);
    ol->setSpacing(4);
    ol->addWidget(m_stopOther);
    ol->addWidget(m_stopOtherFade);
    auto *opts = new FlowLayout(nullptr, 16, 2);
    opts->addWidget(queueOpts);
    opts->addWidget(otherOpts);
    opts->setAlignment(otherOpts, Qt::AlignRight);
    root->addLayout(opts);

    m_model = new QueueModel(station, player, this);
    m_queueView = new QueueView(station, m_model, this);
    root->addWidget(m_queueView, 1);
    m_footer = new QLabel(this);
    root->addWidget(m_footer);

    QueueManager &q = station.player(player);
    connect(m_play, &QToolButton::clicked, this, [this, &q] {
        // O Auto DJ só funciona com streaming: o próprio Station avisa.
        q.play();
    });
    connect(m_pause, &QToolButton::clicked, this, [&q] { q.pause(); });
    connect(m_stop, &QToolButton::clicked, this, [&q] { q.stop(); });
    connect(m_nextBtn, &QToolButton::clicked, this, [&q] { q.next(); });
    connect(m_loop, &QToolButton::clicked, this, [this] {
        const LoopMode m = m_station.playerConfig(m_player).loop;
        m_station.setLoopMode(m_player, LoopMode((int(m) + 1) % 3));
        retranslateUi();
    });
    // "Ouvir": enquanto pressionado, também na placa de monitoramento padrão.
    connect(m_listen, &QToolButton::pressed, this, [this] { m_station.setCue(m_player, true); });
    connect(m_listen, &QToolButton::released, this, [this] { m_station.setCue(m_player, false); });
    connect(m_wave, &WaveformView::seekRequested, this, [this](int64_t ms) { m_station.player(m_player).seek(ms); });
    connect(m_openPl, &QToolButton::clicked, this, &PlayerPanel::openPlaylist);
    connect(m_savePl, &QToolButton::clicked, this, &PlayerPanel::savePlaylist);
    connect(m_queueView, &QueueView::savePlaylistRequested, this, &PlayerPanel::savePlaylist);
    connect(m_queueView, &QueueView::editTrackRequested, this, &PlayerPanel::editTrackRequested);
    connect(m_fader, &QSlider::valueChanged, this, [this](int v) {
        m_station.setFader(playerSource(m_player), faderToGain(v));
        m_faderLabel->setText(gainLabel(faderToGain(v)));
    });
    connect(m_endAction, &QComboBox::activated, this, [this](int i) {
        const auto a = QueueEndAction(m_endAction->itemData(i).toInt());
        QString pl;
        if (a == QueueEndAction::LoadPlaylist) {
            pl = QFileDialog::getOpenFileName(this, tr("Playlist to load when the queue ends"), m_station.playlistsDir(),
                                              tr("Playlists (*.m3u *.m3u8 *.pls *.brpl)"));
            if (pl.isEmpty()) {
                syncControls();
                return;
            }
        }
        m_station.setEndAction(m_player, a, pl);
    });
    auto stopOther = [this] { m_station.setStopOtherOnStart(m_player, m_stopOther->isChecked(), m_stopOtherFade->value() * 1000); };
    connect(m_stopOther, &QCheckBox::toggled, this, stopOther);
    connect(m_stopOtherFade, &QSpinBox::valueChanged, this, stopOther);
    connect(&station, &Station::snapshotUpdated, this, &PlayerPanel::updateFromSnapshot);
    connect(&station, &Station::mixerChanged, this, [this] {
        const int v = gainToFader(m_station.fader(playerSource(m_player)));
        if (v != m_fader->value()) {
            const QSignalBlocker b(m_fader);
            m_fader->setValue(v);
            m_faderLabel->setText(gainLabel(m_station.fader(playerSource(m_player))));
        }
    });

    retranslateUi();
    updateFromSnapshot();
}

void PlayerPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void PlayerPanel::syncControls()
{
    const Station::PlayerConfig &c = m_station.playerConfig(m_player);
    const QSignalBlocker b1(m_endAction), b2(m_stopOther), b3(m_stopOtherFade);
    m_endAction->setCurrentIndex(std::max(0, m_endAction->findData(int(c.endAction))));
    m_stopOther->setChecked(c.stopOtherOnStart);
    m_stopOtherFade->setValue(c.stopOtherFadeMs / 1000);
    fitEndCombo();
}

void PlayerPanel::fitEndCombo()
{
    const QFontMetrics fm = m_endAction->fontMetrics();
    const int x = std::max(1, fm.horizontalAdvance(QLatin1Char('x')));
    const int chars = (fm.horizontalAdvance(m_endAction->currentText()) + x - 1) / x + 1;
    m_endAction->setMinimumContentsLength(std::max(6, chars));
}

void PlayerPanel::retranslateUi()
{
    // O texto não aparece (só o ícone), mas vale para a dica, leitores de tela e atalhos.
    auto label = [](QToolButton *b, const QString &text, const QString &tip = {}) {
        b->setText(text);
        b->setToolTip(tip.isEmpty() ? text : text + QStringLiteral("\n") + tip);
        b->setAccessibleName(text);
    };
    label(m_play, tr("Play"));
    label(m_pause, tr("Pause"));
    label(m_stop, tr("Stop"));
    label(m_nextBtn, tr("Next"));
    label(m_listen, tr("Listen"), tr("While held, also plays on the default monitoring card (does not change the output)"));
    switch (m_station.playerConfig(m_player).loop) {
    case LoopMode::Off:
        label(m_loop, tr("Loop: off"));
        m_loop->setIcon(duotoneIcon(Glyph::LoopOff, glyphcolor::loop));
        break;
    case LoopMode::Track:
        label(m_loop, tr("Loop: track"));
        m_loop->setIcon(duotoneIcon(Glyph::LoopOne, glyphcolor::loop));
        break;
    case LoopMode::Queue:
        label(m_loop, tr("Loop: queue"));
        m_loop->setIcon(duotoneIcon(Glyph::Loop, glyphcolor::loop));
        break;
    }
    label(m_openPl, tr("Open playlist…"));
    label(m_savePl, tr("Save queue as playlist…"));
    m_endLabel->setText(tr("When the queue ends:"));
    const QSignalBlocker b(m_endAction);
    m_endAction->clear();
    m_endAction->addItem(tr("Stop"), int(QueueEndAction::Stop));
    m_endAction->addItem(tr("Continue on Player %1").arg(2 - m_player), int(QueueEndAction::ContinueOther));
    m_endAction->addItem(tr("Restart the queue"), int(QueueEndAction::Restart));
    m_endAction->addItem(tr("Load a playlist…"), int(QueueEndAction::LoadPlaylist));
    m_stopOther->setText(tr("When this player starts, fade out Player %1 in").arg(2 - m_player));
    m_faderLabel->setText(gainLabel(faderToGain(m_fader->value())));
    syncControls();
    updateFromSnapshot();
}

void PlayerPanel::addFiles()
{
    QStringList globs;
    for (const QString &e : playlist::audioExtensions() + playlist::playlistExtensions())
        globs << QStringLiteral("*.") + e;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Add files"), QStandardPaths::writableLocation(QStandardPaths::MusicLocation),
        tr("Audio and playlists (%1)").arg(globs.join(QLatin1Char(' '))));
    if (!files.isEmpty())
        m_station.dropOnQueue(m_player, files, -1);
}

void PlayerPanel::addFolder()
{
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Add folder"),
                                                          QStandardPaths::writableLocation(QStandardPaths::MusicLocation));
    if (!dir.isEmpty())
        m_station.dropOnQueue(m_player, {dir}, -1);
}

void PlayerPanel::openPlaylist()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Open playlist"), m_station.playlistsDir(),
                                                      tr("Playlists (*.m3u *.m3u8 *.pls *.brpl)"));
    if (path.isEmpty())
        return;
    bool replace = false;
    if (!m_station.player(m_player).entries().empty()) {
        QMessageBox box(QMessageBox::Question, tr("Open playlist"), tr("Replace the current queue or add to the end?"),
                        QMessageBox::NoButton, this);
        QPushButton *rep = box.addButton(tr("Replace"), QMessageBox::AcceptRole);
        box.addButton(tr("Add to the end"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == box.button(QMessageBox::Cancel))
            return;
        replace = box.clickedButton() == rep;
    }
    QStringList warnings;
    m_station.openPlaylist(m_player, path, replace, &warnings);
    if (!warnings.isEmpty())
        QMessageBox::information(this, tr("Open playlist"), warnings.join(QLatin1Char('\n')));
}

void PlayerPanel::savePlaylist()
{
    QString selected;
    const QString path = QFileDialog::getSaveFileName(this, tr("Save queue as playlist"), m_station.playlistsDir(),
                                                      tr("M3U8 playlist (*.m3u8);;BrStream playlist (*.brpl)"), &selected);
    if (path.isEmpty())
        return;
    QString file = path;
    if (QFileInfo(file).suffix().isEmpty())
        file += selected.contains(QLatin1String("brpl")) ? QStringLiteral(".brpl") : QStringLiteral(".m3u8");
    QString err;
    if (!m_station.savePlaylist(m_player, file, m_queueView->selectedIds(), &err))
        QMessageBox::warning(this, tr("Save playlist"), err);
}

void PlayerPanel::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls() || e->mimeData()->hasFormat(mime::kTracks) || e->mimeData()->hasFormat(mime::kPlaylist))
        e->acceptProposedAction();
}

void PlayerPanel::dropEvent(QDropEvent *e)
{
    // Solto na área do player (não na fila): o primeiro vai ao topo e fica pronto (seção 8).
    const QMimeData *md = e->mimeData();
    if (md->hasFormat(mime::kTracks)) {
        m_station.enqueueTracks(m_player, mime::unpackTracks(md->data(mime::kTracks)), 0);
    } else {
        QStringList paths;
        if (md->hasFormat(mime::kPlaylist))
            paths << QString::fromUtf8(md->data(mime::kPlaylist));
        for (const QUrl &u : md->urls())
            if (u.isLocalFile())
                paths << u.toLocalFile();
        m_station.dropOnPlayer(m_player, paths);
    }
    e->acceptProposedAction();
}

void PlayerPanel::updateFromSnapshot()
{
    const EngineSnapshot &s = m_station.snapshot();
    const int sr = s.sampleRate > 0 ? s.sampleRate : 48000;
    const QueueEntry *cur = m_station.player(m_player).current();
    const DeckSnapshot &d = s.decks[m_player][s.currentDeck[m_player]];
    const bool active = d.state == DeckState::Playing || d.state == DeckState::Paused || d.state == DeckState::Fading;
    if (cur && active) {
        m_title->setFullText(cur->title);
        m_artist->setFullText(cur->artist);
        const int64_t pos = d.positionFrames * 1000 / sr;
        const int64_t len = d.lengthFrames < kUnknownLength ? d.lengthFrames * 1000 / sr : -1;
        m_elapsed->setText(formatDuration(pos));
        m_remaining->setText(len >= 0 ? QStringLiteral("-") + formatDuration(std::max<int64_t>(0, len - pos)) : QString());
        const int64_t intro = d.introFrames * 1000 / sr - pos;
        m_intro->setText(intro > 0 ? tr("Intro %1").arg(formatDuration(intro)) : QString());
        if (m_waveFor != cur->path + QString::number(cur->cueInMs)) {
            m_waveFor = cur->path + QString::number(cur->cueInMs);
            m_wave->setPeaks(waveform::load(m_station.paths().cacheDir, cur->path));
            m_wave->setDurationMs(cur->durationMs > 0 ? cur->durationMs : len + cur->cueInMs);
            m_wave->setMarker(WaveformView::CueIn, cur->cueInMs);
            m_wave->setMarker(WaveformView::Intro, cur->introMs > cur->cueInMs ? cur->introMs : -1);
            m_wave->setMarker(WaveformView::CueOut, cur->cueOutMs);
        }
        m_wave->setPositionMs(cur->cueInMs + pos);
    } else {
        m_title->setFullText(tr("(stopped)"));
        m_artist->setFullText(QString());
        m_elapsed->setText(formatDuration(0));
        m_remaining->clear();
        m_intro->clear();
        m_wave->setPositionMs(-1);
    }
    // Próxima faixa.
    QString next;
    for (const auto &e : m_station.player(m_player).entries())
        if (!e.isSeparator()) {
            next = e.displayName();
            break;
        }
    m_next->setFullText(next.isEmpty() ? QString() : tr("Next: %1").arg(next));

    const MeterValues &m = s.sources[m_player];
    m_vu->setLevels(m.peak[0], m.peak[1], m.rms[0], m.rms[1]);
    // Ganho efetivo do crossfader e redução do ducking ao lado do VU (o fader não se move).
    const float xf = s.crossfaderGain[m_player];
    m_xfLabel->setText(xf < 0.999f ? QStringLiteral("XF %1").arg(gainLabel(xf)) : QString());
    const float duck = s.duckGain[m_player];
    m_duckLabel->setText(duck < 0.999f ? gainLabel(duck) : QString());

    int64_t total = 0;
    const auto &entries = m_station.player(m_player).entries();
    for (const auto &e : entries)
        if (e.playMs() > 0)
            total += e.playMs();
    const int64_t now = QDateTime::currentMSecsSinceEpoch();
    const int64_t rem = m_station.remainingMs(m_player);
    const int64_t end = predictedEnd(entries, now + std::max<int64_t>(0, rem), m_station.crossfadeMs());
    const bool h24 = m_station.settings().value(QStringLiteral("general/clock_24h"), true).toBool();
    const QString endText = end > 0 ? QLocale().toString(QDateTime::fromMSecsSinceEpoch(end).time(),
                                                         h24 ? QStringLiteral("HH:mm:ss") : QStringLiteral("h:mm:ss AP"))
                                    : QStringLiteral("--:--:--");
    m_footer->setText(tr("%n track(s), %1 — ends at %2", "", m_station.player(m_player).pendingTracks())
                          .arg(formatDuration(total), endText));
}

} // namespace brs
