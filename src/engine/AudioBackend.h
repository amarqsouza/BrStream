// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — backends de áudio: JACK (produção) e nulo (testes, relógio próprio).
#pragma once

#include <QString>
#include <QStringList>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <thread>
#include <vector>

#include "engine/AudioEngine.h"

namespace brs {

// As entradas do programa: o microfone (Voice FX) e a linha (um mixer físico).
enum class AudioInput { Mic, Line };
constexpr int kNumInputs = 2;

// Uma placa de som vista pelo servidor de áudio (portas físicas agrupadas).
struct AudioDevice {
    QString id;   // identificador estável (nome do cliente no JACK/PipeWire)
    QString name; // nome amigável ("Fone USB Logitech")
    QStringList ports;
};

class AudioBackend {
public:
    virtual ~AudioBackend() = default;
    // Placas de saída disponíveis (seção 5.3). A lista muda quando uma placa
    // é conectada ou desconectada: onDevicesChanged avisa (de qualquer thread).
    virtual QList<AudioDevice> playbackDevices() const { return {}; }
    // Liga a saída principal à placa escolhida (vazio = a primeira). Se ela não estiver
    // ligada ao computador, a saída fica muda: nunca passa sozinha para outra placa. Pode
    // ser chamado antes do start().
    virtual bool setMainDevice(const QString &deviceId) { return deviceId.isEmpty(); }
    // A lista de placas mudou: religa a saída principal e as de monitoramento cujas placas
    // voltaram. Não mexe em ligações com outras placas (feitas à mão no qpwgraph).
    virtual void restoreDevices() {}
    // Liga mon<slot>_out à placa (vazio = desliga).
    virtual bool assignMonitor(int slot, const QString &deviceId) { return false; }
    // Entradas físicas (microfones, entradas de linha), agrupadas por dispositivo.
    virtual QList<AudioDevice> captureDevices() const { return {}; }
    // Liga mic_in ou line_in à entrada física escolhida (vazio = desliga). Uma
    // entrada mono vai aos dois lados. Pode ser chamado de novo sem cortar o som:
    // só muda o que mudou.
    virtual bool setInputDevice(AudioInput, const QString &deviceId) { return deviceId.isEmpty(); }
    std::function<void()> onDevicesChanged;
    // Ligar sozinho as saídas às placas (desligado = ligações manuais no qpwgraph).
    virtual void setAutoConnect(bool) {}
    virtual bool start(AudioEngine *engine) = 0;
    virtual void stop() = 0;
    virtual bool isRunning() const = 0;
    virtual int sampleRate() const = 0;
    virtual int periodFrames() const = 0;
    virtual QString name() const = 0;
    virtual QString errorString() const { return m_error; }
    // Quantos xruns o servidor relatou.
    virtual uint64_t xruns() const { return 0; }

protected:
    QString m_error;
};

// Backend sem placa de som, com relógio próprio (seção 17).
//  - Realtime: chama o process no ritmo do relógio do sistema.
//  - Offline:  roda o mais rápido possível, esperando os decodificadores
//              (renderização determinística para testes e simulações longas).
//  - Manual:   não cria thread; o teste chama processCycle() (também espera
//              os decodificadores, como o offline).
class NullBackend final : public AudioBackend {
public:
    enum class Mode { Realtime, Offline, Manual };

    NullBackend(Mode mode, int sampleRate = 48000, int periodFrames = 512);
    ~NullBackend() override;

    bool start(AudioEngine *engine) override;
    void stop() override;
    bool isRunning() const override { return m_running.load(); }
    int sampleRate() const override { return m_rate; }
    int periodFrames() const override { return m_period; }
    QString name() const override { return QStringLiteral("null"); }

    // Modo manual/offline: roda um ciclo. Devolve false se (offline) os dados
    // ainda não estavam prontos dentro do tempo de espera.
    bool processCycle();

    // Recebe o barramento de streaming e a placa principal (estéreo intercalado)
    // a cada ciclo, na thread de áudio. Para testes.
    using Capture = std::function<void(const float *stream, const float *main, int frames)>;
    void setCapture(Capture cb) { m_capture = std::move(cb); }

    // Offline: para depois de `frames` quadros (0 = sem limite).
    void setFrameLimit(uint64_t frames) { m_frameLimit = frames; }
    uint64_t framesProcessed() const { return m_frames.load(); }
    // Offline: quantas vezes esperou o decodificador.
    uint64_t offlineWaits() const { return m_waits.load(); }
    // Simula o motor travado (watchdog / proteção do envio).
    void setStalled(bool stalled) { m_stalled.store(stalled); }

    // Placas simuladas (testes de saída e de placa removida).
    void setFakeDevices(const QList<AudioDevice> &devices)
    {
        m_devices = devices;
        if (onDevicesChanged)
            onDevicesChanged();
    }
    QList<AudioDevice> playbackDevices() const override { return m_devices; }
    void restoreDevices() override { setMainDevice(m_mainWanted); }
    // A placa em que a saída principal está de fato (vazia = nenhuma).
    QString mainDevice() const { return m_mainDevice; }
    bool setMainDevice(const QString &id) override
    {
        m_mainWanted = id;
        m_mainDevice = id.isEmpty() ? (m_devices.isEmpty() ? QString() : m_devices.first().id) : (hasDevice(id) ? id : QString());
        return id.isEmpty() || hasDevice(id);
    }
    bool hasDevice(const QString &id) const
    {
        if (id.isEmpty())
            return true;
        for (const auto &d : m_devices)
            if (d.id == id)
                return true;
        return false;
    }
    bool assignMonitor(int, const QString &id) override { return hasDevice(id); }
    // Entradas simuladas (microfone, linha).
    void setFakeCaptureDevices(const QList<AudioDevice> &devices)
    {
        m_captureDevices = devices;
        if (onDevicesChanged)
            onDevicesChanged();
    }
    QList<AudioDevice> captureDevices() const override { return m_captureDevices; }
    bool setInputDevice(AudioInput which, const QString &id) override
    {
        QString &cur = m_inputDevice[size_t(which)];
        cur.clear();
        if (id.isEmpty())
            return true;
        for (const auto &d : m_captureDevices)
            if (d.id == id) {
                cur = id;
                return true;
            }
        return false;
    }
    // A entrada física ligada agora ao mic ou à linha (vazia = nenhuma).
    QString inputDevice(AudioInput which) const { return m_inputDevice[size_t(which)]; }
    // Barramentos de monitoramento capturados (para os testes).
    void setCaptureMonitors(bool on) { m_captureMonitors = on; }

private:
    void run();

    Mode m_mode;
    int m_rate;
    int m_period;
    AudioEngine *m_engine = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_stopFlag{false};
    std::atomic<bool> m_stalled{false};
    std::atomic<uint64_t> m_frames{0};
    std::atomic<uint64_t> m_waits{0};
    uint64_t m_frameLimit = 0;
    Capture m_capture;
    QList<AudioDevice> m_devices;
    QString m_mainWanted, m_mainDevice;
    QList<AudioDevice> m_captureDevices;
    std::array<QString, kNumInputs> m_inputDevice;
    bool m_captureMonitors = false;
    std::vector<float> m_ports; // 4 canais por período
    std::vector<float> m_interleaved;
};

} // namespace brs
