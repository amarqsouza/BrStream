// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/HeaderBar.h"

#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

namespace brs {

HeaderBar::HeaderBar(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(6, 4, 6, 4);
    m_status = new QLabel(this);
    QFont big = m_status->font();
    big.setPixelSize(28);
    big.setBold(true);
    m_status->setFont(big);
    m_status->setAlignment(Qt::AlignCenter);
    // A largura mínima acompanha o texto de status mais longo do idioma (updateWidths).
    m_status->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_status->installEventFilter(this);
    m_status->setCursor(Qt::PointingHandCursor);
    root->addWidget(m_status);
    // Indicadores lado a lado e a data ao lado do relógio: cabeçalho baixo,
    // a altura sobra para as filas.
    auto *ind = new QHBoxLayout;
    ind->setSpacing(4);
    m_mic = new QLabel(QStringLiteral("MIC"), this);
    m_rec = new QLabel(QStringLiteral("REC"), this);
    m_auto = new QLabel(QStringLiteral("AUTO"), this);
    for (QLabel *l : {m_mic, m_rec, m_auto}) {
        QFont f = l->font();
        f.setBold(true);
        l->setFont(f);
        l->setAlignment(Qt::AlignCenter);
        ind->addWidget(l);
    }
    m_mic->setStyleSheet(QStringLiteral("background:#c62828;color:white;border-radius:3px;padding:0 4px;"));
    m_rec->setStyleSheet(QStringLiteral("background:#6a1b9a;color:white;border-radius:3px;padding:0 4px;"));
    m_auto->setStyleSheet(QStringLiteral("background:#2e7d32;color:white;border-radius:3px;padding:0 4px;"));
    root->addLayout(ind);
    root->addSpacing(18);
    auto *clockRow = new QHBoxLayout;
    clockRow->setSpacing(8);
    m_clock = new QLabel(this);
    m_clock->setFont(big);
    m_unsynced = new QLabel(QStringLiteral("⚠"), this);
    m_unsynced->setStyleSheet(QStringLiteral("color:#ff9800;font-size:18px;"));
    m_unsynced->hide();
    m_date = new QLabel(this);
    clockRow->addWidget(m_clock);
    clockRow->addWidget(m_unsynced);
    clockRow->addWidget(m_date, 0, Qt::AlignVCenter);
    root->addLayout(clockRow);
    root->addStretch(1);

    // Relógio alinhado à virada do segundo, independente do motor (seção 13.1.1).
    m_clockTimer = new QTimer(this);
    m_clockTimer->setSingleShot(true);
    m_clockTimer->setTimerType(Qt::PreciseTimer);
    connect(m_clockTimer, &QTimer::timeout, this, [this] {
        updateClock();
        m_clockTimer->start(1000 - QTime::currentTime().msec() + 2);
    });
    m_clockTimer->start(0);
    auto *statusTimer = new QTimer(this);
    statusTimer->setInterval(500);
    connect(statusTimer, &QTimer::timeout, this, &HeaderBar::updateStatus);
    statusTimer->start();
    m_syncTimer = new QTimer(this);
    m_syncTimer->setInterval(60000);
    connect(m_syncTimer, &QTimer::timeout, this, &HeaderBar::checkClockSync);
    m_syncTimer->start();
    QTimer::singleShot(1500, this, &HeaderBar::checkClockSync);
    updateWidths();
    updateStatus();
    updateClock();
}

HeaderBar::~HeaderBar()
{
    // Um timedatectl ainda rodando terminaria durante a destruição dos filhos e
    // chamaria o slot num cabeçalho já meio destruído: desliga e encerra antes.
    for (QProcess *p : findChildren<QProcess *>()) {
        p->disconnect(this);
        p->kill();
        p->waitForFinished(500);
    }
}

void HeaderBar::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange) {
        updateWidths();
        updateStatus();
        updateClock();
    }
    QWidget::changeEvent(e);
}

// Nada cortado em nenhum idioma: o status cabe o texto mais longo (ex.: "STILLE AUF
// SENDUNG") e o relógio cabe os dígitos do idioma (bengali e marathi têm os seus).
void HeaderBar::updateWidths()
{
    const QFontMetrics fm(m_status->font());
    int longest = 0;
    for (auto s : {Station::AirStatus::Error, Station::AirStatus::SilenceOnAir, Station::AirStatus::Connecting,
                   Station::AirStatus::OnAir, Station::AirStatus::Standby, Station::AirStatus::StudioOnly,
                   Station::AirStatus::Off})
        longest = std::max(longest, fm.horizontalAdvance(statusText(s)));
    m_status->setMinimumWidth(std::max(240, longest + 2 * 18 + 12)); // padding da folha de estilo
    const QFontMetrics cm(m_clock->font());
    int clock = 0;
    for (const char *fmt : {"HH:mm:ss", "h:mm:ss AP"})
        clock = std::max(clock, cm.horizontalAdvance(QLocale().toString(QTime(23, 58, 58), QString::fromLatin1(fmt))));
    m_clock->setMinimumWidth(clock + 4);
}

bool HeaderBar::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_status && e->type() == QEvent::MouseButtonRelease) {
        Q_EMIT statusClicked();
        return true;
    }
    return QWidget::eventFilter(o, e);
}

QString HeaderBar::statusText(Station::AirStatus s) const
{
    switch (s) {
    case Station::AirStatus::Error: return tr("ERROR");
    case Station::AirStatus::SilenceOnAir: return tr("SILENCE ON AIR");
    case Station::AirStatus::Connecting: return tr("CONNECTING");
    case Station::AirStatus::OnAir: return tr("ON AIR");
    case Station::AirStatus::Standby: return tr("STANDBY");
    case Station::AirStatus::StudioOnly: return tr("STUDIO ONLY");
    case Station::AirStatus::Off: return tr("OFF");
    }
    return {};
}

void HeaderBar::updateStatus()
{
    const Station::AirStatus s = m_station.airStatus();
    m_blink = !m_blink;
    QString color;
    switch (s) {
    case Station::AirStatus::Error: color = m_blink ? QStringLiteral("#d32f2f") : QStringLiteral("#5d1010"); break;
    case Station::AirStatus::SilenceOnAir: color = m_blink ? QStringLiteral("#ef6c00") : QStringLiteral("#6d3000"); break;
    case Station::AirStatus::Connecting: color = QStringLiteral("#f9a825"); break;
    case Station::AirStatus::OnAir: color = QStringLiteral("#c62828"); break;
    case Station::AirStatus::Standby: color = QStringLiteral("#546e7a"); break;
    case Station::AirStatus::StudioOnly: color = QStringLiteral("#9e7c00"); break;
    case Station::AirStatus::Off: color = QStringLiteral("#616161"); break;
    }
    m_status->setText(statusText(s));
    m_status->setStyleSheet(QStringLiteral("background:%1;color:white;border-radius:10px;padding:4px 18px;").arg(color));
    // Aviso sonoro opcional ao entrar em ERRO ou SILÊNCIO NO AR.
    if (s != m_last && (s == Station::AirStatus::Error || s == Station::AirStatus::SilenceOnAir)
        && m_station.settings().value(QStringLiteral("stream/beep_on_alert"), false).toBool())
        m_station.beep();
    m_last = s;

    const QString micOut = m_station.sourceOutput(Source::Mic);
    m_mic->setVisible(m_station.micOpen() && (micOut == QLatin1String("stream") || micOut == QLatin1String("main_stream")));
    m_rec->setVisible(m_station.recording());
    m_auto->setVisible(m_station.autoDjEnabled());

    // Detalhe rápido ao passar o mouse.
    const auto st = m_station.streamStats();
    QString tip;
    if (m_station.streaming()) {
        const QString state = st.state == StreamOutput::State::Connected      ? tr("connected")
                              : st.state == StreamOutput::State::Standby      ? tr("standby")
                              : st.state == StreamOutput::State::Connecting   ? tr("connecting")
                              : st.state == StreamOutput::State::Retrying     ? tr("retrying")
                                                                              : tr("stopped");
        tip = tr("%1 — %2, %3 kbps, connected for %4 min")
                  .arg(st.target, state)
                  .arg(st.kbps, 0, 'f', 0)
                  .arg(st.connectedForMs / 60000);
        if (!st.lastError.isEmpty())
            tip += QLatin1Char('\n') + st.lastError;
    } else {
        tip = tr("No encoder running. Click to configure.");
    }
    m_status->setToolTip(tip);
}

void HeaderBar::updateClock()
{
    const QDateTime now = QDateTime::currentDateTime();
    const bool h24 = m_station.settings().value(QStringLiteral("general/clock_24h"), true).toBool();
    m_clock->setText(QLocale().toString(now.time(), h24 ? QStringLiteral("HH:mm:ss") : QStringLiteral("h:mm:ss AP")));
    const bool showDate = m_station.settings().value(QStringLiteral("general/show_date"), true).toBool();
    m_date->setVisible(showDate);
    m_date->setText(QLocale().toString(now.date(), QStringLiteral("ddd, dd/MM/yyyy")));
}

void HeaderBar::checkClockSync()
{
    const QString exe = QStandardPaths::findExecutable(QStringLiteral("timedatectl"));
    if (exe.isEmpty())
        return;
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::finished, this, [this, proc](int code) {
        const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
        const bool unsynced = code == 0 && out == QLatin1String("no");
        m_unsynced->setVisible(unsynced);
        m_unsynced->setToolTip(tr("The system clock is not synchronized (NTP). The schedule depends on it."));
        proc->deleteLater();
    });
    proc->start(exe, {QStringLiteral("show"), QStringLiteral("-p"), QStringLiteral("NTPSynchronized"), QStringLiteral("--value")});
}

} // namespace brs
