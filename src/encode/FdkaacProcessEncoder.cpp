// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "encode/FdkaacProcessEncoder.h"

#include <QFile>
#include <QStandardPaths>

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace brs {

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
    const char *argv[] = {path.constData(), "-S", "-p", profile.constData(), "-b", bps.constData(), "-f", "2", "-R",
                          "--raw-channels", ch.constData(), "--raw-rate", rate.constData(), "--raw-format", "F32L",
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
    return true;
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
bool FdkaacProcessEncoder::pump(const uint8_t *data, size_t size, std::vector<uint8_t> &out, int timeoutMs)
{
    size_t done = 0;
    int waited = 0;
    while (done < size) {
        const ssize_t w = ::write(m_in, data + done, size - done);
        if (w > 0) {
            done += size_t(w);
            continue;
        }
        if (w < 0 && errno != EAGAIN && errno != EINTR) {
            m_error = QStringLiteral("fdkaac: escrita falhou (%1)").arg(errno);
            return false;
        }
        readAvailable(out);
        pollfd fds[2] = {{m_in, POLLOUT, 0}, {m_out, POLLIN, 0}};
        ::poll(fds, 2, 20);
        waited += 20;
        if (waited > timeoutMs || !alive()) {
            if (m_error.isEmpty())
                m_error = QStringLiteral("o fdkaac travou");
            return false;
        }
    }
    readAvailable(out);
    return true;
}

bool FdkaacProcessEncoder::encode(const float *in, int frames, std::vector<uint8_t> &out)
{
    if (m_in < 0 || !alive())
        return false;
    return pump(reinterpret_cast<const uint8_t *>(in), size_t(frames) * 2 * sizeof(float), out, 3000);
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
        ::kill(m_pid, SIGTERM);
        int status = 0;
        for (int i = 0; i < 50 && waitpid(m_pid, &status, WNOHANG) == 0; ++i)
            usleep(10000);
        if (waitpid(m_pid, &status, WNOHANG) == 0) {
            ::kill(m_pid, SIGKILL);
            waitpid(m_pid, &status, 0);
        }
        m_pid = -1;
    }
    if (m_out >= 0) {
        ::close(m_out);
        m_out = -1;
    }
}

} // namespace brs
