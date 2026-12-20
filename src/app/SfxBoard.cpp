// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/SfxBoard.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRunnable>
#include <QSaveFile>
#include <QThread>

#include "app/MediaProvider.h"
#include "automation/QueueManager.h"
#include "decode/AudioDecoder.h"
#include "decode/TrackStream.h"
#include "engine/AudioEngine.h"
#include "library/Library.h"
#include "library/Playlist.h"

namespace brs {

void SfxPage::resize(int r, int c)
{
    r = std::clamp(r, 2, 6);
    c = std::clamp(c, 2, 8);
    std::vector<SfxButton> next(size_t(r * c));
    // Mantém os botões nas mesmas linha/coluna quando possível.
    for (int y = 0; y < std::min(r, rows); ++y)
        for (int x = 0; x < std::min(c, cols); ++x) {
            const size_t from = size_t(y * cols + x);
            if (from < buttons.size())
                next[size_t(y * c + x)] = buttons[from];
        }
    rows = r;
    cols = c;
    buttons = std::move(next);
}

std::vector<SfxPage> SfxBoard::defaultPages()
{
    SfxPage p;
    p.name = QStringLiteral("Vinhetas");
    p.buttons.resize(12);
    return {p};
}

SfxBoard::SfxBoard(AudioEngine &engine, MediaProvider &media) : m_engine(engine), m_media(media)
{
    m_pages = defaultPages();
    m_pool.setMaxThreadCount(2);
    m_pool.setThreadPriority(QThread::LowPriority);
}

SfxBoard::~SfxBoard()
{
    m_pool.clear();
    m_pool.waitForDone();
}

void SfxBoard::setPages(std::vector<SfxPage> pages)
{
    if (pages.empty())
        pages = defaultPages();
    for (auto &p : pages)
        p.buttons.resize(size_t(p.rows * p.cols));
    m_pages = std::move(pages);
    preloadAll();
}

std::shared_ptr<SfxBoard::Buffer> SfxBoard::decode(const QString &path) const
{
    auto buf = std::make_shared<Buffer>();
    std::unique_ptr<AudioDecoder> dec = m_media.decoder(path);
    const int rate = m_engine.sampleRate();
    if (!dec || !dec->open(rate)) {
        buf->failed = true;
        return buf;
    }
    const int64_t maxFrames = int64_t(kMaxRamSeconds) * rate;
    std::vector<float> chunk(4096 * 2);
    for (;;) {
        const int n = dec->decode(chunk.data(), 4096);
        if (n <= 0)
            break;
        buf->data.insert(buf->data.end(), chunk.begin(), chunk.begin() + n * 2);
        if (int64_t(buf->data.size() / 2) > maxFrames) {
            // Mais de 30 s: toca direto do disco.
            buf->data.clear();
            buf->data.shrink_to_fit();
            buf->tooLong = true;
            return buf;
        }
    }
    buf->frames = int64_t(buf->data.size() / 2);
    buf->failed = buf->frames == 0;
    return buf;
}

std::shared_ptr<SfxBoard::Buffer> SfxBoard::bufferFor(const QString &path)
{
    {
        std::lock_guard lock(m_cacheMutex);
        auto it = m_cache.find(path);
        if (it != m_cache.end() && *it)
            return *it;
    }
    auto b = decode(path); // ainda não pré-carregado: decodifica agora
    std::lock_guard lock(m_cacheMutex);
    m_cache.insert(path, b);
    return b;
}

void SfxBoard::preloadAll()
{
    QStringList paths;
    for (const auto &p : m_pages)
        for (const auto &b : p.buttons)
            if (!b.isEmpty() && !paths.contains(b.path))
                paths << b.path;
    {
        std::lock_guard lock(m_cacheMutex);
        // Esquece o que saiu do quadro.
        for (auto it = m_cache.begin(); it != m_cache.end();)
            it = paths.contains(it.key()) ? std::next(it) : m_cache.erase(it);
    }
    for (const QString &p : paths) {
        {
            std::lock_guard lock(m_cacheMutex);
            if (m_cache.contains(p))
                continue;
            m_cache.insert(p, nullptr);
        }
        m_pool.start(QRunnable::create([this, p] {
            auto b = decode(p);
            std::lock_guard lock(m_cacheMutex);
            if (m_cache.contains(p))
                m_cache[p] = b;
        }));
    }
}

bool SfxBoard::waitPreloaded(int timeoutMs) { return m_pool.waitForDone(timeoutMs); }

bool SfxBoard::isLongFile(const QString &path) const
{
    std::lock_guard lock(m_cacheMutex);
    auto it = m_cache.find(path);
    return it != m_cache.end() && *it && (*it)->tooLong;
}

uint64_t SfxBoard::fire(int page, int slot)
{
    const SfxButton &btn = m_pages[size_t(page)].buttons[size_t(slot)];
    Playing pl{page, slot, nullptr, nullptr, false, btn.loop};
    pl.buffer = bufferFor(btn.path);
    if (pl.buffer->failed)
        return 0;
    const uint64_t token = QueueManager::newId();
    Command c;
    c.type = CommandType::FireSfx;
    c.token = token;
    c.flag = btn.loop;
    c.curveA = btn.duckMusic;
    c.curveB = btn.stopOthers;
    if (pl.buffer->tooLong) {
        pl.stream = std::make_unique<TrackStream>(m_media.decoder(btn.path), m_engine.sampleRate(), 10.0);
        pl.stream->start();
        pl.stream->waitPrebuffer(0.5, 2000);
        c.stream = pl.stream.get();
    } else {
        c.sfxData = pl.buffer->data.data();
        c.a = pl.buffer->frames;
    }
    if (!m_engine.post(c))
        return 0;
    m_playing.emplace(token, std::move(pl));
    return token;
}

void SfxBoard::toggle(int page, int slot)
{
    if (page < 0 || page >= int(m_pages.size()))
        return;
    const auto &buttons = m_pages[size_t(page)].buttons;
    if (slot < 0 || slot >= int(buttons.size()) || buttons[size_t(slot)].isEmpty())
        return;
    for (auto &[token, pl] : m_playing) {
        if (pl.page == page && pl.slot == slot && !pl.userStop) {
            pl.userStop = true;
            Command c;
            c.type = CommandType::StopSfx;
            c.token = token;
            c.a = m_engine.sampleRate() / 10; // 100 ms
            m_engine.post(c);
            return;
        }
    }
    fire(page, slot);
}

void SfxBoard::stopAll()
{
    for (auto &[token, pl] : m_playing)
        pl.userStop = true;
    Command c;
    c.type = CommandType::StopAllSfx;
    c.a = m_engine.sampleRate() / 10;
    m_engine.post(c);
}

bool SfxBoard::isPlaying(int page, int slot) const
{
    for (const auto &[token, pl] : m_playing)
        if (pl.page == page && pl.slot == slot && !pl.userStop)
            return true;
    return false;
}

double SfxBoard::progress(int page, int slot, const EngineSnapshot &s, int64_t *remainingMs) const
{
    for (const auto &v : s.sfx) {
        if (!v.token)
            continue;
        auto it = m_playing.find(v.token);
        if (it == m_playing.end() || it->second.page != page || it->second.slot != slot)
            continue;
        if (v.length <= 0) {
            if (remainingMs)
                *remainingMs = -1;
            return 0.0;
        }
        const int64_t pos = v.loop ? v.position % std::max<int64_t>(1, v.length) : v.position;
        if (remainingMs)
            *remainingMs = (v.length - pos) * 1000 / std::max(1, s.sampleRate);
        return double(pos) / double(v.length);
    }
    return -1.0;
}

void SfxBoard::handleEvent(const EngineEvent &ev)
{
    if (ev.type != EventType::SfxEnded)
        return;
    auto it = m_playing.find(ev.token);
    if (it == m_playing.end())
        return;
    Playing pl = std::move(it->second);
    m_playing.erase(it);
    // Loop de arquivo longo (do disco): refaz enquanto o usuário não parar.
    if (pl.loop && pl.stream && !pl.userStop)
        fire(pl.page, pl.slot);
}

// ---- Banco e .brfx ---------------------------------------------------------------

bool SfxBoard::load(Library &lib)
{
    const auto pages = lib.sfxPages();
    if (pages.empty()) {
        m_pages = defaultPages();
        return true;
    }
    const auto buttons = lib.sfxButtons();
    std::vector<SfxPage> out;
    for (const auto &p : pages) {
        SfxPage page;
        page.name = p.name;
        page.rows = p.rows;
        page.cols = p.cols;
        page.buttons.resize(size_t(p.rows * p.cols));
        for (const auto &b : buttons) {
            if (b.page != p.id || b.slot < 0 || b.slot >= int(page.buttons.size()))
                continue;
            SfxButton &dst = page.buttons[size_t(b.slot)];
            dst.label = b.label;
            dst.icon = b.icon;
            dst.color = b.color;
            dst.path = b.path;
            dst.hotkey = b.hotkey;
            dst.duckMusic = b.duckMusic;
            dst.stopOthers = b.stopOthers;
            dst.loop = b.loop;
        }
        out.push_back(std::move(page));
    }
    setPages(std::move(out));
    return true;
}

bool SfxBoard::save(Library &lib) const
{
    std::vector<SfxPageRecord> pages;
    std::vector<SfxButtonRecord> buttons;
    for (size_t i = 0; i < m_pages.size(); ++i) {
        SfxPageRecord p;
        p.id = -int64_t(i) - 1;
        p.position = int(i);
        p.name = m_pages[i].name;
        p.rows = m_pages[i].rows;
        p.cols = m_pages[i].cols;
        pages.push_back(p);
        for (size_t s = 0; s < m_pages[i].buttons.size(); ++s) {
            const SfxButton &b = m_pages[i].buttons[s];
            if (b.isEmpty() && b.label.isEmpty())
                continue;
            SfxButtonRecord r;
            r.page = p.id;
            r.slot = int(s);
            r.label = b.label;
            r.icon = b.icon;
            r.color = b.color;
            r.path = b.path;
            r.hotkey = b.hotkey;
            r.duckMusic = b.duckMusic;
            r.stopOthers = b.stopOthers;
            r.loop = b.loop;
            buttons.push_back(r);
        }
    }
    return lib.saveSfxBoard(pages, buttons);
}

bool SfxBoard::exportBrfx(const QString &file, QString *error) const
{
    const QString dir = QFileInfo(file).absolutePath();
    QJsonArray pages;
    for (const auto &p : m_pages) {
        QJsonArray buttons;
        for (size_t s = 0; s < p.buttons.size(); ++s) {
            const SfxButton &b = p.buttons[s];
            if (b.isEmpty() && b.label.isEmpty())
                continue;
            QJsonObject o{{"slot", int(s)},
                          {"label", b.label},
                          {"icon", b.icon},
                          {"path", playlist::pathForList(b.path, dir)},
                          {"duck_music", b.duckMusic},
                          {"stop_others", b.stopOthers},
                          {"loop", b.loop}};
            if (!b.color.isEmpty())
                o[QStringLiteral("color")] = b.color;
            if (!b.hotkey.isEmpty())
                o[QStringLiteral("hotkey")] = b.hotkey;
            buttons.append(o);
        }
        pages.append(QJsonObject{{"name", p.name}, {"rows", p.rows}, {"cols", p.cols}, {"buttons", buttons}});
    }
    QJsonObject root{{"format", "brfx"}, {"version", 1}, {"pages", pages}};
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson());
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

bool SfxBoard::importBrfx(const QString &file, QString *error)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &perr);
    if (perr.error != QJsonParseError::NoError) {
        if (error)
            *error = perr.errorString();
        return false;
    }
    const QString dir = QFileInfo(file).absolutePath();
    std::vector<SfxPage> pages;
    for (const QJsonValue &pv : doc.object().value(QStringLiteral("pages")).toArray()) {
        const QJsonObject po = pv.toObject();
        SfxPage p;
        p.name = po.value(QStringLiteral("name")).toString();
        p.rows = std::clamp(po.value(QStringLiteral("rows")).toInt(3), 2, 6);
        p.cols = std::clamp(po.value(QStringLiteral("cols")).toInt(4), 2, 8);
        p.buttons.resize(size_t(p.rows * p.cols));
        for (const QJsonValue &bv : po.value(QStringLiteral("buttons")).toArray()) {
            const QJsonObject bo = bv.toObject();
            const int slot = bo.value(QStringLiteral("slot")).toInt(-1);
            if (slot < 0 || slot >= int(p.buttons.size()))
                continue;
            SfxButton &b = p.buttons[size_t(slot)];
            b.label = bo.value(QStringLiteral("label")).toString().left(kLabelMax);
            b.icon = bo.value(QStringLiteral("icon")).toString();
            b.color = bo.value(QStringLiteral("color")).toString();
            b.hotkey = bo.value(QStringLiteral("hotkey")).toString();
            QString path = bo.value(QStringLiteral("path")).toString();
            if (QDir::isRelativePath(path))
                path = QDir(dir).absoluteFilePath(path);
            b.path = QDir::cleanPath(path);
            b.duckMusic = bo.value(QStringLiteral("duck_music")).toBool();
            b.stopOthers = bo.value(QStringLiteral("stop_others")).toBool();
            b.loop = bo.value(QStringLiteral("loop")).toBool();
        }
        pages.push_back(std::move(p));
    }
    setPages(std::move(pages));
    return true;
}

} // namespace brs
