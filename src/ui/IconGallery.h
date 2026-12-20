// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — galeria de ícones das vinhetas (seção 9.1), desenhados em código
// (temas de rádio: microfone, nota, sino, aplausos, relógio, buzina, estrela...).
// Um ícone também pode ser uma imagem própria (PNG/SVG), recortada em quadrado.
#pragma once

#include <QIcon>
#include <QPixmap>
#include <QString>
#include <QStringList>

namespace brs::icons {

// Nomes disponíveis na galeria.
QStringList names();
// Nome legível (traduzível) para a busca.
QString label(const QString &name);
// Pinta o ícone (nome da galeria ou caminho de imagem) num quadrado de `size`.
QPixmap pixmap(const QString &nameOrPath, int size, const QColor &color = Qt::white);
QIcon icon(const QString &nameOrPath, const QColor &color = Qt::white);
bool isGalleryName(const QString &s);

} // namespace brs::icons
