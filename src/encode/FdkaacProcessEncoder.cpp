// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "encode/FdkaacProcessEncoder.h"

#include <QFile>
#include <QStandardPaths>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace brs {

namespace {
using std::chrono::milliseconds;
constexpr milliseconds kWritePatience{1500}; // sem conseguir escrever nada: travou
constexpr milliseconds kFeedGap{500};        // o áudio parou de entrar (standby): recomeça a contagem
constexpr int kStdoutBlock = 4096;           // o fdkaac escreve a saída em blocos deste tamanho
} // namespace

bool FdkaacProcessEncoder::available() { return !QStandardPaths::findExecutable(QStringLiteral("fdkaac")).isEmpty(); }

FdkaacProcessEncoder::~FdkaacProcessEncoder() { close(); }

bool FdkaacProcessEncoder::open(int sampleRate, int channels, int bitrateKbps)
{
    close();
    const QString exe = QStandardPaths::findExecutable(QStringLiteral("fdkaac"));
    if (exe.isEmpty()) {
        m_error = QStringLiteral("instale o pacote fdkaac");
        return false;
    }
    if (m_v2 && channels != 2) {
        m_error = QStringLiteral("HE-AAC v2 precisa de estéreo");
        return false;
    }
    int inPipe[2], outPipe[2];
    if (pipe2(inPipe, O_CLOEXEC) != 0 || pipe2(outPipe, O_CLOEXEC) != 0) {
        m_error = QStringLiteral("pipe: %1").arg(errno);
        return false;
    }
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, inPipe[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&fa, outPipe[1], STDOUT_FILENO);
    const int devnull = ::open("/dev/null", O_WRONLY | O_CLOEXEC);
    if (devnull >= 0)
        posix_spawn_file_actions_adddup2(&fa, devnull, STDERR_FILENO);
    const QByteArray path = QFile::encodeName(exe);
    const QByteArray profile = m_v2 ? "29" : "5";
    const QByteArray bps = QByteArray::number(bitrateKbps * 1000);
    const QByteArray rate = QByteArray::number(sampleRate);
    const QByteArray ch = QByteArray::number(channels);
    // Inteiros, e não float: com float, o fdkaac passa o som por um limitador próprio que
    // só o solta quando a onda cruza o zero. Um ruído baixo com desvio constante (um
    // microfone parado) não cruza nunca, e a transmissão ficava muda até o servidor cair.
    const char *argv[] = {path.constData(), "-S", "-p", profile.constData(), "-b", bps.constData(), "-f", "2", "-R",
                          "--raw-channels", ch.constData(), "--raw-rate", rate.constData(), "--raw-format", "S32L",
                          "-o", "-", "-", nullptr};
    const int rc = posix_spawn(&m_pid, path.constData(), &fa, nullptr, const_cast<char **>(argv), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(inPipe[0]);
    ::close(outPipe[1]);
    if (devnull >= 0)
        ::close(devnull);
    if (rc != 0) {
        ::close(inPipe[1]);
        ::close(outPipe[0]);
        m_pid = -1;
        m_error = QStringLiteral("não foi possível iniciar o fdkaac (%1)").arg(rc);
        return false;
    }
    m_in = inPipe[1];
    m_out = outPipe[0];
    fcntl(m_in, F_SETFL, fcntl(m_in, F_GETFL) | O_NONBLOCK);
    fcntl(m_out, F_SETFL, fcntl(m_out, F_GETFL) | O_NONBLOCK);
    m_stuck = false;
    m_rate = sampleRate;
    m_bitrate = std::max(8, bitrateKbps);
    m_quietFrames = 0;
    m_quietSince = m_lastFed = Clock::now();
    return true;
}

bool FdkaacProcessEncoder::fail(const QString &why)
{
    m_error = why;
    m_stuck = true;
    return false;
}

bool FdkaacProcessEncoder::alive()
{
    if (m_pid <= 0)
        return false;
    int status = 0;
    if (waitpid(m_pid, &status, WNOHANG) == m_pid) {
        m_pid = -1;
        m_error = QStringLiteral("o fdkaac terminou");
        return false;
    }
    return true;
}

void FdkaacProcessEncoder::readAvailable(std::vector<uint8_t> &out)
{
    uint8_t buf[16384];
    for (;;) {
        const ssize_t n = ::read(m_out, buf, sizeof buf);
        if (n <= 0)
            break;
        out.insert(out.end(), buf, buf + n);
    }
}

// Escreve tudo na entrada do fdkaac lendo a saída ao mesmo tempo (nunca trava
// esperando um pipe cheio dos dois lados).
bool FdkaacProcessEncoder::pump(const uint8_t *data, size_t size, std::vector<uint8_t> &out)
{
    size_t done = 0;
    Clock::time_point progress = Clock::now();
    while (done < size) {
        const ssize_t w = ::write(m_in, data + done, size - done);
        if (w > 0) {
            done += size_t(w);
            progress = Clock::now();
            continue;
        }
        if (w < 0 && errno != EAGAIN && errno != EINTR) {
            m_error = QStringLiteral("fdkaac: escrita falhou (%1)").arg(errno);
            return false;
        }
        readAvailable(out);
        pollfd fds[2] = {{m_in, POLLOUT, 0}, {m_out, POLLIN, 0}};
        ::poll(fds, 2, 20);
        if (!alive())
            return false;
        if (Clock::now() - progress > kWritePatience)
            return fail(QStringLiteral("o fdkaac travou"));
    }
    readAvailable(out);
    return true;
}

bool FdkaacProcessEncoder::encode(const float *in, int frames, std::vector<uint8_t> &out)
{
    if (m_in < 0 || !alive())
        return false;
    m_pcm.resize(size_t(frames) * 2);
    for (size_t i = 0; i < m_pcm.size(); ++i) {
        const float v = std::isfinite(in[i]) ? std::clamp(in[i], -1.0f, 1.0f) : 0.0f;
        m_pcm[i] = int32_t(std::lrint(double(v) * 2147483647.0));
    }
    const Clock::time_point start = Clock::now();
    if (start - m_lastFed > kFeedGap) {
        m_quietFrames = 0;
        m_quietSince = start;
    }
    const size_t before = out.size();
    if (!pump(reinterpret_cast<const uint8_t *>(m_pcm.data()), m_pcm.size() * sizeof(int32_t), out))
        return false;
    m_lastFed = Clock::now();
    if (out.size() > before) {
        m_quietFrames = 0;
        m_quietSince = m_lastFed;
        return true;
    }
    // Lê e não devolve nada: também travou. O prazo é o de um bloco da saída (0,7 s em
    // 48 kbps, 1,4 s em 24) mais 2 s, contado em áudio e em relógio: nem uma rajada de
    // áudio, nem um computador ocupado, contam sozinhos.
    m_quietFrames += frames;
    const milliseconds limit(2000 + kStdoutBlock * 8 / m_bitrate);
    if (m_quietFrames * 1000 / m_rate > limit.count() && m_lastFed - m_quietSince > limit)
        return fail(QStringLiteral("o fdkaac não devolve nada"));
    return true;
}

void FdkaacProcessEncoder::flush(std::vector<uint8_t> &out)
{
    if (m_in < 0)
        return;
    ::close(m_in);
    m_in = -1;
    for (int i = 0; i < 100 && m_pid > 0; ++i) {
        readAvailable(out);
        if (!alive())
            break;
        pollfd fd{m_out, POLLIN, 0};
        ::poll(&fd, 1, 20);
    }
    readAvailable(out);
}

void FdkaacProcessEncoder::close()
{
    if (m_in >= 0) {
        ::close(m_in);
        m_in = -1;
    }
    if (m_pid > 0) {
        int status = 0;
        bool gone = false;
        if (!m_stuck) { // travado não merece cortesia: cada instante é silêncio no ar
            ::kill(m_pid, SIGTERM);
            for (int i = 0; i < 50 && !gone; ++i) {
                gone = waitpid(m_pid, &status, WNOHANG) != 0;
                if (!gone)
                    usleep(10000);
            }
        }
        if (!gone) {
            ::kill(m_pid, SIGKILL);
            waitpid(m_pid, &status, 0);
        }
        m_pid = -1;
    }
    m_stuck = false;
    if (m_out >= 0) {
        ::close(m_out);
        m_out = -1;
    }
}

} // namespace brs
