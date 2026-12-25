// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — uma instância por pasta de dados: dois programas não podem brigar
// pelo mesmo banco e pelas mesmas placas. Abrir de novo traz a janela que já existe e entrega
// a ela os arquivos.
#pragma once

#include <QLocalServer>
#include <QLockFile>
#include <QStringList>

#include <functional>

namespace brs {

class SingleInstance {
public:
    explicit SingleInstance(const QString &dataDir);

    // true: este é o primeiro (e continua sendo enquanto o objeto existir).
    bool acquire();
    // Começa a receber os pedidos dos outros. `onOpen` roda na thread que chamou.
    void listen(std::function<void(const QStringList &files)> onOpen);
    // Entrega os arquivos (ou só o pedido de vir para a frente) a quem já está aberto.
    // false: há outro, mas ele não atende (modo sem interface ou travado).
    bool forward(const QStringList &files, int timeoutMs = 5000);

private:
    void serve();

    QString m_name;
    QLockFile m_lock;
    QLocalServer m_server;
    std::function<void(const QStringList &)> m_onOpen;
};

} // namespace brs
