// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/Languages.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QMap>
#include <QXmlStreamReader>

namespace brs {

// ---- TsTranslator -------------------------------------------------------------

QString TsTranslator::key(const QString &ctx, const QString &src, const QString &comment)
{
    return ctx + QChar(0x1F) + src + QChar(0x1F) + comment;
}

bool TsTranslator::loadTs(const QString &path, QString *error)
{
    m_map.clear();
    m_total = m_finished = 0;
    m_path = path;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QXmlStreamReader xml(&f);
    QString context, source, comment;
    QStringList forms;
    bool unfinished = false, obsolete = false, inTranslation = false;
    bool sawTs = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            const auto name = xml.name();
            if (name == QLatin1String("TS")) {
                sawTs = true;
                m_language = xml.attributes().value(QLatin1String("language")).toString();
            } else if (name == QLatin1String("name")) {
                context = xml.readElementText();
            } else if (name == QLatin1String("message")) {
                source.clear();
                comment.clear();
                forms.clear();
                unfinished = obsolete = false;
            } else if (name == QLatin1String("source")) {
                source = xml.readElementText();
            } else if (name == QLatin1String("comment")) {
                comment = xml.readElementText();
            } else if (name == QLatin1String("translation")) {
                const QString type = xml.attributes().value(QLatin1String("type")).toString();
                unfinished = type == QLatin1String("unfinished");
                obsolete = type == QLatin1String("obsolete") || type == QLatin1String("vanished");
                inTranslation = true;
                // Sem <numerusform>: o texto é a própria tradução.
                QString text;
                bool hasNumerus = false;
                while (!xml.atEnd()) {
                    xml.readNext();
                    if (xml.isCharacters())
                        text += xml.text();
                    else if (xml.isStartElement() && xml.name() == QLatin1String("numerusform")) {
                        hasNumerus = true;
                        forms << xml.readElementText();
                    } else if (xml.isEndElement() && xml.name() == QLatin1String("translation"))
                        break;
                }
                if (!hasNumerus)
                    forms << text;
                inTranslation = false;
            }
        } else if (xml.isEndElement() && xml.name() == QLatin1String("message")) {
            if (obsolete)
                continue;
            ++m_total;
            const bool empty = std::all_of(forms.begin(), forms.end(), [](const QString &s) { return s.isEmpty(); });
            // Como o lrelease: rascunhos ("unfinished") com texto também valem,
            // mas só as concluídas contam na porcentagem.
            if (!empty)
                m_map.insert(key(context, source, comment), Message{forms});
            if (!unfinished && !empty)
                ++m_finished;
        }
    }
    (void)inTranslation;
    if (xml.hasError()) {
        if (error)
            *error = QObject::tr("XML error at line %1: %2").arg(xml.lineNumber()).arg(xml.errorString());
        m_map.clear();
        return false;
    }
    if (!sawTs) {
        if (error)
            *error = QObject::tr("not a Qt .ts file");
        return false;
    }
    return true;
}

int TsTranslator::numerusIndex(const QString &language, int n)
{
    const QString lang = language.section(QLatin1Char('_'), 0, 0).toLower();
    const QString territory = language.section(QLatin1Char('_'), 1, 1).toUpper();
    // Uma forma só.
    static const QStringList single{QStringLiteral("zh"), QStringLiteral("ja"), QStringLiteral("id"),
                                    QStringLiteral("ko"), QStringLiteral("vi"), QStringLiteral("th")};
    if (single.contains(lang))
        return 0;
    // Russo e parentes: três formas.
    if (lang == QLatin1String("ru") || lang == QLatin1String("uk") || lang == QLatin1String("be")) {
        const int m10 = n % 10, m100 = n % 100;
        if (m10 == 1 && m100 != 11)
            return 0;
        if (m10 >= 2 && m10 <= 4 && (m100 < 10 || m100 >= 20))
            return 1;
        return 2;
    }
    // Francês, português do Brasil, hindi e bengali: 0 e 1 no singular (CLDR).
    if (lang == QLatin1String("fr") || lang == QLatin1String("hi") || lang == QLatin1String("bn")
        || (lang == QLatin1String("pt") && territory == QLatin1String("BR")))
        return n <= 1 ? 0 : 1;
    return n == 1 ? 0 : 1;
}

QString TsTranslator::translate(const char *context, const char *sourceText, const char *disambiguation, int n) const
{
    if (!sourceText)
        return {};
    const QString ctx = QString::fromUtf8(context);
    const QString src = QString::fromUtf8(sourceText);
    const QString cmt = disambiguation ? QString::fromUtf8(disambiguation) : QString();
    auto it = m_map.constFind(key(ctx, src, cmt));
    if (it == m_map.constEnd())
        return {}; // vazio = o Qt usa o texto-fonte (inglês)
    const QStringList &forms = it->forms;
    if (forms.size() == 1 || n < 0)
        return forms.first();
    const int idx = std::min<int>(numerusIndex(m_language, n), int(forms.size()) - 1);
    const QString f = forms.at(idx);
    return f.isEmpty() ? forms.first() : f;
}

// ---- LanguageManager -----------------------------------------------------------

LanguageManager::LanguageManager(QStringList systemDirs, QString userDir, QObject *parent)
    : QObject(parent), m_systemDirs(std::move(systemDirs)), m_userDir(std::move(userDir))
{
}

LanguageManager::~LanguageManager()
{
    if (m_translator)
        QCoreApplication::removeTranslator(m_translator.get());
}

QString LanguageManager::codeFromFileName(const QString &fileName)
{
    const QString base = QFileInfo(fileName).completeBaseName();
    if (!base.startsWith(QLatin1String("brstream_")))
        return {};
    return base.mid(9);
}

QString LanguageManager::nativeName(const QString &code)
{
    // Nomes que o CLDR dá de um jeito estranho para o idioma genérico.
    if (code == QLatin1String("es"))
        return QStringLiteral("Español");
    if (code == QLatin1String("id"))
        return QStringLiteral("Bahasa Indonesia");
    const QLocale loc(code);
    if (loc.language() == QLocale::C)
        return code;
    QString name = loc.nativeLanguageName();
    if (code.contains(QLatin1Char('_')) && loc.territory() != QLocale::AnyTerritory) {
        // "Português (Brasil)", "中文 (中国)"
        name += QStringLiteral(" (") + loc.nativeTerritoryName() + QLatin1Char(')');
    }
    if (!name.isEmpty())
        name[0] = name[0].toUpper();
    return name;
}

QList<LanguageInfo> LanguageManager::scan() const
{
    // Por código: o do usuário vence o do sistema; entre .ts e .qm, o mais recente.
    QMap<QString, LanguageInfo> byCode;
    auto consider = [&](const QString &dir, bool user) {
        const QFileInfoList files = QDir(dir).entryInfoList(
            {QStringLiteral("brstream_*.ts"), QStringLiteral("brstream_*.qm")}, QDir::Files, QDir::Name);
        for (const QFileInfo &fi : files) {
            QString code = codeFromFileName(fi.fileName());
            if (code.isEmpty() || code == QLatin1String("template"))
                continue;
            LanguageInfo info;
            info.file = fi.absoluteFilePath();
            info.fromUser = user;
            info.modified = fi.lastModified();
            if (fi.suffix() == QLatin1String("ts")) {
                TsTranslator t;
                QString err;
                if (!t.loadTs(info.file, &err)) {
                    info.valid = false;
                    info.error = err;
                } else {
                    if (!t.tsLanguage().isEmpty())
                        code = t.tsLanguage(); // o de dentro vale
                    info.percent = t.totalMessages() > 0 ? (100 * t.finishedMessages() / t.totalMessages()) : 0;
                }
            } else {
                QTranslator t;
                info.valid = t.load(info.file);
                info.percent = -1;
                if (!info.valid)
                    info.error = QObject::tr("invalid .qm file");
                else if (!t.language().isEmpty())
                    code = t.language();
            }
            info.code = code;
            info.nativeName = nativeName(code);
            auto it = byCode.find(code);
            if (it == byCode.end()) {
                byCode.insert(code, info);
                continue;
            }
            const LanguageInfo &old = *it;
            const bool replace = (user && !old.fromUser) || (user == old.fromUser && info.modified > old.modified);
            if (replace)
                *it = info;
        }
    };
    for (const QString &d : m_systemDirs)
        consider(d, false);
    consider(m_userDir, true);
    // Inglês: o idioma-fonte, sempre disponível.
    if (!byCode.contains(QStringLiteral("en"))) {
        LanguageInfo en;
        en.code = QStringLiteral("en");
        en.nativeName = QStringLiteral("English");
        byCode.insert(en.code, en);
    }
    QList<LanguageInfo> out = byCode.values();
    std::sort(out.begin(), out.end(), [](const LanguageInfo &a, const LanguageInfo &b) {
        return QString::localeAwareCompare(a.nativeName, b.nativeName) < 0;
    });
    return out;
}

bool LanguageManager::apply(const QString &code, QString *error)
{
    std::unique_ptr<QTranslator> next;
    if (code != QLatin1String("en")) {
        const QList<LanguageInfo> langs = scan();
        auto it = std::find_if(langs.begin(), langs.end(), [&](const LanguageInfo &l) { return l.code == code; });
        if (it == langs.end() || !it->valid) {
            if (error)
                *error = it == langs.end() ? tr("language not found: %1").arg(code) : it->error;
            return false;
        }
        if (it->file.endsWith(QLatin1String(".ts"))) {
            auto t = std::make_unique<TsTranslator>();
            if (!t->loadTs(it->file, error))
                return false;
            next = std::move(t);
        } else {
            auto t = std::make_unique<QTranslator>();
            if (!t->load(it->file)) {
                if (error)
                    *error = tr("invalid .qm file");
                return false;
            }
            next = std::move(t);
        }
    }
    if (m_translator)
        QCoreApplication::removeTranslator(m_translator.get());
    m_translator = std::move(next);
    if (m_translator)
        QCoreApplication::installTranslator(m_translator.get()); // dispara LanguageChange
    else
        QCoreApplication::postEvent(QCoreApplication::instance(), new QEvent(QEvent::LanguageChange));
    m_current = code;
    QLocale::setDefault(QLocale(code == QLatin1String("en") ? QStringLiteral("en_US") : code));
    Q_EMIT languageChanged(code);
    return true;
}

QString LanguageManager::defaultLanguage() const
{
    const QList<LanguageInfo> langs = scan();
    const QStringList prefs = QLocale::system().uiLanguages(QLocale::TagSeparator::Underscore);
    for (const QString &p : prefs) {
        for (const auto &l : langs)
            if (l.valid && l.code.compare(p, Qt::CaseInsensitive) == 0)
                return l.code;
        const QString base = p.section(QLatin1Char('_'), 0, 0);
        for (const auto &l : langs)
            if (l.valid && l.code.section(QLatin1Char('_'), 0, 0).compare(base, Qt::CaseInsensitive) == 0)
                return l.code;
    }
    return QStringLiteral("en");
}

} // namespace brs
