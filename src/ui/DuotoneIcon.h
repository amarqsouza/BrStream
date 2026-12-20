// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — ícones duotone dos decks: o símbolo universal (▶ ❚❚ ■ ⏭ 🔁 🎧)
// sobre um disco da mesma cor, mais claro. Desenhados por código: nítidos em
// qualquer tamanho, cinza quando desabilitados, mais fortes quando ligados.
#pragma once

#include <QColor>
#include <QIcon>

namespace brs {

enum class Glyph { Play, Pause, Stop, Next, Loop, LoopOne, LoopOff, Headphones, FolderOpen, Save };

QIcon duotoneIcon(Glyph g, const QColor &color);

// Cores de cada função (iguais no tema claro e no escuro).
namespace glyphcolor {
inline const QColor play{0x2e, 0x9d, 0x4a};
inline const QColor pause{0xef, 0x8f, 0x00};
inline const QColor stop{0xe0, 0x3a, 0x33};
inline const QColor next{0x1e, 0x7f, 0xd8};
inline const QColor loop{0x8e, 0x3d, 0xb8};
inline const QColor listen{0x00, 0x89, 0x7b};
// Cinza-azulado médio: visível tanto no tema claro quanto no escuro.
inline const QColor file{0x78, 0x90, 0x9c};
} // namespace glyphcolor

} // namespace brs
