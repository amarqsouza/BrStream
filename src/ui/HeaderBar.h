// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — cabeçalho fixo (seção 13.1.1): status da transmissão numa
// "lâmpada" de estúdio, indicadores MIC/REC/AUTO e o relógio (com a data e o
// aviso de relógio não sincronizado). Não é um painel: nunca some sem querer.
#pragma once

#include <QWidget>

#include "app/Station.h"

class QLabel;
class QProcess;
class QTimer;

namespace brs {

class HeaderBar : public QWidget {
    Q_OBJECT
public:
    explicit HeaderBar(Station &station, QWidget *parent = nullptr);
    ~HeaderBar() override;
    QLabel *statusLabel() const { return m_status; }
    QLabel *clockLabel() const { return m_clock; }
    QString statusText(Station::AirStatus s) const;
    void updateStatus();
    void updateClock();
    void updateWidths();

Q_SIGNALS:
    void statusClicked();

protected:
    void changeEvent(QEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void checkClockSync();

    Station &m_station;
    QLabel *m_status;
    QLabel *m_mic;
    QLabel *m_rec;
    QLabel *m_auto;
    QLabel *m_clock;
    QLabel *m_date;
    QLabel *m_unsynced;
    QTimer *m_clockTimer;
    QTimer *m_syncTimer;
    Station::AirStatus m_last = Station::AirStatus::Off;
    bool m_blink = false;
};

} // namespace brs
