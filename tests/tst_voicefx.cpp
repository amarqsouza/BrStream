// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Fase 1, motor: microfone independente, ducking por fonte, vinhetas sobre a
// música, pré-escuta "Ouvir", preview fora do ar, ganho por faixa e passagem
// entre players com fade.
#include <QtTest>

#include <memory>
#include <vector>

#include "TestUtil.h"
#include "decode/TrackStream.h"
#include "engine/AudioBackend.h"
#include "engine/AudioEngine.h"

using namespace brs;
using namespace brs::test;

namespace {

constexpr int kRate = 48000;
constexpr int kPeriod = 480;

// Motor chamado direto, com entradas de mic e saídas de monitor.
struct Rig {
    AudioEngine engine;
    std::vector<std::unique_ptr<TrackStream>> streams;
    std::vector<float> micBuf = std::vector<float>(kPeriod, 0.0f);
    std::vector<float> outs = std::vector<float>(size_t(kPeriod) * 6, 0.0f);
    std::vector<EngineEvent> events;
    float micLevel = 0.0f;

    Rig() { engine.prepare(kRate, kPeriod); }

    void post(Command c) { QVERIFY(engine.post(c)); }
    void cmd(CommandType t, int player = 0)
    {
        Command c;
        c.type = t;
        c.player = uint8_t(player);
        post(c);
    }
    TrackStream *load(int player, float value, int64_t ms, float gain = 0.0f)
    {
        auto ts = std::make_unique<TrackStream>(constTrack(value, ms)(), kRate, 15.0);
        ts->start();
        ts->waitPrebuffer(2.0, 5000);
        Command c;
        c.type = CommandType::LoadDeck;
        c.player = uint8_t(player);
        c.stream = ts.get();
        c.token = streams.size() + 1;
        c.a = ms * kRate / 1000;
        c.value = gain;
        post(c);
        streams.push_back(std::move(ts));
        return streams.back().get();
    }
    void run(int cycles)
    {
        for (int k = 0; k < cycles; ++k) {
            for (auto &v : micBuf)
                v = micLevel;
            AudioEngine::Io io;
            io.nframes = kPeriod;
            io.micL = micBuf.data();
            io.streamL = outs.data();
            io.streamR = outs.data() + kPeriod;
            io.mainL = outs.data() + 2 * kPeriod;
            io.mainR = outs.data() + 3 * kPeriod;
            io.monL[0] = outs.data() + 4 * kPeriod;
            io.monR[0] = outs.data() + 5 * kPeriod;
            engine.process(io);
            EngineEvent ev;
            while (engine.pollEvent(ev))
                events.push_back(ev);
        }
        engine.updateSnapshot();
    }
    float stream() const { return outs[kPeriod - 1]; }
    float mainOut() const { return outs[3 * kPeriod - 1]; }
    float monitor() const { return outs[5 * kPeriod - 1]; }
    const EngineSnapshot &snap() const { return engine.snapshot(); }
    void setOutput(Source s, OutputMode m, int mon = -1)
    {
        Command c;
        c.type = CommandType::SetOutput;
        c.source = uint8_t(s);
        c.mode = uint8_t(m);
        c.monitor = int8_t(mon);
        post(c);
    }
    void micOpen(bool on)
    {
        Command c;
        c.type = CommandType::SetMicOpen;
        c.flag = on;
        post(c);
    }
    int count(EventType t) const
    {
        int n = 0;
        for (const auto &e : events)
            n += e.type == t;
        return n;
    }
};

bool near(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) < tol; }

} // namespace

class TestVoiceFx : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { TrackStream::setPollIntervalMicros(200); }

    // Aceite do microfone (5.6/5.6.1): ducking por fonte sem mexer nos faders;
    // fader e ganho do mic não alteram os players, e vice-versa.
    void micDuckingPerSource()
    {
        Rig r;
        r.load(0, 0.4f, 20000);
        r.load(1, 0.2f, 20000);
        r.cmd(CommandType::Play, 0);
        r.cmd(CommandType::Play, 1);
        r.setOutput(Source::Mic, OutputMode::Stream);
        r.micLevel = 0.1f;
        r.run(5);
        QVERIFY(near(r.stream(), 0.6f)); // mic fechado: nada do mic
        QVERIFY(r.snap().micInput.peak[0] > 0.09f); // mas o VU de entrada mostra

        r.micOpen(true);
        r.run(40); // ataque de 300 ms
        // Player 1 a -12 dB, Player 2 a -6 dB, mais o mic.
        const float expected = 0.4f * dbToGain(-12.0f) + 0.2f * dbToGain(-6.0f) + 0.1f;
        QVERIFY2(near(r.stream(), expected, 1e-3f), qPrintable(QString::number(r.stream())));
        QVERIFY(near(r.snap().duckGain[0], dbToGain(-12.0f), 1e-4f));
        QVERIFY(r.snap().duckActive);
        // O VU do player (pós-fader) não muda com o ducking: o fader não se move.
        QVERIFY(near(r.snap().sources[0].peak[0], 0.4f, 1e-3f));

        // Fader e ganho do mic não mexem nos players.
        Command f;
        f.type = CommandType::SetFader;
        f.source = uint8_t(Source::Mic);
        f.value = 0.5f;
        r.post(f);
        Command g;
        g.type = CommandType::SetMicGain;
        g.value = 2.0f;
        r.post(g);
        r.run(5);
        const float withMic = 0.4f * dbToGain(-12.0f) + 0.2f * dbToGain(-6.0f) + 0.1f * 2.0f * 0.5f;
        QVERIFY(near(r.stream(), withMic, 1e-3f));
        QVERIFY(near(r.snap().sources[0].peak[0], 0.4f, 1e-3f));

        // E o fader do player não mexe no mic.
        Command pf;
        pf.type = CommandType::SetFader;
        pf.source = uint8_t(Source::Player1);
        pf.value = 0.5f;
        r.post(pf);
        r.run(5);
        QVERIFY(near(r.snap().sources[int(Source::Mic)].peak[0], 0.1f, 1e-3f));

        // Fecha o mic: volta exatamente ao que os faders indicam (liberação de 800 ms).
        r.micOpen(false);
        r.run(90);
        QVERIFY2(near(r.stream(), 0.2f + 0.2f, 1e-4f), qPrintable(QString::number(r.stream())));
        QVERIFY(!r.snap().duckActive);
    }

    void duckingTimingAndToggle()
    {
        Rig r;
        r.load(0, 0.5f, 20000);
        r.cmd(CommandType::Play);
        r.run(2);
        r.micOpen(true);
        r.run(15); // 150 ms: no meio do ataque
        const float mid = r.stream();
        QVERIFY(mid < 0.5f && mid > 0.5f * dbToGain(-12.0f));
        r.run(20);
        QVERIFY(near(r.stream(), 0.5f * dbToGain(-12.0f), 1e-4f));
        // Botão "ducking" desligado: abrir o mic não mexe nos players.
        Command d;
        d.type = CommandType::SetDuckEnabled;
        d.flag = false;
        r.post(d);
        r.run(100);
        QVERIFY(near(r.stream(), 0.5f, 1e-4f));
        // Player marcado "não abaixar".
        d.flag = true;
        r.post(d);
        Command none;
        none.type = CommandType::SetDuckDepth;
        none.source = uint8_t(Source::Player1);
        none.value = -1.0f;
        r.post(none);
        r.run(100);
        QVERIFY(near(r.stream(), 0.5f, 1e-4f));
    }

    // Gate: com o gate ligado, o ruído abaixo de -50 dBFS não segura o ducking.
    void micGate()
    {
        Rig r;
        r.load(0, 0.5f, 20000);
        r.cmd(CommandType::Play);
        Command gate;
        gate.type = CommandType::SetMicGate;
        gate.flag = true;
        r.post(gate);
        r.micLevel = 0.001f; // -60 dBFS: ruído
        r.micOpen(true);
        r.run(50);
        QVERIFY(!r.snap().micGateOpen);
        QVERIFY(near(r.snap().duckGain[0], 1.0f));
        r.micLevel = 0.2f; // voz
        r.run(40);
        QVERIFY(r.snap().micGateOpen);
        QVERIFY(near(r.snap().duckGain[0], dbToGain(-12.0f), 1e-3f));
        r.micLevel = 0.0f;
        r.run(130); // retenção de 300 ms + liberação de 800 ms
        QVERIFY(!r.snap().micGateOpen);
        QVERIFY(near(r.snap().duckGain[0], 1.0f, 1e-3f));
    }

    // Aceite das vinhetas (9.1): tocam sobre a música sem mexer nos players.
    void sfxOverMusic()
    {
        Rig r;
        r.load(0, 0.3f, 20000);
        r.cmd(CommandType::Play);
        r.run(5);
        std::vector<float> jingle(size_t(kRate / 2) * 2, 0.1f); // 0,5 s na RAM
        auto fire = [&](uint64_t token, bool loop = false, bool duck = false, bool stopOthers = false) {
            Command c;
            c.type = CommandType::FireSfx;
            c.token = token;
            c.sfxData = jingle.data();
            c.a = kRate / 2;
            c.flag = loop;
            c.curveA = duck;
            c.curveB = stopOthers;
            r.post(c);
        };
        fire(1);
        fire(2);
        r.run(2);
        QVERIFY(near(r.stream(), 0.3f + 0.2f));
        r.run(60);
        QVERIFY(near(r.stream(), 0.3f)); // acabaram; a música seguiu igual
        QCOMPARE(r.count(EventType::SfxStarted), 2);
        QCOMPARE(r.count(EventType::SfxEnded), 2);
        QCOMPARE(r.count(EventType::TrackEnded), 0);
        r.engine.updateSnapshot();
        QCOMPARE(r.snap().decks[0][0].state, DeckState::Playing);

        // Clicar de novo para com fade de 100 ms; loop segue até parar.
        fire(3, /*loop*/ true);
        r.run(80);
        QVERIFY(near(r.stream(), 0.4f));
        QCOMPARE(r.snap().sfx[0].token, uint64_t(3));
        Command stop;
        stop.type = CommandType::StopSfx;
        stop.token = 3;
        r.post(stop);
        r.run(5);
        QVERIFY(r.stream() > 0.3f - 1e-4f && r.stream() < 0.4f);
        r.run(10);
        QVERIFY(near(r.stream(), 0.3f));

        // Até 4 vozes; "parar as outras".
        for (uint64_t t = 10; t < 14; ++t)
            fire(t, true);
        r.run(2);
        QVERIFY(near(r.stream(), 0.3f + 0.4f));
        fire(20, true, false, /*stopOthers*/ true);
        r.run(15);
        QVERIFY(near(r.stream(), 0.3f + 0.1f));

        // "Abaixar a música enquanto toca".
        Command all;
        all.type = CommandType::StopAllSfx;
        r.post(all);
        r.run(15);
        fire(30, false, /*duck*/ true);
        r.run(35);
        QVERIFY(r.snap().duckActive);
        QVERIFY(near(r.snap().duckGain[0], dbToGain(-12.0f), 1e-3f));
    }

    // "Ouvir": também na placa de monitoramento padrão, sem mudar a saída.
    void cuePreListen()
    {
        Rig r;
        r.load(0, 0.3f, 20000);
        r.cmd(CommandType::Play);
        r.setOutput(Source::Player1, OutputMode::Stream);
        Command dev;
        dev.type = CommandType::SetMonitorDevice;
        dev.mode = uint8_t(OutputMode::Monitor);
        dev.monitor = 0;
        r.post(dev);
        r.run(10);
        QVERIFY(near(r.monitor(), 0.0f));
        Command cue;
        cue.type = CommandType::SetCue;
        cue.source = uint8_t(Source::Player1);
        cue.flag = true;
        r.post(cue);
        r.run(5);
        QVERIFY(near(r.monitor(), 0.3f));
        QVERIFY(near(r.stream(), 0.3f));
        QCOMPARE(r.snap().outputs[0], OutputMode::Stream);
        // O crossfader não afeta o monitor.
        Command xf;
        xf.type = CommandType::SetCrossfader;
        xf.value = 1.0f;
        r.post(xf);
        r.run(5);
        QVERIFY(near(r.stream(), 0.0f));
        QVERIFY(near(r.monitor(), 0.3f));
        cue.flag = false;
        r.post(cue);
        r.run(5);
        QVERIFY(near(r.monitor(), 0.0f));
    }

    // Preview: só na placa de monitoramento, nunca no streaming.
    void previewNeverOnAir()
    {
        Rig r;
        auto ts = std::make_unique<TrackStream>(constTrack(0.25f, 1000)(), kRate, 15.0);
        ts->start();
        ts->waitPrebuffer(1.0, 5000);
        Command lp;
        lp.type = CommandType::LoadPreview;
        lp.stream = ts.get();
        lp.token = 77;
        lp.a = kRate;
        r.post(lp);
        r.run(5);
        QVERIFY(near(r.mainOut(), 0.25f)); // padrão: placa principal
        QVERIFY(near(r.stream(), 0.0f));
        r.setOutput(Source::Preview, OutputMode::MainStream); // tentativa de pôr no ar
        r.run(10);
        QVERIFY(near(r.stream(), 0.0f));
        QVERIFY(!r.engine.streamActive());
        r.run(100);
        QCOMPARE(r.count(EventType::PreviewEnded), 1);
    }

    // Normalização por faixa e passagem entre players com fade de N s.
    void trackGainAndHandover()
    {
        Rig r;
        r.load(0, 0.5f, 20000, /*gain*/ 0.5f);
        r.load(1, 0.2f, 20000);
        r.cmd(CommandType::Play, 1);
        r.run(5);
        QVERIFY(near(r.stream(), 0.2f));
        r.cmd(CommandType::Play, 0);
        Command stop;
        stop.type = CommandType::Stop;
        stop.player = 1;
        stop.a = kRate; // 1 s
        r.post(stop);
        r.run(50); // meio do fade
        QVERIFY(r.stream() > 0.25f && r.stream() < 0.45f);
        r.run(60);
        QVERIFY(near(r.stream(), 0.25f)); // só o Player 1, com o ganho da faixa
        QCOMPARE(r.count(EventType::PlayerIdle), 1);
    }
};

QTEST_GUILESS_MAIN(TestVoiceFx)
#include "tst_voicefx.moc"
