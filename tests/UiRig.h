// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — estação completa para os testes de interface: provedor básico
// (WAV), backend nulo em tempo real, pastas temporárias.
#pragma once

#include <QApplication>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

#include "TestUtil.h"
#include "app/MainWindow.h"
#include "app/MediaProvider.h"
#include "app/Station.h"
#include "ui/OutputSelector.h"

namespace brs::test {

struct UiRig {
    QTemporaryDir dir;
    BasicMediaProvider media;
    std::unique_ptr<Station> station;
    std::unique_ptr<MainWindow> window;

    StationPaths paths() const
    {
        StationPaths p;
        p.dataDir = dir.filePath(QStringLiteral("data"));
        p.dbPath = p.dataDir + QStringLiteral("/brstream.db");
        p.cacheDir = dir.filePath(QStringLiteral("cache"));
        p.settingsFile = dir.filePath(QStringLiteral("brstream.conf"));
        p.systemLocaleDirs << dir.filePath(QStringLiteral("syslocales"));
        return p;
    }

    explicit UiRig(bool withWindow = true)
    {
        media.nullPeriod = 512;
        station = std::make_unique<Station>(media, paths());
        QString err;
        QVERIFY2(station->open(&err), qPrintable(err));
        QVERIFY2(station->startAudio(QStringLiteral("null"), &err), qPrintable(err));
        station->settings().setValue(QStringLiteral("drops/import_mode"), QStringLiteral("import"));
        // Sem perguntas modais nos testes.
        OutputSelector::confirmHook = [](QWidget *, const QString &, bool *) { return true; };
        if (withWindow) {
            window = std::make_unique<MainWindow>(*station);
            window->confirmOnClose = false;
            window->resize(1400, 900);
            window->show();
            QTest::qWait(50);
        }
    }

    ~UiRig()
    {
        window.reset();
        if (station)
            station->importer().cancelAll();
        station.reset();
    }

    QString wav(const QString &name, double hz = 440, int64_t ms = 1500, float amp = 0.3f)
    {
        const QString p = dir.filePath(name);
        QDir().mkpath(QFileInfo(p).absolutePath());
        writeToneWav(p, hz, ms, amp, 0, 0, 22050);
        return p;
    }

    void wait(int ms) { QTest::qWait(ms); }

    // Espera uma condição, processando eventos.
    template <typename F>
    bool waitFor(F cond, int timeoutMs = 5000)
    {
        QElapsedTimer t;
        t.start();
        while (!cond()) {
            if (t.elapsed() > timeoutMs)
                return false;
            QTest::qWait(10);
        }
        return true;
    }
};

} // namespace brs::test
