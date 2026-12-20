// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/CodeEditor.h"

#include <QFontDatabase>
#include <QPainter>
#include <QRegularExpression>
#include <QTextBlock>

namespace brs {

namespace {
class LineArea : public QWidget {
public:
    explicit LineArea(CodeEditor *e) : QWidget(e), m_e(e) {}
    QSize sizeHint() const override { return {m_e->lineNumberAreaWidth(), 0}; }

protected:
    void paintEvent(QPaintEvent *e) override { m_e->lineNumberAreaPaint(e); }

private:
    CodeEditor *m_e;
};
} // namespace

PalHighlighter::PalHighlighter(QTextDocument *doc) : QSyntaxHighlighter(doc)
{
    m_kw.setForeground(QColor(0x0D, 0x47, 0xA1));
    m_kw.setFontWeight(QFont::Bold);
    m_obj.setForeground(QColor(0x6A, 0x1B, 0x9A));
    m_str.setForeground(QColor(0x2E, 0x7D, 0x32));
    m_num.setForeground(QColor(0xBF, 0x36, 0x0C));
    m_comment.setForeground(QColor(0x75, 0x75, 0x75));
    m_comment.setFontItalic(true);
}

void PalHighlighter::highlightBlock(const QString &text)
{
    static const QRegularExpression kw(QStringLiteral(
        "\\b(and|begin|case|const|div|do|downto|else|end|exit|break|continue|for|function|if|in|mod|not|of|or|"
        "procedure|program|repeat|then|to|until|var|while|xor|true|false|nil)\\b"),
                                       QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression obj(QStringLiteral(
        "\\b(PAL|Player1|Player2|AutoPlayer|OtherPlayer|ActivePlayer|QueuedPlayer|Queue|Cat|Mixer|Encoders|AutoDJ|"
        "Integer|Float|String|Boolean|DateTime|Variant)\\b"),
                                        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression num(QStringLiteral("\\b\\d+(\\.\\d+)?\\b|\\$[0-9A-Fa-f]+"));
    for (auto it = kw.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(int(m.capturedStart()), int(m.capturedLength()), m_kw);
    }
    for (auto it = obj.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(int(m.capturedStart()), int(m.capturedLength()), m_obj);
    }
    for (auto it = num.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        setFormat(int(m.capturedStart()), int(m.capturedLength()), m_num);
    }
    // Strings e comentários (inclusive os de várias linhas: estado 1 = '{', 2 = '(*').
    int i = 0;
    const int n = int(text.size());
    int state = previousBlockState() > 0 ? previousBlockState() : 0;
    while (i < n || state > 0) {
        if (state > 0) {
            const int end = int(text.indexOf(state == 1 ? QStringLiteral("}") : QStringLiteral("*)"), i));
            const int stop = end < 0 ? n : end + (state == 1 ? 1 : 2);
            setFormat(i, stop - i, m_comment);
            if (end < 0) {
                setCurrentBlockState(state);
                return;
            }
            state = 0;
            i = stop;
            continue;
        }
        const QChar c = text[i];
        if (c == QLatin1Char('\'')) {
            int j = i + 1;
            while (j < n && text[j] != QLatin1Char('\''))
                ++j;
            setFormat(i, std::min(n, j + 1) - i, m_str);
            i = j + 1;
        } else if (text.mid(i, 2) == QLatin1String("//")) {
            setFormat(i, n - i, m_comment);
            break;
        } else if (c == QLatin1Char('{')) {
            state = 1;
        } else if (text.mid(i, 2) == QLatin1String("(*")) {
            state = 2;
        } else {
            ++i;
        }
    }
    setCurrentBlockState(0);
}

CodeEditor::CodeEditor(QWidget *parent) : QPlainTextEdit(parent), m_area(new LineArea(this))
{
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 2);
    new PalHighlighter(document());
    connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeEditor::updateMargins);
    connect(this, &QPlainTextEdit::updateRequest, this, &CodeEditor::updateArea);
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeEditor::updateSelections);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        if (m_errorLine) {
            m_errorLine = 0;
            updateSelections();
        }
    });
    updateMargins();
}

int CodeEditor::lineNumberAreaWidth() const
{
    int digits = 1;
    for (int m = std::max(1, blockCount()); m >= 10; m /= 10)
        ++digits;
    return 10 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * std::max(3, digits);
}

void CodeEditor::updateMargins() { setViewportMargins(lineNumberAreaWidth(), 0, 0, 0); }

void CodeEditor::updateArea(const QRect &rect, int dy)
{
    if (dy)
        m_area->scroll(0, dy);
    else
        m_area->update(0, rect.y(), m_area->width(), rect.height());
    if (rect.contains(viewport()->rect()))
        updateMargins();
}

void CodeEditor::resizeEvent(QResizeEvent *e)
{
    QPlainTextEdit::resizeEvent(e);
    const QRect cr = contentsRect();
    m_area->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void CodeEditor::lineNumberAreaPaint(QPaintEvent *e)
{
    QPainter p(m_area);
    p.fillRect(e->rect(), palette().alternateBase());
    QTextBlock block = firstVisibleBlock();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    while (block.isValid() && top <= e->rect().bottom()) {
        if (block.isVisible() && bottom >= e->rect().top()) {
            const int n = block.blockNumber() + 1;
            p.setPen(n == m_errorLine ? QColor(0xC6, 0x28, 0x28) : palette().color(QPalette::PlaceholderText));
            p.drawText(0, top, m_area->width() - 5, fontMetrics().height(), Qt::AlignRight, QString::number(n));
        }
        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
    }
}

void CodeEditor::updateSelections()
{
    QList<QTextEdit::ExtraSelection> sel;
    if (m_errorLine > 0) {
        QTextEdit::ExtraSelection s;
        s.format.setBackground(QColor(0xFF, 0xCD, 0xD2));
        s.format.setProperty(QTextFormat::FullWidthSelection, true);
        s.cursor = QTextCursor(document()->findBlockByNumber(m_errorLine - 1));
        sel << s;
    }
    setExtraSelections(sel);
    m_area->update();
}

void CodeEditor::showError(int line, int col)
{
    QTextBlock b = document()->findBlockByNumber(line - 1);
    if (!b.isValid())
        return;
    QTextCursor c(b);
    c.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, std::max(0, std::min(col - 1, b.length() - 1)));
    setTextCursor(c);
    m_errorLine = line;
    updateSelections();
    centerCursor();
}

void CodeEditor::clearError()
{
    m_errorLine = 0;
    updateSelections();
}

} // namespace brs
