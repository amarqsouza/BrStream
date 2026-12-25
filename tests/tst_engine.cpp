// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Motor offline (backend nulo): transições com precisão de amostra, stop,
// pause, falha de arquivo, underrun, crossfader, saídas e regra de tempo real.
#include <QtTest>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "TestUtil.h"
#include "decode/TrackStream.h"
#include "engine/AudioBackend.h"
#include "engine/AudioEngine.h"
#include "engine/RtGuard.h"

using namespace brs;
using namespace brs::test;

namespace {

constexpr int kRate = 48000;
constexpr int kPeriod = 480; // 10 ms

// Decodificador que só entrega dados depois de liberado (para provocar underrun).
class GateDecoder final : public AudioDecoder {
public:
    explicit GateDecoder(std::atomic<int64_t> *allowedFrames) : m_allowed(allowedFrames) {}
    bool open(int) override { return true; }
    bool seekMs(int64_t) override { return true; }
    static constexpr int64_t kTotal = 2 * 48000; // 2 s e fim
    int decode(float *out, int maxFrames) override
    {
        if (m_pos >= kTotal)
            return 0;
        while (m_pos >= m_allowed->load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const int64_t limit = std::min(m_allowed->load(), kTotal);
        const int n = int(std::min<int64_t>(maxFrames, limit - m_pos));
        for (int i = 0; i < n * 2; ++i)
            out[i] = 0.5f;
        m_pos += n;
        return n;
    }
    int64_t durationMs() const override { return -1; }
    QString errorString() const override { return {}; }

private:
    std::atomic<int64_t> *m_allowed;
    int64_t m_pos = 0;
};

struct Rig {
    AudioEngine engine;
    NullBackend backend{NullBackend::Mode::Manual, kRate, kPeriod};
    std::vector<float> stream; // estéreo intercalado
    std::vector<float> main;
    std::vector<EngineEvent> events;
    std::vector<std::unique_ptr<TrackStream>> streams;

    Rig()
    {
        backend.setCapture([this](const float *st, const float *mn, int n) {
            stream.insert(stream.end(), st, st + n * 2);
            main.insert(main.end(), mn, mn + n * 2);
        });
        backend.start(&engine);
    }
    ~Rig()
    {
        backend.stop();
    }

    void post(Command c) { QVERIFY(engine.post(c)); }

    TrackStream *load(int player, int deck, const DecoderFactory &f, int64_t lengthMs, int64_t fadeAtMs = -1,
                      bool noFade = false, uint64_t token = 0)
    {
        auto ts = std::make_unique<TrackStream>(f(), kRate, 15.0);
        ts->start(0, -1);
        ts->waitPrebuffer(2.0, 5000);
        Command c;
        c.type = CommandType::LoadDeck;
        c.player = uint8_t(player);
        c.deck = uint8_t(deck);
        c.stream = ts.get();
        c.token = token ? token : uint64_t(streams.size() + 1);
        c.a = lengthMs * kRate / 1000;
        c.b = fadeAtMs >= 0 ? fadeAtMs * kRate / 1000 : -1;
        c.flag = noFade;
        post(c);
        streams.push_back(std::move(ts));
        return streams.back().get();
    }

    void cmd(CommandType t, int player = 0)
    {
        Command c;
        c.type = t;
        c.player = uint8_t(player);
        post(c);
    }

    void crossfade(int64_t ms, FadeCurve out = FadeCurve::Linear, FadeCurve in = FadeCurve::Linear)
    {
        Command c;
        c.type = CommandType::SetCrossfade;
        c.a = ms * kRate / 1000;
        c.curveA = uint8_t(out);
        c.curveB = uint8_t(in);
        post(c);
    }

    void run(int cycles)
    {
        for (int i = 0; i < cycles; ++i) {
            QVERIFY(backend.processCycle());
            EngineEvent ev;
            while (engine.pollEvent(ev))
                events.push_back(ev);
        }
    }

    // As transições são medidas na placa principal: o streaming passa pela cadeia
    // DSP do ar, que tem latência fixa (o look-ahead do limitador).
    float at(int64_t frame) const { return main[size_t(frame) * 2]; }
    int count(EventType t) const
    {
        int n = 0;
        for (const auto &e : events)
            n += e.type == t;
        return n;
    }
    const EngineEvent *find(EventType t, int nth = 0) const
    {
        for (const auto &e : events)
            if (e.type == t && nth-- == 0)
                return &e;
        return nullptr;
    }
};

} // namespace

class TestEngine : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase() { TrackStream::setPollIntervalMicros(200); }

    void singleTrackExactLength()
    {
        Rig r;
        r.load(0, 0, constTrack(0.5f, 1000), 1000);
        r.cmd(CommandType::Play);
        r.run(150);
        for (int64_t f = 0; f < 48000; ++f)
            QCOMPARE(r.at(f), 0.5f);
        for (int64_t f = 48000; f < 72000; ++f)
            QCOMPARE(r.at(f), 0.0f);
        QCOMPARE(r.count(EventType::TrackStarted), 1);
        QCOMPARE(r.count(EventType::TrackEnded), 1);
        QCOMPARE(r.count(EventType::DeckReleased), 1);
        QCOMPARE(r.count(EventType::PlayerIdle), 1);
        // A placa principal recebe o mesmo (saída padrão "Principal + Streaming").
        QCOMPARE(r.main[1000 * 2], 0.5f);
    }

    // O crossfade começa exatamente no fade_out e segue as curvas.
    void crossfadeAtFadeOutPoint()
    {
        Rig r;
        r.crossfade(500);
        r.load(0, 0, constTrack(0.5f, 2000), 2000, 1500);
        r.load(0, 1, constTrack(0.25f, 2000), 2000);
        r.cmd(CommandType::Play);
        r.run(400);
        const int64_t start = 72000, len = 24000;
        for (int64_t f = 0; f < start; ++f)
            QCOMPARE(r.at(f), 0.5f);
        for (int64_t i = 0; i < len; ++i) {
            const float t = float(i) / float(len);
            const float expected = 0.5f * (1.0f - t) + 0.25f * t;
            QVERIFY2(std::fabs(r.at(start + i) - expected) < 1e-5f, qPrintable(QString::number(i)));
        }
        for (int64_t f = start + len; f < start + 96000; ++f)
            QVERIFY(std::fabs(r.at(f) - 0.25f) < 1e-6f);
        QCOMPARE(r.at(start + 96000), 0.0f);
        const EngineEvent *xf = r.find(EventType::CrossfadeBegan);
        QVERIFY(xf);
        QCOMPARE(xf->frameTime, uint64_t(start));
        QCOMPARE(r.count(EventType::PlayerIdle), 1);
    }

    // Sem fade_out definido: começa no cue_out menos o tempo de crossfade.
    void defaultFadePoint()
    {
        Rig r;
        r.crossfade(1000);
        r.load(0, 0, constTrack(0.5f, 3000), 3000);
        r.load(0, 1, constTrack(0.25f, 1000), 1000);
        r.cmd(CommandType::Play);
        r.run(400);
        const EngineEvent *xf = r.find(EventType::CrossfadeBegan);
        QVERIFY(xf);
        QCOMPARE(xf->frameTime, uint64_t(2000 * 48));
    }

    // Jingle "sem fade": corte seco, encostando no fim útil da anterior.
    void hardCutForNoFade()
    {
        Rig r;
        r.crossfade(4000);
        r.load(0, 0, constTrack(0.5f, 2000), 2000);
        r.load(0, 1, constTrack(0.25f, 1000), 1000, -1, /*noFade*/ true);
        r.cmd(CommandType::Play);
        r.run(400);
        for (int64_t f = 0; f < 96000; ++f)
            QCOMPARE(r.at(f), 0.5f);
        for (int64_t f = 96000; f < 96000 + 48000; ++f)
            QCOMPARE(r.at(f), 0.25f);
        QCOMPARE(r.at(96000 + 48000), 0.0f);
    }

    // Vinheta mais curta que o crossfade: a próxima entra na metade dela, não no começo.
    void shortTrackLimitsCrossfade()
    {
        Rig r;
        r.crossfade(4000);
        r.load(0, 0, constTrack(0.5f, 2000), 2000);
        r.load(0, 1, constTrack(0.25f, 2000), 2000);
        r.cmd(CommandType::Play);
        r.run(300);
        const EngineEvent *xf = r.find(EventType::CrossfadeBegan);
        QVERIFY(xf);
        QCOMPARE(xf->frameTime, uint64_t(1000 * 48));
        QCOMPARE(r.at(10), 0.5f);
    }

    // Faixa que termina antes do previsto (arquivo mais curto): emenda sem buraco.
    void shortFileChainsWithoutGap()
    {
        Rig r;
        r.crossfade(500);
        // Declara 3 s mas o arquivo só tem 1 s.
        r.load(0, 0, constTrack(0.5f, 1000), 3000);
        r.load(0, 1, constTrack(0.25f, 1000), 1000);
        r.cmd(CommandType::Play);
        r.run(300);
        for (int64_t f = 0; f < 48000; ++f)
            QCOMPARE(r.at(f), 0.5f);
        for (int64_t f = 48000; f < 96000; ++f)
            QCOMPARE(r.at(f), 0.25f);
    }

    void stopDoesNotStartNext()
    {
        Rig r;
        r.load(0, 0, constTrack(0.5f, 5000), 5000);
        r.load(0, 1, constTrack(0.25f, 5000), 5000);
        r.cmd(CommandType::Play);
        r.run(50);
        r.cmd(CommandType::Stop);
        r.run(100);
        // 20 ms de fade e depois silêncio; a próxima não entra sozinha.
        const int64_t stopAt = 50 * kPeriod;
        QVERIFY(r.at(stopAt + 480) < 0.5f && r.at(stopAt + 480) > 0.0f);
        for (int64_t f = stopAt + 960; f < int64_t(r.stream.size() / 2); ++f)
            QCOMPARE(r.at(f), 0.0f);
        QCOMPARE(r.count(EventType::TrackStarted), 1);
        r.engine.updateSnapshot();
        QCOMPARE(r.engine.snapshot().decks[0][1].state, DeckState::Ready);
        // Play depois do stop começa a próxima.
        r.cmd(CommandType::Play);
        r.run(10);
        QCOMPARE(r.count(EventType::TrackStarted), 2);
        QVERIFY(std::fabs(r.at(int64_t(r.stream.size() / 2) - 1) - 0.25f) < 1e-6f);
    }

    void pauseAndResume()
    {
        Rig r;
        r.load(0, 0, constTrack(0.5f, 1000), 1000);
        r.cmd(CommandType::Play);
        r.run(20);
        r.cmd(CommandType::Pause);
        r.run(30);
        r.engine.updateSnapshot();
        QCOMPARE(r.engine.snapshot().decks[0][0].state, DeckState::Paused);
        const int64_t pos = r.engine.snapshot().decks[0][0].positionFrames;
        // Silêncio enquanto pausado.
        for (int64_t f = 25 * kPeriod; f < 50 * kPeriod; ++f)
            QCOMPARE(r.at(f), 0.0f);
        r.run(10);
        r.engine.updateSnapshot();
        QCOMPARE(r.engine.snapshot().decks[0][0].positionFrames, pos);
        r.cmd(CommandType::Play);
        r.run(200);
        // Tocou a faixa inteira: soma das amostras ≈ 0.5 × 48000 (as rampas de 10 ms descontam um pouco).
        double sum = 0.0;
        for (size_t i = 0; i < r.stream.size(); i += 2)
            sum += r.stream[i];
        QVERIFY(std::fabs(sum - 24000.0) < 0.5 * 480 * 2);
        QCOMPARE(r.count(EventType::TrackEnded), 1);
    }

    // Falha de arquivo: pula para a próxima e o ar não fica em silêncio (5.8).
    void failedFileSkipsToNext()
    {
        Rig r;
        r.crossfade(0);
        auto bad = std::make_unique<TrackStream>(failingTrack()(), kRate, 15.0);
        bad->start();
        bad->waitPrebuffer(1.0, 2000);
        QVERIFY(bad->failed());
        Command c;
        c.type = CommandType::LoadDeck;
        c.stream = bad.get();
        c.token = 99;
        c.a = 48000;
        r.post(c);
        r.load(0, 1, constTrack(0.25f, 1000), 1000);
        r.cmd(CommandType::Play);
        r.run(10);
        QCOMPARE(r.at(0), 0.25f);
        const EngineEvent *ended = r.find(EventType::TrackEnded);
        QVERIFY(ended);
        QCOMPARE(ended->token, uint64_t(99));
        QCOMPARE(ended->value, 1.0f);
        r.backend.stop();
    }

    // Underrun (disco lento): toca silêncio curto, avisa e retoma (5.8).
    void underrunRecovers()
    {
        AudioEngine engine;
        engine.prepare(kRate, kPeriod);
        std::atomic<int64_t> allowed{kRate / 10}; // 100 ms disponíveis
        TrackStream ts(std::make_unique<GateDecoder>(&allowed), kRate, 15.0);
        ts.start();
        while (ts.bufferedFrames() < size_t(kRate / 10))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Command c;
        c.type = CommandType::LoadDeck;
        c.stream = &ts;
        c.token = 7;
        engine.post(c);
        Command play;
        play.type = CommandType::Play;
        engine.post(play);
        std::vector<float> l(kPeriod), rr(kPeriod);
        AudioEngine::Io io;
        io.nframes = kPeriod;
        io.streamL = l.data();
        io.streamR = rr.data();
        for (int i = 0; i < 15; ++i)
            engine.process(io); // 150 ms: os últimos 50 ms faltam
        QCOMPARE(l[kPeriod - 1], 0.0f);
        bool sawUnderrun = false;
        EngineEvent ev;
        while (engine.pollEvent(ev))
            sawUnderrun |= ev.type == EventType::Underrun;
        QVERIFY(sawUnderrun);
        allowed = 2 * kRate; // o disco voltou
        while (ts.bufferedFrames() < size_t(kRate / 2))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        engine.process(io);
        QCOMPARE(l[kPeriod - 1], 0.5f);
        engine.updateSnapshot();
        QVERIFY(engine.snapshot().underruns > 0);
        ts.stop();
    }

    // Aceite do crossfader (5.4.1): o lado ativo intacto, o outro desce; faders independentes.
    void crossfaderBetweenPlayers()
    {
        Rig r;
        r.load(0, 0, constTrack(0.5f, 10000), 10000);
        r.load(1, 0, constTrack(0.25f, 10000), 10000);
        r.cmd(CommandType::Play, 0);
        r.cmd(CommandType::Play, 1);
        r.run(10);
        QVERIFY(std::fabs(r.at(r.stream.size() / 2 - 1) - 0.75f) < 1e-6f);

        auto setXf = [&](float x) {
            Command c;
            c.type = CommandType::SetCrossfader;
            c.value = x;
            r.post(c);
            r.run(5);
        };
        setXf(-1.0f); // ponta do Player 1: Player 2 mudo
        QVERIFY(std::fabs(r.at(r.stream.size() / 2 - 1) - 0.5f) < 1e-6f);
        setXf(-0.5f); // metade: Player 2 em -6 dB
        QVERIFY(std::fabs(r.at(r.stream.size() / 2 - 1) - (0.5f + 0.125f)) < 1e-6f);
        // O fader do Player 2 continua independente: metade do fader × metade do crossfader.
        Command f;
        f.type = CommandType::SetFader;
        f.source = uint8_t(Source::Player2);
        f.value = 0.5f;
        r.post(f);
        r.run(5);
        QVERIFY(std::fabs(r.at(r.stream.size() / 2 - 1) - (0.5f + 0.0625f)) < 1e-6f);
        setXf(0.0f); // de volta ao centro: os dois ao que os faders indicam
        QVERIFY(std::fabs(r.at(r.stream.size() / 2 - 1) - (0.5f + 0.125f)) < 1e-6f);
        r.engine.updateSnapshot();
        QCOMPARE(r.engine.snapshot().crossfaderGain[0], 1.0f);
        QCOMPARE(r.engine.snapshot().crossfaderGain[1], 1.0f);
    }

    // Mandar para o monitor e tocar em seguida, no mesmo ciclo: nem uma amostra vai ao ar.
    // A rampa da troca de saída é só para o que já está soando.
    void monitorThenPlayNeverLeaks()
    {
        Rig r;
        r.load(0, 0, constTrack(0.5f, 10000), 10000);
        r.run(5); // carrega, em silêncio
        const size_t before = r.stream.size() / 2;
        Command c;
        c.type = CommandType::SetOutput;
        c.source = uint8_t(Source::Player1);
        c.mode = uint8_t(OutputMode::Monitor);
        c.monitor = 0;
        r.post(c);
        r.cmd(CommandType::Play);
        r.run(10);
        float leak = 0.0f;
        for (size_t f = before; f < r.stream.size() / 2; ++f)
            leak = std::max({leak, std::fabs(r.stream[f * 2]), std::fabs(r.main[f * 2])});
        QCOMPARE(leak, 0.0f);
        r.engine.updateSnapshot();
        QVERIFY(r.engine.snapshot().buses[kBusMonitor0].peak[0] > 0.4f);
    }

    // Saídas (5.3.1): placa de monitoramento nunca vai ao streaming; troca sem estalo.
    void outputRouting()
    {
        Rig r;
        r.load(0, 0, constTrack(0.5f, 10000), 10000);
        r.cmd(CommandType::Play);
        r.run(5);
        auto setOut = [&](OutputMode m, int mon = -1) {
            Command c;
            c.type = CommandType::SetOutput;
            c.source = uint8_t(Source::Player1);
            c.mode = uint8_t(m);
            c.monitor = int8_t(mon);
            r.post(c);
        };
        const size_t before = r.stream.size() / 2;
        setOut(OutputMode::Monitor, 0);
        r.run(10);
        // Rampa de 50 ms: sem degrau entre amostras.
        float maxStep = 0.0f;
        for (size_t f = before; f < r.stream.size() / 2; ++f)
            maxStep = std::max(maxStep, std::fabs(r.stream[f * 2] - r.stream[(f - 1) * 2]));
        QVERIFY2(maxStep < 0.001f, qPrintable(QString::number(maxStep)));
        r.run(5);
        for (size_t f = r.stream.size() / 2 - kPeriod; f < r.stream.size() / 2; ++f) {
            QCOMPARE(r.stream[f * 2], 0.0f);
            QCOMPARE(r.main[f * 2], 0.0f);
        }
        r.engine.updateSnapshot();
        QVERIFY(r.engine.snapshot().buses[kBusMonitor0].peak[0] > 0.4f);
        QVERIFY(!r.engine.snapshot().streamHasSources);
        QVERIFY(!r.engine.streamActive());

        setOut(OutputMode::Main); // "SÓ ESTÚDIO"
        r.run(10);
        QCOMPARE(r.stream[r.stream.size() - 2], 0.0f);
        QCOMPARE(r.main[r.main.size() - 2], 0.5f);

        setOut(OutputMode::Stream); // "Apenas Streaming"
        r.run(10);
        QCOMPARE(r.stream[r.stream.size() - 2], 0.5f);
        QCOMPARE(r.main[r.main.size() - 2], 0.0f);
        QVERIFY(r.engine.streamActive());
    }

    // O streaming é a placa principal atrasada pela latência do DSP (fixa, com ou sem blocos ligados).
    void streamIsMainDelayedByDsp()
    {
        Rig r;
        r.load(0, 0, toneTrack(440, 2000, 0.5f), 2000);
        r.cmd(CommandType::Play);
        r.run(150);
        const int lat = r.engine.dspLatencyFrames();
        QVERIFY(lat > 200 && lat < 300);
        for (size_t f = size_t(lat); f < r.main.size() / 2; ++f)
            QCOMPARE(r.stream[f * 2], r.main[(f - size_t(lat)) * 2]);
        // Com o preset "Popular alto" ligado no ar, o pico real fica abaixo do teto.
        Rig loud;
        QVERIFY(loud.engine.setDsp(DspParams::preset(QStringLiteral("loud")), false));
        loud.load(0, 0, toneTrack(220, 3000, 0.9f), 3000);
        loud.cmd(CommandType::Play);
        loud.run(300);
        float pk = 0;
        for (size_t i = 0; i < loud.stream.size(); ++i)
            pk = std::max(pk, std::fabs(loud.stream[i]));
        QVERIFY2(20 * std::log10(pk) <= -1.0f + 0.01f, qPrintable(QString::number(20 * std::log10(pk))));
        loud.engine.updateSnapshot();
        QVERIFY(loud.engine.snapshot().dspStream.agcGainDb != 0.0f || loud.engine.snapshot().dspStream.limiterGrDb > 0.0f);
    }

    // Regra da thread de áudio (seção 17): nenhuma alocação no callback.
    void noAllocationsInCallback()
    {
#ifdef BRSTREAM_RT_ALLOC_CHECK
        // O guarda funciona: dentro do escopo de tempo real, new é contado.
        rt::setAbortOnRealtimeAllocation(false);
        const uint64_t before = rt::realtimeAllocationCount();
        {
            rt::RealtimeScope scope;
            auto *p = new int(3);
            delete p;
        }
        QCOMPARE(rt::realtimeAllocationCount(), before + 2);
        // Os testes acima rodaram com abort ligado; repete um cenário contando.
        const uint64_t base = rt::realtimeAllocationCount();
        {
            Rig r;
            r.crossfade(200);
            r.load(0, 0, constTrack(0.5f, 500), 500);
            r.load(0, 1, constTrack(0.25f, 500), 500);
            r.cmd(CommandType::Play);
            r.run(120);
        }
        QCOMPARE(rt::realtimeAllocationCount(), base);
        rt::setAbortOnRealtimeAllocation(true);
#else
        QSKIP("verificação de alocação só em Debug");
#endif
    }
};

QTEST_GUILESS_MAIN(TestEngine)
#include "tst_engine.moc"
