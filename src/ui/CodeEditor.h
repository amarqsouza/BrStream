// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — editor de scripts PAL: números de linha e realce de sintaxe.
#pragma once

#include <QPlainTextEdit>
#include <QSyntaxHighlighter>

namespace brs {

class PalHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    explicit PalHighlighter(QTextDocument *doc);

protected:
    void highlightBlock(const QString &text) override;

private:
    QTextCharFormat m_kw, m_obj, m_str, m_num, m_comment;
};

class CodeEditor : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit CodeEditor(QWidget *parent = nullptr);
    int lineNumberAreaWidth() const;
    void lineNumberAreaPaint(QPaintEvent *e);
    // Leva o cursor ao erro e marca a linha.
    void showError(int line, int col);
    void clearError();

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    void updateMargins();
    void updateArea(const QRect &rect, int dy);
    void updateSelections();
    QWidget *m_area;
    int m_errorLine = 0;
};

} // namespace brs
