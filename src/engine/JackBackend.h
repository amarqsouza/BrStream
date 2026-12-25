// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — backend JACK (funciona sobre o pipewire-jack ou o JACK puro).
#pragma once

#include <QString>
#include <QStringList>

#include <array>
#include <atomic>
#include <mutex>
#include <vector>

#include "engine/AudioBackend.h"
#include "engine/DeviceNamer.h"

typedef struct _jack_client jack_client_t;
typedef struct _jack_port jack_port_t;

namespace brs {

class JackBackend final : public AudioBackend {
public:
    explicit JackBackend(QString clientName = QStringLiteral("brstream"));
    ~JackBackend() override;

    bool start(AudioEngine *engine) override;
    void stop() override;
    bool isRunning() const override { return m_running.load() && !m_serverGone.load(); }
    int sampleRate() const override { return m_rate; }
    int periodFrames() const override { return m_period.load(); }
    QString name() const override { return QStringLiteral("jack"); }
    uint64_t xruns() const override { return m_xruns.load(); }

    // O servidor caiu (callback de shutdown): o watchdog deve reconectar.
    bool serverGone() const { return m_serverGone.load(); }

    // Desligado = "não religar automaticamente" (ligações manuais no qpwgraph).
    void setAutoConnect(bool on) override { m_autoConnect = on; }
    // Portas físicas de reprodução (para a lista de placas, seção 5.3).
    QStringList physicalPlaybackPorts() const;

    QList<AudioDevice> playbackDevices() const override;
    bool setMainDevice(const QString &deviceId) override;
    void restoreDevices() override;
    bool assignMonitor(int slot, const QString &deviceId) override;
    // Portas físicas de captura (microfones e entradas de linha).
    QStringList physicalCapturePorts() const;
    QList<AudioDevice> captureDevices() const override;
    bool setInputDevice(AudioInput which, const QString &deviceId) override;
    // O que está ligado a mic_in_L/R ou line_in_L/R agora, e a main_out_L/R (para os testes).
    QStringList inputConnections(AudioInput which) const { return connections(inputPorts(which)); }
    QStringList mainConnections() const { return connections(m_mainOut); }

private:
    static int processCb(unsigned nframes, void *arg);
    static void shutdownCb(void *arg);
    static int xrunCb(void *arg);
    static void portRegCb(uint32_t port, int registered, void *arg);
    static QStringList portsOf(const QList<AudioDevice> &devices, const QString &deviceId);
    bool syncPair(jack_port_t *const ports[2], const QStringList &others);
    void restorePair(jack_port_t *const ports[2], const QString &deviceId, bool firstIfEmpty);
    QStringList connections(jack_port_t *const ports[2]) const;
    int process(unsigned nframes) noexcept;

    QString m_clientName;
    jack_client_t *m_client = nullptr;
    AudioEngine *m_engine = nullptr;
    jack_port_t *m_streamOut[2]{};
    jack_port_t *m_mainOut[2]{};
    jack_port_t *m_micIn[2]{};
    jack_port_t *m_lineIn[2]{};
    std::atomic<jack_port_t *> m_monOut[kMaxMonitors][2]{};
    QString m_mainDevice;
    std::array<QString, kMaxMonitors> m_monDevice;
    mutable DeviceNamer m_playbackNames, m_captureNames;
    std::array<QString, kNumInputs> m_inputDevice;
    jack_port_t *const *inputPorts(AudioInput which) const { return which == AudioInput::Mic ? m_micIn : m_lineIn; }
    int m_rate = 48000;
    std::atomic<int> m_period{1024};
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_serverGone{false};
    std::atomic<uint64_t> m_xruns{0};
    bool m_autoConnect = true;
    static constexpr int kMaxEngineFrames = 8192;
};

} // namespace brs
