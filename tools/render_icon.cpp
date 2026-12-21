// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// Gera os PNGs do ícone (hicolor) a partir do SVG, na compilação.
// Uso: brs_render_icon <icone.svg> <pasta-hicolor> <tamanho>...
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

#include <cstdio>

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    if (argc < 4) {
        std::fprintf(stderr, "uso: %s icone.svg pasta-hicolor tamanho...\n", argv[0]);
        return 2;
    }
    QSvgRenderer svg(QString::fromLocal8Bit(argv[1]));
    if (!svg.isValid()) {
        std::fprintf(stderr, "SVG inválido: %s\n", argv[1]);
        return 1;
    }
    const QString base = QString::fromLocal8Bit(argv[2]);
    // O PNG leva o nome do SVG (o ID do app): io.github.x.Y.svg → io.github.x.Y.png.
    const QString name = QFileInfo(QString::fromLocal8Bit(argv[1])).completeBaseName();
    for (int i = 3; i < argc; ++i) {
        const int s = QString::fromLatin1(argv[i]).toInt();
        QImage img(s, s, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        svg.render(&p);
        p.end();
        const QString dir = QStringLiteral("%1/%2x%2/apps").arg(base).arg(s);
        QDir().mkpath(dir);
        if (!img.save(dir + QLatin1Char('/') + name + QStringLiteral(".png"))) {
            std::fprintf(stderr, "não consegui gravar %s\n", qPrintable(dir));
            return 1;
        }
    }
    return 0;
}
