// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/ScriptHost.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>

#include "app/Station.h"

namespace brs {

using pal::Interpreter;
using pal::ScriptContext;
using pal::ScriptError;
using pal::Value;

namespace {


// Constantes do PAL (seção 11.3).
constexpr int64_t kIpTop = 0;
constexpr int64_t kIpBottom = -1;

enum class Role { P1, P2, Auto, Other, Active, Queued };

class HostObject : public pal::Object {
public:
    HostObject(ScriptHost &h, Station &st, ScriptContext &ctx) : m_h(h), m_st(st), m_ctx(ctx) {}

protected:
    // Roda na thread principal; as contagens das esperas saem atualizadas com o que o script mexeu.
    Value onMain(Interpreter &in, std::function<Value()> fn)
    {
        ScriptHost *h = &m_h;
        return m_ctx.onMain(in, [h, fn = std::move(fn)] {
            Value v = fn();
            h->refreshCounts();
            return v;
        });
    }
    // Erro com a posição do script (pode ser lançado na thread principal).
    static ScriptError err(Interpreter &in, const QString &m) { return ScriptError{in.position(), m}; }

    ScriptHost &m_h;
    Station &m_st;
    ScriptContext &m_ctx;
};

int resolveRole(Station &st, Role r)
{
    const int a = st.autoDjPlayer();
    switch (r) {
    case Role::P1: return 0;
    case Role::P2: return 1;
    case Role::Auto: return a;
    case Role::Other: return 1 - a;
    case Role::Active:
    case Role::Queued: {
        int act = a;
        if (!st.player(a).isPlaying() && st.player(1 - a).isPlaying())
            act = 1 - a;
        return r == Role::Active ? act : 1 - act;
    }
    }
    return 0;
}

// ---- Faixa (CurTrack, Queue[i]) ----
class TrackObj final : public pal::Object {
public:
    explicit TrackObj(const QueueEntry &e)
        : m_title(e.title), m_artist(e.artist), m_album(e.album), m_path(e.path), m_category(e.category),
          m_duration(e.playMs()), m_id(e.trackId)
    {
    }
    QString className() const override { return QStringLiteral("Track"); }
    bool member(Interpreter &, const QString &k, const std::vector<Value> *, Value &out) override
    {
        if (k == QLatin1String("title"))
            out = Value::string(m_title);
        else if (k == QLatin1String("artist"))
            out = Value::string(m_artist);
        else if (k == QLatin1String("album"))
            out = Value::string(m_album);
        else if (k == QLatin1String("filename") || k == QLatin1String("path"))
            out = Value::string(m_path);
        else if (k == QLatin1String("category"))
            out = Value::string(m_category);
        else if (k == QLatin1String("duration"))
            out = Value::integer(m_duration);
        else if (k == QLatin1String("id") || k == QLatin1String("songid"))
            out = Value::integer(m_id);
        else
            return false;
        return true;
    }

private:
    QString m_title, m_artist, m_album, m_path, m_category;
    int64_t m_duration;
    int64_t m_id;
};

// ---- Fila ----
class QueueObj final : public HostObject {
public:
    QueueObj(ScriptHost &h, Station &st, ScriptContext &ctx, Role r) : HostObject(h, st, ctx), m_role(r) {}
    QString className() const override { return QStringLiteral("Queue"); }

    static int row(const std::vector<Value> &a, size_t i)
    {
        if (a.size() <= i)
            return -1;
        const int64_t p = a[i].toInt();
        return p == kIpBottom ? -1 : int(std::max<int64_t>(0, p));
    }

    bool member(Interpreter &in, const QString &k, const std::vector<Value> *args, Value &out) override
    {
        static const std::vector<Value> none;
        const std::vector<Value> &a = args ? *args : none;
        const Role role = m_role;
        Station &st = m_st;
        if (k == QLatin1String("count")) {
            out = onMain(in, [&st, role] {
                return Value::integer(st.player(resolveRole(st, role)).pendingTracks());
            });
        } else if (k == QLatin1String("clear")) {
            onMain(in, [&st, role] {
                st.player(resolveRole(st, role)).clear(true);
                return Value();
            });
        } else if (k == QLatin1String("shuffle")) {
            onMain(in, [&st, role] {
                st.player(resolveRole(st, role)).shuffle(uint32_t(QDateTime::currentMSecsSinceEpoch()));
                return Value();
            });
        } else if (k == QLatin1String("addfile")) {
            in.needArgs(args, 1, 2, QStringLiteral("Queue.AddFile"));
            const QString path = a[0].toString();
            const int r = row(a, 1);
            out = onMain(in, [&st, role, path, r] {
                return Value::boolean(st.dropOnQueue(resolveRole(st, role), {path}, r, DropImportMode::Transient).added > 0);
            });
        } else if (k == QLatin1String("addtrack")) {
            in.needArgs(args, 1, 2, QStringLiteral("Queue.AddTrack"));
            const int64_t id = a[0].toInt();
            const int r = row(a, 1);
            out = onMain(in, [&st, role, id, r] { return Value::boolean(st.enqueueTracks(resolveRole(st, role), {id}, r) > 0); });
        } else if (k == QLatin1String("delete")) {
            in.needArgs(args, 1, 1, QStringLiteral("Queue.Delete"));
            const int64_t i = a[0].toInt();
            out = onMain(in, [&st, role, i] {
                QueueManager &q = st.player(resolveRole(st, role));
                if (i < 0 || i >= int64_t(q.entries().size()))
                    return Value::boolean(false);
                return Value::boolean(q.remove(q.entries()[size_t(i)].id));
            });
        } else if (k == QLatin1String("duration")) {
            out = onMain(in, [&st, role] {
                int64_t ms = 0;
                for (const QueueEntry &e : st.player(resolveRole(st, role)).entries())
                    if (!e.isSeparator())
                        ms += std::max<int64_t>(0, e.playMs());
                return Value::integer(ms);
            });
        } else if (k == QLatin1String("loadplaylist")) {
            in.needArgs(args, 1, 2, QStringLiteral("Queue.LoadPlaylist"));
            const QString path = a[0].toString();
            const bool replace = a.size() > 1 && a[1].toBool();
            out = onMain(in, [&st, role, path, replace] {
                return Value::boolean(st.openPlaylist(resolveRole(st, role), path, replace));
            });
        } else if (k == QLatin1String("saveplaylist")) {
            in.needArgs(args, 1, 1, QStringLiteral("Queue.SavePlaylist"));
            const QString path = a[0].toString();
            out = onMain(in, [&st, role, path] { return Value::boolean(st.savePlaylist(resolveRole(st, role), path)); });
        } else if (k == QLatin1String("item")) {
            in.needArgs(args, 1, 1, QStringLiteral("Queue.Item"));
            return index(in, a[0], out);
        } else {
            return false;
        }
        return true;
    }

    bool index(Interpreter &in, const Value &i, Value &out) override
    {
        Station &st = m_st;
        const Role role = m_role;
        const int64_t n = i.toInt();
        out = onMain(in, [&st, role, n] {
            const auto &e = st.player(resolveRole(st, role)).entries();
            if (n < 0 || n >= int64_t(e.size()))
                return Value();
            return Value::object(std::make_shared<TrackObj>(e[size_t(n)]));
        });
        return true;
    }

private:
    Role m_role;
};

// ---- Player ----
class PlayerObj final : public HostObject {
public:
    PlayerObj(ScriptHost &h, Station &st, ScriptContext &ctx, Role r) : HostObject(h, st, ctx), m_role(r) {}
    QString className() const override { return QStringLiteral("Player"); }

    bool member(Interpreter &in, const QString &k, const std::vector<Value> *, Value &out) override
    {
        Station &st = m_st;
        const Role role = m_role;
        auto act = [&](std::function<void(QueueManager &)> fn) {
            onMain(in, [&st, role, fn] {
                fn(st.player(resolveRole(st, role)));
                return Value();
            });
        };
        if (k == QLatin1String("play"))
            act([](QueueManager &q) { q.play(); });
        else if (k == QLatin1String("stop"))
            act([](QueueManager &q) { q.stop(); });
        else if (k == QLatin1String("pause"))
            act([](QueueManager &q) { q.pause(); });
        else if (k == QLatin1String("fadetonext") || k == QLatin1String("next"))
            act([](QueueManager &q) { q.next(); });
        else if (k == QLatin1String("volume"))
            out = onMain(in, [&st, role] { return Value::integer(std::lround(st.fader(Source(resolveRole(st, role))) * 100.0)); });
        else if (k == QLatin1String("output"))
            out = onMain(in, [&st, role] { return Value::string(st.playerConfig(resolveRole(st, role)).output); });
        else if (k == QLatin1String("loopmode"))
            out = onMain(in, [&st, role] { return Value::integer(int(st.playerConfig(resolveRole(st, role)).loop)); });
        else if (k == QLatin1String("isplaying") || k == QLatin1String("playing"))
            out = onMain(in, [&st, role] { return Value::boolean(st.player(resolveRole(st, role)).isPlaying()); });
        else if (k == QLatin1String("remaining"))
            out = onMain(in, [&st, role] { return Value::integer(std::max<int64_t>(0, st.remainingMs(resolveRole(st, role)))); });
        else if (k == QLatin1String("index"))
            out = onMain(in, [&st, role] { return Value::integer(resolveRole(st, role) + 1); });
        else if (k == QLatin1String("curtrack"))
            out = onMain(in, [&st, role] {
                const QueueManager &q = st.player(resolveRole(st, role));
                return q.current() && q.isPlaying() ? Value::object(std::make_shared<TrackObj>(*q.current())) : Value();
            });
        else if (k == QLatin1String("queue"))
            out = Value::object(std::make_shared<QueueObj>(m_h, m_st, m_ctx, m_role));
        else
            return false;
        return true;
    }

    bool assign(Interpreter &in, const QString &k, const Value &v) override
    {
        Station &st = m_st;
        const Role role = m_role;
        if (k == QLatin1String("volume")) {
            const double g = std::clamp(v.toFloat(), 0.0, 100.0) / 100.0;
            onMain(in, [&st, role, g] {
                st.setFader(Source(resolveRole(st, role)), g);
                return Value();
            });
        } else if (k == QLatin1String("output")) {
            const QString out = v.toString();
            const ScriptError bad = err(in, QCoreApplication::translate("brs::pal", "invalid output '%1'").arg(out));
            onMain(in, [&st, role, out, bad] {
                QString o = out;
                if (o.startsWith(QLatin1String("monitor#"))) {
                    const int n = o.mid(8).toInt();
                    QList<AudioDevice> mons;
                    for (const AudioDevice &d : st.devices())
                        if (d.id != st.mainDevice())
                            mons << d;
                    if (n < 1 || n > mons.size())
                        throw bad;
                    o = QStringLiteral("monitor:") + mons[n - 1].id;
                }
                // O script é uma ação deliberada: não pede confirmação para pôr no ar.
                if (st.setPlayerOutput(resolveRole(st, role), o, true) == Station::OutputResult::Invalid)
                    throw bad;
                return Value();
            });
        } else if (k == QLatin1String("loopmode")) {
            const int64_t m = v.toInt();
            if (m < 0 || m > 2)
                in.error(QCoreApplication::translate("brs::pal", "LoopMode goes from 0 to 2"));
            onMain(in, [&st, role, m] {
                st.setLoopMode(resolveRole(st, role), LoopMode(m));
                return Value();
            });
        } else {
            return false;
        }
        return true;
    }

private:
    Role m_role;
};

// ---- Cat['nome'] ----
class CatObj final : public HostObject {
public:
    CatObj(ScriptHost &h, Station &st, ScriptContext &ctx, QString name) : HostObject(h, st, ctx), m_name(std::move(name)) {}
    QString className() const override { return QStringLiteral("Category"); }

    bool member(Interpreter &in, const QString &k, const std::vector<Value> *args, Value &out) override
    {
        Station &st = m_st;
        const QString name = m_name;
        const ScriptError missing = err(in, QCoreApplication::translate("brs::pal", "category not found: '%1'").arg(name));
        auto catId = [&st, name, missing] {
            for (const CategoryRecord &c : st.library().categories())
                if (c.name.compare(name, Qt::CaseInsensitive) == 0)
                    return c.id;
            throw missing;
        };
        if (k == QLatin1String("count")) {
            out = onMain(in, [&st, catId] { return Value::integer(int64_t(st.library().tracksInCategory(catId()).size())); });
            return true;
        }
        if (k == QLatin1String("queuetop") || k == QLatin1String("queuebottom")) {
            in.needArgs(args, 0, 2, QStringLiteral("Cat.QueueTop"));
            const SelectionMethod method = args && !args->empty() ? SelectionMethod(std::clamp<int64_t>((*args)[0].toInt(), 0, 4))
                                                                  : SelectionMethod::LeastRecentlyPlayed;
            const bool enforce = !args || args->size() < 2 || (*args)[1].toBool();
            const bool top = k == QLatin1String("queuetop");
            out = onMain(in, [&st, catId, method, enforce, top] {
                return Value::boolean(st.queueFromCategory(st.autoDjPlayer(), catId(), method, enforce, top));
            });
            return true;
        }
        return false;
    }

private:
    QString m_name;
};

class CatCollection final : public HostObject {
public:
    using HostObject::HostObject;
    QString className() const override { return QStringLiteral("Cat"); }
    bool member(Interpreter &, const QString &, const std::vector<Value> *, Value &) override { return false; }
    bool index(Interpreter &, const Value &i, Value &out) override
    {
        out = Value::object(std::make_shared<CatObj>(m_h, m_st, m_ctx, i.toString()));
        return true;
    }
};

// ---- Mixer ----
class MixerObj final : public HostObject {
public:
    using HostObject::HostObject;
    QString className() const override { return QStringLiteral("Mixer"); }
    bool member(Interpreter &in, const QString &k, const std::vector<Value> *args, Value &out) override
    {
        Station &st = m_st;
        if (k == QLatin1String("crossfader")) {
            out = onMain(in, [&st] { return Value::number(st.crossfader()); });
        } else if (k == QLatin1String("crossfadeto")) {
            in.needArgs(args, 1, 2, QStringLiteral("Mixer.CrossfadeTo"));
            const float pos = float(std::clamp((*args)[0].toFloat(), -1.0, 1.0));
            const int ms = args->size() > 1 ? int(std::max<int64_t>(0, (*args)[1].toInt())) : 0;
            onMain(in, [&st, pos, ms] {
                st.setCrossfader(pos, ms);
                return Value();
            });
        } else if (k == QLatin1String("master")) {
            out = onMain(in, [&st] { return Value::integer(std::lround(st.master() * 100.0)); });
        } else if (k == QLatin1String("mic")) {
            out = onMain(in, [&st] { return Value::integer(std::lround(st.fader(Source::Mic) * 100.0)); });
        } else {
            return false;
        }
        return true;
    }
    bool assign(Interpreter &in, const QString &k, const Value &v) override
    {
        Station &st = m_st;
        if (k == QLatin1String("crossfader")) {
            const float x = float(std::clamp(v.toFloat(), -1.0, 1.0));
            onMain(in, [&st, x] {
                st.setCrossfader(x, 0);
                return Value();
            });
        } else if (k == QLatin1String("master") || k == QLatin1String("mic")) {
            const double g = std::clamp(v.toFloat(), 0.0, 100.0) / 100.0;
            const bool master = k == QLatin1String("master");
            onMain(in, [&st, g, master] {
                if (master)
                    st.setMaster(g);
                else
                    st.setFader(Source::Mic, g);
                return Value();
            });
        } else {
            return false;
        }
        return true;
    }
};

// ---- Encoders ----
class EncoderObj final : public HostObject {
public:
    EncoderObj(ScriptHost &h, Station &st, ScriptContext &ctx, int64_t id) : HostObject(h, st, ctx), m_id(id) {}
    QString className() const override { return QStringLiteral("Encoder"); }
    bool member(Interpreter &in, const QString &k, const std::vector<Value> *, Value &out) override
    {
        Station &st = m_st;
        const int64_t id = m_id;
        if (k == QLatin1String("start"))
            out = onMain(in, [&st, id] { return Value::boolean(st.startEncoder(id)); });
        else if (k == QLatin1String("stop"))
            onMain(in, [&st, id] {
                st.stopEncoder(id);
                return Value();
            });
        else if (k == QLatin1String("connected"))
            out = onMain(in, [&st, id] {
                return Value::boolean(st.encoderRunning(id) && st.encoderStats(id).state == StreamOutput::State::Connected);
            });
        else if (k == QLatin1String("running"))
            out = onMain(in, [&st, id] { return Value::boolean(st.encoderRunning(id)); });
        else if (k == QLatin1String("name"))
            out = onMain(in, [&st, id] {
                for (const EncoderConfig &e : st.encoders())
                    if (e.id == id)
                        return Value::string(e.name);
                return Value::string(QString());
            });
        else
            return false;
        return true;
    }

private:
    int64_t m_id;
};

class EncodersObj final : public HostObject {
public:
    using HostObject::HostObject;
    QString className() const override { return QStringLiteral("Encoders"); }
    bool member(Interpreter &in, const QString &k, const std::vector<Value> *, Value &out) override
    {
        Station &st = m_st;
        if (k == QLatin1String("startall"))
            out = onMain(in, [&st] { return Value::integer(st.startAllEncoders()); });
        else if (k == QLatin1String("stopall"))
            onMain(in, [&st] {
                st.stopAllEncoders();
                return Value();
            });
        else if (k == QLatin1String("count"))
            out = onMain(in, [&st] { return Value::integer(int64_t(st.encoders().size())); });
        else
            return false;
        return true;
    }
    bool index(Interpreter &in, const Value &i, Value &out) override
    {
        Station &st = m_st;
        const int64_t n = i.toInt();
        const ScriptError bad = err(in, QCoreApplication::translate("brs::pal", "there is no encoder %1").arg(n));
        const int64_t id = onMain(in, [&st, n, bad] {
                               const auto list = st.encoders();
                               if (n < 0 || n >= int64_t(list.size()))
                                   throw bad;
                               return Value::integer(list[size_t(n)].id);
                           }).toInt();
        out = Value::object(std::make_shared<EncoderObj>(m_h, m_st, m_ctx, id));
        return true;
    }
};

// ---- AutoDJ ----
class AutoDjObj final : public HostObject {
public:
    using HostObject::HostObject;
    QString className() const override { return QStringLiteral("AutoDJ"); }
    bool member(Interpreter &in, const QString &k, const std::vector<Value> *, Value &out) override
    {
        if (k != QLatin1String("enabled"))
            return false;
        Station &st = m_st;
        out = onMain(in, [&st] { return Value::boolean(st.autoDjEnabled()); });
        return true;
    }
    bool assign(Interpreter &in, const QString &k, const Value &v) override
    {
        if (k != QLatin1String("enabled"))
            return false;
        Station &st = m_st;
        const bool on = v.toBool();
        onMain(in, [&st, on] {
            st.setAutoDjEnabled(on);
            return Value();
        });
        return true;
    }
};

// Próximo instante que casa com 'HH:MM:SS' (XX = qualquer), depois de `now`.
QDateTime nextMatch(const QString &pattern, const QDateTime &now, bool *ok)
{
    const QStringList parts = pattern.trimmed().split(QLatin1Char(':'));
    *ok = parts.size() == 3;
    if (!*ok)
        return {};
    int want[3];
    for (int i = 0; i < 3; ++i) {
        const QString p = parts[i].trimmed();
        if (p.compare(QLatin1String("xx"), Qt::CaseInsensitive) == 0) {
            want[i] = -1;
        } else {
            bool good = false;
            want[i] = p.toInt(&good);
            if (!good || want[i] < 0 || want[i] > (i == 0 ? 23 : 59)) {
                *ok = false;
                return {};
            }
        }
    }
    QDateTime base(now.date(), QTime(now.time().hour(), 0));
    for (int h = 0; h < 48; ++h) {
        const QDateTime hour = base.addSecs(qint64(h) * 3600);
        if (want[0] >= 0 && hour.time().hour() != want[0])
            continue;
        for (int m = 0; m < 60; ++m) {
            if (want[1] >= 0 && m != want[1])
                continue;
            for (int s = 0; s < 60; ++s) {
                if (want[2] >= 0 && s != want[2])
                    continue;
                const QDateTime c = hour.addSecs(m * 60 + s);
                if (c > now)
                    return c;
            }
        }
    }
    *ok = false;
    return {};
}

// ---- PAL ----
class PalObj final : public HostObject {
public:
    using HostObject::HostObject;
    QString className() const override { return QStringLiteral("PAL"); }
    bool member(Interpreter &in, const QString &k, const std::vector<Value> *args, Value &out) override
    {
        ScriptHost &h = m_h;
        if (k == QLatin1String("waitfortime")) {
            in.needArgs(args, 1, 1, QStringLiteral("PAL.WaitForTime"));
            const Value &v = (*args)[0];
            const QDateTime now = QDateTime::currentDateTime();
            QDateTime target;
            if (v.isString()) {
                QString s = v.toString().trimmed();
                bool ok = false;
                if (s.startsWith(QLatin1Char('+'))) { // relativo: '+00:05:00'
                    const QTime d = QTime::fromString(s.mid(1), QStringLiteral("HH:mm:ss"));
                    ok = d.isValid();
                    target = now.addMSecs(d.msecsSinceStartOfDay());
                } else {
                    target = nextMatch(s, now, &ok);
                }
                if (!ok)
                    in.error(QCoreApplication::translate("brs::pal", "invalid time '%1' (use HH:MM:SS, XX:00:00 or +00:05:00)").arg(v.toString()));
            } else {
                const double d = v.toFloat();
                if (d >= 0 && d < 1.0) { // só a hora: a próxima vez que ela chegar
                    target = QDateTime(now.date(), QTime(0, 0)).addMSecs(qint64(std::llround(d * 86400000.0)));
                    if (target <= now)
                        target = target.addDays(1);
                } else {
                    target = v.toDateTime();
                }
            }
            m_ctx.waitUntil(in, [target] { return QDateTime::currentDateTime() >= target; });
        } else if (k == QLatin1String("waitforplaycount")) {
            in.needArgs(args, 1, 1, QStringLiteral("PAL.WaitForPlayCount"));
            const int64_t until = h.playCount() + std::max<int64_t>(0, (*args)[0].toInt());
            m_ctx.waitUntil(in, [&h, until] { return h.playCount() >= until; });
        } else if (k == QLatin1String("waitforqueue")) {
            in.needArgs(args, 1, 1, QStringLiteral("PAL.WaitForQueue"));
            const int64_t n = (*args)[0].toInt();
            m_ctx.waitUntil(in, [&h, n] { return h.queueCount(h.autoPlayer()) <= n; });
        } else if (k == QLatin1String("loop")) {
            out = Value::boolean(m_ctx.loop());
        } else if (k == QLatin1String("lockexecution")) {
            m_ctx.setLocked(true);
        } else if (k == QLatin1String("unlockexecution")) {
            m_ctx.setLocked(false);
        } else {
            return false;
        }
        return true;
    }
    bool assign(Interpreter &, const QString &k, const Value &v) override
    {
        if (k != QLatin1String("loop"))
            return false;
        m_ctx.setLoop(v.toBool());
        return true;
    }
};

} // namespace

ScriptHost::ScriptHost(Station &station, QObject *parent)
    : QObject(parent), m_station(station), m_rt(std::make_unique<pal::PalRuntime>())
{
    m_rt->setResolver([this](Interpreter &in, ScriptContext &ctx, const QString &key, const std::vector<Value> *args, Value &out) {
        return resolve(in, ctx, key, args, out);
    });
    connect(m_rt.get(), &pal::PalRuntime::output, this, [this](int id, const QString &line) {
        Q_EMIT output(m_runName.count(id) ? m_runName[id] : QString(), line);
    });
    connect(m_rt.get(), &pal::PalRuntime::stateChanged, this, [this](int id, pal::PalRuntime::State s, const QString &msg) {
        int64_t scriptId = -1;
        for (const auto &[sid, rid] : m_runOfScript)
            if (rid == id)
                scriptId = sid;
        const QString name = m_runName.count(id) ? m_runName[id] : QString();
        if (s == pal::PalRuntime::State::Error) {
            Q_EMIT output(name, QCoreApplication::translate("brs::pal", "error at line %1").arg(msg));
            Q_EMIT m_station.message(QStringLiteral("error"), QCoreApplication::translate("brs::pal", "Script \"%1\": %2").arg(name, msg));
        }
        Q_EMIT scriptStateChanged(scriptId, s, msg);
    });
    connect(&station, &Station::trackStarted, this, [this](int p, const QueueEntry &) {
        if (p == m_station.autoDjPlayer())
            ++m_playCount;
        refreshCounts();
    });
    connect(&station, &Station::queueChanged, this, &ScriptHost::refreshCounts);
    connect(&station, &Station::autoDjChanged, this, &ScriptHost::refreshCounts);
    auto *t = new QTimer(this);
    t->setInterval(500);
    connect(t, &QTimer::timeout, this, &ScriptHost::refreshCounts);
    t->start();
    refreshCounts();
}

ScriptHost::~ScriptHost()
{
    // Para tudo antes da estação sumir (as corrotinas chamam a thread principal).
    m_rt.reset();
}

void ScriptHost::refreshCounts()
{
    m_autoPlayer = m_station.autoDjPlayer();
    for (int p = 0; p < 2; ++p)
        m_queueCount[size_t(p)] = m_station.player(p).pendingTracks();
}

QString ScriptHost::scriptsDir() const { return m_station.paths().dataDir + QStringLiteral("/scripts"); }

std::vector<ScriptHost::Record> ScriptHost::scripts() const { return m_station.library().scripts(); }

int64_t ScriptHost::save(Record &r) { return m_station.library().saveScript(r); }

bool ScriptHost::remove(int64_t id)
{
    stop(id);
    return m_station.library().removeScript(id);
}

int ScriptHost::runSource(const QString &name, const QString &source, QString *error)
{
    ScriptError e;
    const int id = m_rt->start(name, source, &e);
    if (!id) {
        const QString msg = QStringLiteral("%1:%2 %3").arg(e.pos.line).arg(e.pos.col).arg(e.message);
        if (error)
            *error = msg;
        Q_EMIT output(name, QCoreApplication::translate("brs::pal", "error at line %1").arg(msg));
        return 0;
    }
    m_runName[id] = name;
    return id;
}

int ScriptHost::runFile(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QCoreApplication::translate("brs::pal", "cannot open %1").arg(path);
        return 0;
    }
    return runSource(QFileInfo(path).completeBaseName(), QString::fromUtf8(f.readAll()), error);
}

int ScriptHost::run(int64_t scriptId, QString *error)
{
    for (const Record &r : scripts())
        if (r.id == scriptId) {
            stop(scriptId);
            const int id = runFile(r.path, error);
            if (id) {
                m_runName[id] = r.name;
                m_runOfScript[scriptId] = id;
            }
            return id;
        }
    if (error)
        *error = QCoreApplication::translate("brs::pal", "script not found");
    return 0;
}

void ScriptHost::stop(int64_t scriptId)
{
    auto it = m_runOfScript.find(scriptId);
    if (it != m_runOfScript.end())
        m_rt->stop(it->second);
}

int ScriptHost::runId(int64_t scriptId) const
{
    auto it = m_runOfScript.find(scriptId);
    return it == m_runOfScript.end() ? 0 : it->second;
}

bool ScriptHost::running(int64_t scriptId) const
{
    const int id = runId(scriptId);
    if (!id)
        return false;
    const auto s = m_rt->state(id);
    return s == pal::PalRuntime::State::Running || s == pal::PalRuntime::State::Waiting;
}

void ScriptHost::startAutostart()
{
    for (const Record &r : scripts())
        if (r.autostart) {
            QString err;
            if (!run(r.id, &err))
                Q_EMIT m_station.message(QStringLiteral("error"), QCoreApplication::translate("brs::pal", "Script \"%1\": %2").arg(r.name, err));
        }
}

bool ScriptHost::resolve(Interpreter &in, ScriptContext &ctx, const QString &key, const std::vector<Value> *args, Value &out)
{
    auto obj = [&](std::shared_ptr<pal::Object> o) {
        out = Value::object(std::move(o));
        return true;
    };
    auto player = [&](Role r) { return obj(std::make_shared<PlayerObj>(*this, m_station, ctx, r)); };
    if (key == QLatin1String("pal"))
        return obj(std::make_shared<PalObj>(*this, m_station, ctx));
    if (key == QLatin1String("player1"))
        return player(Role::P1);
    if (key == QLatin1String("player2"))
        return player(Role::P2);
    if (key == QLatin1String("autoplayer"))
        return player(Role::Auto);
    if (key == QLatin1String("otherplayer"))
        return player(Role::Other);
    if (key == QLatin1String("activeplayer"))
        return player(Role::Active);
    if (key == QLatin1String("queuedplayer"))
        return player(Role::Queued);
    if (key == QLatin1String("queue"))
        return obj(std::make_shared<QueueObj>(*this, m_station, ctx, Role::Auto));
    if (key == QLatin1String("cat"))
        return obj(std::make_shared<CatCollection>(*this, m_station, ctx));
    if (key == QLatin1String("mixer"))
        return obj(std::make_shared<MixerObj>(*this, m_station, ctx));
    if (key == QLatin1String("encoders"))
        return obj(std::make_shared<EncodersObj>(*this, m_station, ctx));
    if (key == QLatin1String("autodj"))
        return obj(std::make_shared<AutoDjObj>(*this, m_station, ctx));
    // Constantes (seção 11.3).
    static const std::map<QString, int64_t> ints = {
        {QStringLiteral("iptop"), kIpTop},       {QStringLiteral("ipbottom"), kIpBottom},
        {QStringLiteral("smrandom"), 0},         {QStringLiteral("smlrp"), 1},
        {QStringLiteral("smlemminglogic"), 1},   {QStringLiteral("smweighted"), 2},
        {QStringLiteral("smorder"), 3},          {QStringLiteral("smqueue"), 4},
        {QStringLiteral("lmoff"), 0},            {QStringLiteral("lmtrack"), 1},
        {QStringLiteral("lmqueue"), 2},
    };
    if (auto it = ints.find(key); it != ints.end()) {
        out = Value::integer(it->second);
        return true;
    }
    if (key == QLatin1String("enforcerules") || key == QLatin1String("norules")) {
        out = Value::boolean(key == QLatin1String("enforcerules"));
        return true;
    }
    static const std::map<QString, QString> outs = {
        {QStringLiteral("opmain"), QStringLiteral("main")},
        {QStringLiteral("opmainstream"), QStringLiteral("main_stream")},
        {QStringLiteral("opstream"), QStringLiteral("stream")},
        {QStringLiteral("opnone"), QStringLiteral("none")},
    };
    if (auto it = outs.find(key); it != outs.end()) {
        out = Value::string(it->second);
        return true;
    }
    if (key == QLatin1String("opmonitor")) {
        in.needArgs(args, 1, 1, QStringLiteral("opMonitor"));
        out = Value::string(QStringLiteral("monitor#%1").arg((*args)[0].toInt()));
        return true;
    }
    return false;
}

} // namespace brs
