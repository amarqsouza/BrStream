// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Idiomas (seção 13.5): .ts lido direto, pastas do sistema e do usuário,
// porcentagem, nome nativo, arquivo quebrado, troca na hora e plurais.
#include <QtTest>

#include <QFile>
#include <QTemporaryDir>

#include "app/Languages.h"

using namespace brs;

namespace {
void write(const QString &path, const QByteArray &text)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

const QByteArray kPtBr = R"(<?xml version="1.0" encoding="utf-8"?>
<!DOCTYPE TS>
<TS version="2.1" language="pt_BR">
<context>
    <name>Teste</name>
    <message><source>ON AIR</source><translation>NO AR</translation></message>
    <message><source>Play</source><translation>Tocar</translation></message>
    <message><source>Stop</source><translation type="unfinished"></translation></message>
    <message numerus="yes"><source>%n track(s)</source>
        <translation><numerusform>%n faixa</numerusform><numerusform>%n faixas</numerusform></translation></message>
    <message><source>Velha</source><translation type="vanished">Antiga</translation></message>
</context>
</TS>
)";
} // namespace

class LanguageSpy : public QObject {
public:
    int changes = 0;
    bool eventFilter(QObject *, QEvent *e) override
    {
        if (e->type() == QEvent::LanguageChange)
            ++changes;
        return false;
    }
};

class TestLanguages : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void scanApplyFallbackPlural()
    {
        QTemporaryDir sys, user;
        write(sys.filePath(QStringLiteral("brstream_pt_BR.ts")), kPtBr);
        // Nome do arquivo diz "ru", mas o atributo de dentro manda: alemão.
        QByteArray de = kPtBr;
        de.replace("pt_BR", "de");
        de.replace("NO AR", "AUF SENDUNG");
        write(sys.filePath(QStringLiteral("brstream_ru.ts")), de);
        write(sys.filePath(QStringLiteral("brstream_template.ts")), kPtBr);
        write(sys.filePath(QStringLiteral("brstream_xx.ts")), "<TS><context><name>x</name><message>");

        LanguageManager mgr({sys.path()}, user.path());
        QList<LanguageInfo> langs = mgr.scan();
        QStringList codes;
        for (const auto &l : langs)
            codes << l.code;
        QVERIFY(codes.contains("en"));
        QVERIFY(codes.contains("pt_BR"));
        QVERIFY(codes.contains("de"));
        QVERIFY(!codes.contains("ru"));
        QVERIFY(!codes.contains("template"));
        const auto find = [&](const QString &c) {
            for (const auto &l : langs)
                if (l.code == c)
                    return l;
            return LanguageInfo{};
        };
        const LanguageInfo pt = find(QStringLiteral("pt_BR"));
        QCOMPARE(pt.nativeName, QString("Português (Brasil)"));
        QCOMPARE(pt.percent, 75); // 3 de 4 (a "vanished" não conta)
        const LanguageInfo broken = find(QStringLiteral("xx"));
        QVERIFY(!broken.valid);
        QVERIFY(!broken.error.isEmpty());

        LanguageSpy spy;
        qApp->installEventFilter(&spy);
        QVERIFY(mgr.apply(QStringLiteral("pt_BR")));
        QCoreApplication::processEvents();
        QVERIFY(spy.changes >= 1);
        QCOMPARE(QCoreApplication::translate("Teste", "ON AIR"), QString("NO AR"));
        QCOMPARE(QCoreApplication::translate("Teste", "Stop"), QString("Stop")); // sem tradução: inglês
        QCOMPARE(QCoreApplication::translate("Teste", "%n track(s)", nullptr, 1), QString("1 faixa"));
        QCOMPARE(QCoreApplication::translate("Teste", "%n track(s)", nullptr, 0), QString("0 faixa")); // pt-BR: 0 é singular
        QCOMPARE(QCoreApplication::translate("Teste", "%n track(s)", nullptr, 5), QString("5 faixas"));
        QCOMPARE(QLocale().language(), QLocale::Portuguese);

        // Um arquivo novo na pasta do usuário aparece sem reiniciar e vence o do sistema.
        QByteArray mine = kPtBr;
        mine.replace("NO AR", "AO VIVO");
        write(user.filePath(QStringLiteral("brstream_pt_BR.ts")), mine);
        langs = mgr.scan();
        QVERIFY(find(QStringLiteral("pt_BR")).fromUser);
        QVERIFY(mgr.apply(QStringLiteral("pt_BR")));
        QCOMPARE(QCoreApplication::translate("Teste", "ON AIR"), QString("AO VIVO"));

        // Volta ao inglês.
        QVERIFY(mgr.apply(QStringLiteral("en")));
        QCoreApplication::processEvents();
        QCOMPARE(QCoreApplication::translate("Teste", "ON AIR"), QString("ON AIR"));
        QString err;
        QVERIFY(!mgr.apply(QStringLiteral("xx"), &err));
        QVERIFY(!err.isEmpty());
        qApp->removeEventFilter(&spy);
    }

    void pluralRules()
    {
        QCOMPARE(TsTranslator::numerusIndex("ru", 1), 0);
        QCOMPARE(TsTranslator::numerusIndex("ru", 3), 1);
        QCOMPARE(TsTranslator::numerusIndex("ru", 11), 2);
        QCOMPARE(TsTranslator::numerusIndex("ru", 21), 0);
        QCOMPARE(TsTranslator::numerusIndex("ru", 25), 2);
        QCOMPARE(TsTranslator::numerusIndex("ja", 5), 0);
        QCOMPARE(TsTranslator::numerusIndex("en", 0), 1);
        QCOMPARE(TsTranslator::numerusIndex("pt_BR", 0), 0);
        QCOMPARE(TsTranslator::numerusIndex("fr", 1), 0);
        QCOMPARE(TsTranslator::numerusIndex("de", 2), 1);
    }

    void nativeNames()
    {
        QCOMPARE(LanguageManager::nativeName("hi"), QString::fromUtf8("हिन्दी"));
        QCOMPARE(LanguageManager::nativeName("ja"), QString::fromUtf8("日本語"));
        QCOMPARE(LanguageManager::nativeName("ru"), QString::fromUtf8("Русский"));
        QVERIFY2(LanguageManager::nativeName("zh_CN").contains(QString::fromUtf8("中文")), qPrintable(LanguageManager::nativeName("zh_CN")));
    }
};

QTEST_GUILESS_MAIN(TestLanguages)
#include "tst_languages.moc"
