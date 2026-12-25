// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/LogPanel.h"

#include <QComboBox>
#include <QDateTime>
#include <QEvent>
#include <QListWidget>
#include <QVBoxLayout>

namespace brs {

namespace {
int rank(const QString &level)
{
    if (level == QLatin1String("error"))
        return 3;
    if (level == QLatin1String("warning"))
        return 2;
    if (level == QLatin1String("info"))
        return 1;
    return 0;
}
} // namespace

LogPanel::LogPanel(QWidget *parent) : QWidget(parent)
{
    auto *root = new QVBoxLayout(this);
    m_level = new QComboBox(this);
    m_level->setSizeAdjustPolicy(QComboBox::AdjustToContents); // a largura acompanha a troca de idioma
    m_list = new QListWidget(this);
    root->addWidget(m_level);
    root->addWidget(m_list, 1);
    connect(m_level, &QComboBox::currentIndexChanged, this, &LogPanel::applyFilter);
    QEvent ev(QEvent::LanguageChange);
    changeEvent(&ev);
}

void LogPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange) {
        const QSignalBlocker b(m_level);
        const int cur = std::max(0, m_level->currentIndex());
        m_level->clear();
        m_level->addItem(tr("All levels"), 0);
        m_level->addItem(tr("Info and above"), 1);
        m_level->addItem(tr("Warnings and errors"), 2);
        m_level->addItem(tr("Errors only"), 3);
        m_level->setCurrentIndex(cur);
        m_level->setMinimumWidth(m_level->sizeHint().width()); // o Qt guarda a largura mínima do idioma anterior
    }
    QWidget::changeEvent(e);
}

void LogPanel::append(const QString &level, const QString &text)
{
    auto *it = new QListWidgetItem(QStringLiteral("%1  %2").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), text));
    it->setData(Qt::UserRole, rank(level));
    if (level == QLatin1String("error"))
        it->setForeground(QColor(229, 57, 53));
    else if (level == QLatin1String("warning"))
        it->setForeground(QColor(255, 152, 0));
    m_list->addItem(it);
    while (m_list->count() > 5000)
        delete m_list->takeItem(0);
    it->setHidden(rank(level) < m_level->currentData().toInt());
    m_list->scrollToBottom();
}

int LogPanel::count() const { return m_list->count(); }

void LogPanel::applyFilter()
{
    const int min = m_level->currentData().toInt();
    for (int i = 0; i < m_list->count(); ++i)
        m_list->item(i)->setHidden(m_list->item(i)->data(Qt::UserRole).toInt() < min);
}

} // namespace brs
