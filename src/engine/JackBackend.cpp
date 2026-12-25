// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/JackBackend.h"

#include <jack/jack.h>

#include <algorithm>
#include <cerrno>

namespace brs {

namespace {

QStringList physicalPorts(jack_client_t *client, unsigned long direction)
{
    QStringList out;
    if (!client)
        return out;
    const char **ports = jack_get_ports(client, nullptr, JACK_DEFAULT_AUDIO_TYPE, JackPortIsPhysical | direction);
    if (!ports)
        return out;
    for (int i = 0; ports[i]; ++i)
        out << QString::fromUtf8(ports[i]);
    jack_free(ports);
    return out;
}

} // namespace

JackBackend::JackBackend(QString clientName) : m_clientName(std::move(clientName)) {}

JackBackend::~JackBackend() { stop(); }

bool JackBackend::start(AudioEngine *engine)
{
    stop();
    m_engine = engine;
    m_serverGone.store(false);
    jack_status_t status{};
    const QByteArray name = m_clientName.toUtf8();
    m_client = jack_client_open(name.constData(), JackNoStartServer, &status);
    if (!m_client) {
        m_error = QStringLiteral("JACK indisponível (status 0x%1). O pipewire-jack está instalado?")
                      .arg(unsigned(status), 0, 16);
        return false;
    }
    m_rate = int(jack_get_sample_rate(m_client));
    m_period.store(int(jack_get_buffer_size(m_client)));
    // O motor aceita até 8192 quadros por ciclo; ciclos maiores são divididos.
    m_engine->prepare(m_rate, kMaxEngineFrames);

    jack_set_process_callback(m_client, &JackBackend::processCb, this);
    jack_on_shutdown(m_client, &JackBackend::shutdownCb, this);
    jack_set_xrun_callback(m_client, &JackBackend::xrunCb, this);
    jack_set_port_registration_callback(m_client, &JackBackend::portRegCb, this);

    auto reg = [&](const char *n, unsigned long flags) {
        return jack_port_register(m_client, n, JACK_DEFAULT_AUDIO_TYPE, flags, 0);
    };
    m_mainOut[0] = reg("main_out_L", JackPortIsOutput);
    m_mainOut[1] = reg("main_out_R", JackPortIsOutput);
    m_streamOut[0] = reg("stream_out_L", JackPortIsOutput);
    m_streamOut[1] = reg("stream_out_R", JackPortIsOutput);
    m_micIn[0] = reg("mic_in_L", JackPortIsInput);
    m_micIn[1] = reg("mic_in_R", JackPortIsInput);
    m_lineIn[0] = reg("line_in_L", JackPortIsInput);
    m_lineIn[1] = reg("line_in_R", JackPortIsInput);
    if (!m_mainOut[0] || !m_mainOut[1] || !m_streamOut[0] || !m_streamOut[1]) {
        m_error = QStringLiteral("não foi possível registrar as portas JACK");
        stop();
        return false;
    }
    m_running.store(true);
    m_engine->setRunning(true);
    if (jack_activate(m_client) != 0) {
        m_error = QStringLiteral("jack_activate falhou");
        stop();
        return false;
    }
    if (m_autoConnect) {
        setMainDevice(m_mainDevice);
        for (int i = 0; i < kNumInputs; ++i)
            if (!m_inputDevice[size_t(i)].isEmpty())
                setInputDevice(AudioInput(i), m_inputDevice[size_t(i)]);
    }
    return true;
}

QList<AudioDevice> JackBackend::playbackDevices() const { return m_playbackNames.devices(physicalPlaybackPorts()); }

QList<AudioDevice> JackBackend::captureDevices() const { return m_captureNames.devices(physicalCapturePorts()); }

// As portas da placa (vazio = a placa não está ligada ao computador).
QStringList JackBackend::portsOf(const QList<AudioDevice> &devices, const QString &deviceId)
{
    for (const auto &d : devices)
        if (d.id == deviceId)
            return d.ports;
    return {};
}

bool JackBackend::setInputDevice(AudioInput which, const QString &deviceId)
{
    m_inputDevice[size_t(which)] = deviceId;
    if (!m_client || !m_autoConnect)
        return true;
    const QStringList sources = portsOf(captureDevices(), deviceId);
    const bool ok = syncPair(inputPorts(which), sources); // entrada que sumiu: fica muda
    return ok && (deviceId.isEmpty() || !sources.isEmpty());
}

// Deixa cada porta do par ligada só à porta desejada da placa, sem desligar o que já está
// certo (a lista de portas muda a cada programa que abre, e o som não pode piscar por isso).
// Uma placa mono atende os dois lados. `others` vazio = solta as duas.
bool JackBackend::syncPair(jack_port_t *const ports[2], const QStringList &others)
{
    if (!m_client || !ports[0] || !ports[1])
        return false;
    bool ok = true;
    for (int c = 0; c < 2; ++c) {
        const QByteArray want = others.isEmpty() ? QByteArray() : others.value(std::min<int>(c, int(others.size()) - 1)).toUtf8();
        const QByteArray self = jack_port_name(ports[c]);
        const bool output = jack_port_flags(ports[c]) & JackPortIsOutput;
        bool has = false;
        if (const char **cur = jack_port_get_connections(ports[c])) {
            for (int i = 0; cur[i]; ++i) {
                if (want == cur[i])
                    has = true;
                else if (output)
                    jack_disconnect(m_client, self.constData(), cur[i]);
                else
                    jack_disconnect(m_client, cur[i], self.constData());
            }
            jack_free(cur);
        }
        if (!want.isEmpty() && !has) {
            const int r = output ? jack_connect(m_client, self.constData(), want.constData())
                                 : jack_connect(m_client, want.constData(), self.constData());
            ok &= (r == 0 || r == EEXIST);
        }
    }
    return ok;
}

QStringList JackBackend::connections(jack_port_t *const ports[2]) const
{
    QStringList out;
    for (int c = 0; c < 2; ++c) {
        if (!m_client || !ports[c])
            continue;
        if (const char **cur = jack_port_get_connections(ports[c])) {
            for (int i = 0; cur[i]; ++i)
                out << QStringLiteral("%1<%2").arg(c ? QLatin1Char('R') : QLatin1Char('L')).arg(QString::fromUtf8(cur[i]));
            jack_free(cur);
        }
    }
    return out;
}

bool JackBackend::setMainDevice(const QString &deviceId)
{
    m_mainDevice = deviceId;
    if (!m_client || !m_autoConnect)
        return true;
    const QList<AudioDevice> devs = playbackDevices();
    const QStringList dst = deviceId.isEmpty() ? (devs.isEmpty() ? QStringList() : devs.first().ports) : portsOf(devs, deviceId);
    return syncPair(m_mainOut, dst) && !dst.isEmpty();
}

void JackBackend::restoreDevices()
{
    if (!m_client || !m_autoConnect)
        return;
    restorePair(m_mainOut, m_mainDevice, true);
    for (int slot = 0; slot < kMaxMonitors; ++slot) {
        jack_port_t *ports[2] = {m_monOut[slot][0].load(), m_monOut[slot][1].load()};
        if (ports[0] && !m_monDevice[size_t(slot)].isEmpty())
            restorePair(ports, m_monDevice[size_t(slot)], false);
    }
}

// Liga o par à placa se ele estiver solto, ou ligado só a ela mesma: as portas de uma placa
// que volta aparecem uma a uma, e a primeira olhada pode ter visto só um lado.
void JackBackend::restorePair(jack_port_t *const ports[2], const QString &deviceId, bool firstIfEmpty)
{
    const QList<AudioDevice> devs = playbackDevices();
    QStringList current;
    for (const QString &c : connections(ports))
        current << c.mid(2); // sem o "L<"
    QStringList dst = portsOf(devs, deviceId);
    if (deviceId.isEmpty() && firstIfEmpty && !devs.isEmpty()) {
        dst = devs.first().ports;
        for (const auto &d : devs) // "primeira disponível": fica na que já está
            if (!current.isEmpty() && d.ports.contains(current.first()))
                dst = d.ports;
    }
    if (dst.isEmpty() || std::any_of(current.begin(), current.end(), [&](const QString &c) { return !dst.contains(c); }))
        return;
    syncPair(ports, dst);
}

bool JackBackend::assignMonitor(int slot, const QString &deviceId)
{
    if (!m_client || slot < 0 || slot >= kMaxMonitors)
        return false;
    m_monDevice[size_t(slot)] = deviceId;
    jack_port_t *ports[2] = {m_monOut[slot][0].load(), m_monOut[slot][1].load()};
    for (int c = 0; c < 2; ++c) {
        if (!ports[c]) {
            const QByteArray n = QStringLiteral("mon%1_out_%2").arg(slot + 1).arg(c ? QLatin1Char('R') : QLatin1Char('L')).toUtf8();
            ports[c] = jack_port_register(m_client, n.constData(), JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
            m_monOut[slot][c].store(ports[c]);
        }
    }
    if (!m_autoConnect)
        return true;
    const QStringList dst = portsOf(playbackDevices(), deviceId);
    return syncPair(ports, dst) && (deviceId.isEmpty() || !dst.isEmpty());
}

void JackBackend::portRegCb(uint32_t, int, void *arg)
{
    auto *self = static_cast<JackBackend *>(arg);
    if (self->onDevicesChanged)
        self->onDevicesChanged();
}

void JackBackend::stop()
{
    if (m_client) {
        if (!m_serverGone.load())
            jack_deactivate(m_client);
        jack_client_close(m_client);
        m_client = nullptr;
    }
    std::fill(std::begin(m_mainOut), std::end(m_mainOut), nullptr);
    std::fill(std::begin(m_streamOut), std::end(m_streamOut), nullptr);
    std::fill(std::begin(m_micIn), std::end(m_micIn), nullptr);
    std::fill(std::begin(m_lineIn), std::end(m_lineIn), nullptr);
    for (auto &pair : m_monOut)
        for (auto &p : pair)
            p.store(nullptr);
    if (m_engine)
        m_engine->setRunning(false);
    m_running.store(false);
}

QStringList JackBackend::physicalPlaybackPorts() const { return physicalPorts(m_client, JackPortIsInput); }

QStringList JackBackend::physicalCapturePorts() const { return physicalPorts(m_client, JackPortIsOutput); }

int JackBackend::processCb(unsigned nframes, void *arg)
{
    return static_cast<JackBackend *>(arg)->process(nframes);
}

void JackBackend::shutdownCb(void *arg)
{
    auto *self = static_cast<JackBackend *>(arg);
    self->m_serverGone.store(true);
    if (self->m_engine)
        self->m_engine->setRunning(false);
}

int JackBackend::xrunCb(void *arg)
{
    static_cast<JackBackend *>(arg)->m_xruns.fetch_add(1);
    return 0;
}

int JackBackend::process(unsigned nframes) noexcept
{
    m_period.store(int(nframes), std::memory_order_relaxed);
    auto buf = [nframes](jack_port_t *p) -> float * {
        return p ? static_cast<float *>(jack_port_get_buffer(p, nframes)) : nullptr;
    };
    float *mainL = buf(m_mainOut[0]), *mainR = buf(m_mainOut[1]);
    float *streamL = buf(m_streamOut[0]), *streamR = buf(m_streamOut[1]);
    float *micL = buf(m_micIn[0]), *micR = buf(m_micIn[1]);
    float *lineL = buf(m_lineIn[0]), *lineR = buf(m_lineIn[1]);
    float *monL[kMaxMonitors]{}, *monR[kMaxMonitors]{};
    for (int m = 0; m < kMaxMonitors; ++m) {
        monL[m] = buf(m_monOut[m][0].load(std::memory_order_acquire));
        monR[m] = buf(m_monOut[m][1].load(std::memory_order_acquire));
    }

    // Divide ciclos maiores que o máximo do motor.
    unsigned done = 0;
    while (done < nframes) {
        const unsigned n = std::min<unsigned>(nframes - done, kMaxEngineFrames);
        AudioEngine::Io io;
        io.nframes = int(n);
        io.mainL = mainL ? mainL + done : nullptr;
        io.mainR = mainR ? mainR + done : nullptr;
        io.streamL = streamL ? streamL + done : nullptr;
        io.streamR = streamR ? streamR + done : nullptr;
        io.micL = micL ? micL + done : nullptr;
        io.micR = micR ? micR + done : nullptr;
        io.lineL = lineL ? lineL + done : nullptr;
        io.lineR = lineR ? lineR + done : nullptr;
        for (int m = 0; m < kMaxMonitors; ++m) {
            io.monL[m] = monL[m] ? monL[m] + done : nullptr;
            io.monR[m] = monR[m] ? monR[m] + done : nullptr;
        }
        m_engine->process(io);
        done += n;
    }
    return 0;
}

} // namespace brs
