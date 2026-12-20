// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — idiomas (seção 13.5): lê os .ts do Qt diretamente (sem compilar),
// das pastas do sistema e do usuário, e troca a interface na hora.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>

#include <memory>

namespace brs {

// Tradutor que carrega um arquivo .ts (XML do Qt Linguist).
class TsTranslator : public QTranslator {
public:
    bool loadTs(const QString &path, QString *error = nullptr);
    QString translate(const char *context, const char *sourceText, const char *disambiguation = nullptr,
                      int n = -1) const override;
    bool isEmpty() const override { return m_map.isEmpty(); }
    // (language()/filePath() do QTranslator não são virtuais.)
    QString tsLanguage() const { return m_language; }
    QString tsPath() const { return m_path; }

    int totalMessages() const { return m_total; }
    int finishedMessages() const { return m_finished; }

    // Índice da forma plural para n, com as regras de plural do Qt por idioma.
    static int numerusIndex(const QString &language, int n);

private:
    struct Message {
        QStringList forms; // 1 forma, ou várias (plural)
    };
    static QString key(const QString &ctx, const QString &src, const QString &comment);
    QHash<QString, Message> m_map;
    QString m_language;
    QString m_path;
    int m_total = 0;
    int m_finished = 0;
};

struct LanguageInfo {
    QString code;        // pt_BR, hi, zh_CN...
    QString file;        // vazio = inglês embutido
    QString nativeName;  // "Português (Brasil)"
    int percent = 100;   // -1 = desconhecido (.qm)
    bool valid = true;
    QString error;       // motivo, se inválido
    bool fromUser = false;
    QDateTime modified;
};

class LanguageManager : public QObject {
    Q_OBJECT
public:
    // systemDir: <prefix>/share/brstream/locales; userDir: ~/.local/share/brstream/locales.
    LanguageManager(QStringList systemDirs, QString userDir, QObject *parent = nullptr);
    ~LanguageManager() override;

    // Varre as pastas na hora (um arquivo novo aparece sem reiniciar).
    QList<LanguageInfo> scan() const;
    // Aplica o idioma na hora. "en" = idioma-fonte (sem tradutor).
    bool apply(const QString &code, QString *error = nullptr);
    QString current() const { return m_current; }
    // Primeira execução: o idioma do sistema, se houver tradução; senão inglês.
    QString defaultLanguage() const;
    QString userDir() const { return m_userDir; }

    static QString nativeName(const QString &code);
    // Nomes de arquivo brstream_<código>.ts / .qm
    static QString codeFromFileName(const QString &fileName);

Q_SIGNALS:
    void languageChanged(const QString &code);

private:
    QStringList m_systemDirs;
    QString m_userDir;
    QString m_current = QStringLiteral("en");
    std::unique_ptr<QTranslator> m_translator;
};

} // namespace brs
