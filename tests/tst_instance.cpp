// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Uma instância por pasta de dados: a segunda entrega os arquivos à primeira.
#include <QtTest>

#include <QTemporaryDir>

#include <thread>

#include "app/SingleInstance.h"

using namespace brs;

class TestInstance : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void secondHandsOverTheFiles()
    {
        QTemporaryDir dir;
        const QString data = dir.filePath(QStringLiteral("dados ção"));
        SingleInstance first(data);
        QVERIFY(first.acquire());
        QStringList got;
        int calls = 0;
        first.listen([&](const QStringList &f) {
            got = f;
            ++calls;
        });
        const QStringList files{QStringLiteral("/home/radio/Músicas/さくら.mp3"), QStringLiteral("/mnt/a \"b\".m3u8")};
        for (const QStringList &send : {files, QStringList()}) { // sem arquivos: só vir para a frente
            bool isFirst = true, delivered = false;
            std::thread other([&] { // outro processo, na vida real
                SingleInstance second(data);
                isFirst = second.acquire();
                delivered = !isFirst && second.forward(send);
            });
            const int before = calls;
            QTRY_COMPARE(calls, before + 1);
            other.join();
            QVERIFY(!isFirst && delivered);
            QCOMPARE(got, send);
        }
    }

    void otherFolderIsAnotherStation()
    {
        QTemporaryDir a, b;
        SingleInstance one(a.path()), two(b.path());
        QVERIFY(one.acquire() && two.acquire());
    }

    void silentOwner()
    {
        // Aberto sem interface (ou travado): a segunda sabe que ninguém atendeu.
        QTemporaryDir dir;
        SingleInstance first(dir.path());
        QVERIFY(first.acquire());
        SingleInstance second(dir.path());
        QVERIFY(!second.acquire());
        QVERIFY(!second.forward({}, 300));
    }

    void freeAfterClosing()
    {
        QTemporaryDir dir;
        {
            SingleInstance first(dir.path());
            QVERIFY(first.acquire());
        }
        SingleInstance next(dir.path());
        QVERIFY(next.acquire());
    }
};

QTEST_GUILESS_MAIN(TestInstance)
#include "tst_instance.moc"
