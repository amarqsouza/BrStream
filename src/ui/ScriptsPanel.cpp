// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/ScriptsPanel.h"

#include <QCheckBox>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTime>
#include <QTimer>
#include <QVBoxLayout>

#include "app/ScriptHost.h"
#include "app/Station.h"
#include "pal/PalAst.h"
#include "ui/CodeEditor.h"

namespace brs {

using RtState = pal::PalRuntime::State;

ScriptsPanel::ScriptsPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QHBoxLayout(this);
    auto *split = new QSplitter(Qt::Horizontal, this);
    root->addWidget(split);
    auto *left = new QWidget(split);
    auto *lv = new QVBoxLayout(left);
    lv->setContentsMargins(0, 0, 0, 0);
    m_list = new QListWidget(left);
    lv->addWidget(m_list, 1);
    auto *row1 = new QHBoxLayout;
    m_new = new QPushButton(left);
    m_import = new QPushButton(left);
    m_remove = new QPushButton(left);
    for (QPushButton *b : {m_new, m_import, m_remove})
        row1->addWidget(b);
    lv->addLayout(row1);
    auto *row2 = new QHBoxLayout;
    m_start = new QPushButton(left);
    m_stop = new QPushButton(left);
    row2->addWidget(m_start);
    row2->addWidget(m_stop);
    lv->addLayout(row2);
    m_autostart = new QCheckBox(left);
    lv->addWidget(m_autostart);

    auto *right = new QSplitter(Qt::Vertical, split);
    auto *edWrap = new QWidget(right);
    auto *ev = new QVBoxLayout(edWrap);
    ev->setContentsMargins(0, 0, 0, 0);
    m_editor = new CodeEditor(edWrap);
    ev->addWidget(m_editor, 1);
    auto *row3 = new QHBoxLayout;
    m_save = new QPushButton(edWrap);
    m_check = new QPushButton(edWrap);
    m_status = new QLabel(edWrap);
    row3->addWidget(m_save);
    row3->addWidget(m_check);
    row3->addWidget(m_status, 1);
    ev->addLayout(row3);
    m_log = new QPlainTextEdit(right);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    split->setStretchFactor(1, 3);
    right->setStretchFactor(0, 3);

    connect(m_list, &QListWidget::currentRowChanged, this, [this] {
        if (m_loaded >= 0 && m_editor->document()->isModified())
            saveCurrent();
        loadCurrent();
    });
    connect(m_new, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString n = QInputDialog::getText(this, tr("New script"), tr("Name:"), QLineEdit::Normal, QString(), &ok);
        if (ok && !n.trimmed().isEmpty())
            select(createScript(n.trimmed()));
    });
    connect(m_import, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Open script"), QDir::homePath(), tr("PAL scripts (*.pal);;All files (*)"));
        if (f.isEmpty())
            return;
        ScriptHost::Record r;
        r.name = QFileInfo(f).completeBaseName();
        r.path = f;
        m_station.scripts().save(r);
        refresh();
        select(r.id);
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const int64_t id = currentId();
        if (id < 0 || QMessageBox::question(this, tr("Remove script"), tr("Remove the script from the list? The file stays on disk."))
                           != QMessageBox::Yes)
            return;
        m_station.scripts().remove(id);
        m_loaded = -1;
        refresh();
    });
    connect(m_start, &QPushButton::clicked, this, &ScriptsPanel::startCurrent);
    connect(m_stop, &QPushButton::clicked, this, &ScriptsPanel::stopCurrent);
    connect(m_save, &QPushButton::clicked, this, &ScriptsPanel::saveCurrent);
    connect(m_check, &QPushButton::clicked, this, &ScriptsPanel::checkSyntax);
    connect(m_autostart, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loading)
            return;
        for (ScriptHost::Record r : m_station.scripts().scripts())
            if (r.id == currentId()) {
                r.autostart = on;
                m_station.scripts().save(r);
            }
    });
    connect(&station.scripts(), &ScriptHost::output, this, [this](const QString &name, const QString &line) {
        m_log->appendPlainText(QStringLiteral("%1 [%2] %3").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), name, line));
    });
    connect(&station.scripts(), &ScriptHost::scriptStateChanged, this,
            [this](int64_t id, RtState s, const QString &msg) {
                updateStates();
                if (s == RtState::Error && id == currentId()) {
                    const QStringList parts = msg.section(QLatin1Char(' '), 0, 0).split(QLatin1Char(':'));
                    if (parts.size() == 2)
                        m_editor->showError(parts[0].toInt(), parts[1].toInt());
                }
            });
    auto *t = new QTimer(this);
    t->setInterval(1000);
    connect(t, &QTimer::timeout, this, &ScriptsPanel::updateStates);
    t->start();
    retranslateUi();
}

void ScriptsPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void ScriptsPanel::retranslateUi()
{
    m_new->setText(tr("New…"));
    m_import->setText(tr("Open…"));
    m_remove->setText(tr("Remove"));
    //: Button: start the selected script (a verb).
    m_start->setText(tr("Start"));
    m_stop->setText(tr("Stop"));
    m_autostart->setText(tr("Start with the program"));
    m_save->setText(tr("Save"));
    m_check->setText(tr("Check syntax"));
    m_log->setPlaceholderText(tr("Script output (WriteLn) and errors"));
    refresh();
}

int64_t ScriptsPanel::currentId() const
{
    QListWidgetItem *it = m_list->currentItem();
    return it ? it->data(Qt::UserRole).toLongLong() : -1;
}

void ScriptsPanel::select(int64_t id)
{
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toLongLong() == id)
            m_list->setCurrentRow(i);
}

QString ScriptsPanel::pathOf(int64_t id) const
{
    for (const ScriptHost::Record &r : m_station.scripts().scripts())
        if (r.id == id)
            return r.path;
    return {};
}

void ScriptsPanel::refresh()
{
    const int64_t sel = currentId() >= 0 ? currentId() : m_loaded;
    {
        const QSignalBlocker b(m_list);
        m_list->clear();
        for (const ScriptHost::Record &r : m_station.scripts().scripts()) {
            auto *it = new QListWidgetItem(r.name, m_list);
            it->setData(Qt::UserRole, qlonglong(r.id));
        }
    }
    select(sel);
    if (m_list->currentRow() < 0 && m_list->count() > 0)
        m_list->setCurrentRow(0);
    if (currentId() != m_loaded)
        loadCurrent();
    updateStates();
}

void ScriptsPanel::loadCurrent()
{
    m_loading = true;
    m_loaded = currentId();
    QString text;
    bool autostart = false;
    for (const ScriptHost::Record &r : m_station.scripts().scripts())
        if (r.id == m_loaded) {
            QFile f(r.path);
            if (f.open(QIODevice::ReadOnly))
                text = QString::fromUtf8(f.readAll());
            autostart = r.autostart;
        }
    m_editor->setPlainText(text);
    m_editor->document()->setModified(false);
    m_editor->clearError();
    m_autostart->setChecked(autostart);
    m_editor->setEnabled(m_loaded >= 0);
    m_loading = false;
    updateStates();
}

int64_t ScriptsPanel::createScript(const QString &name, const QString &source)
{
    QString base = name;
    base.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]")), QStringLiteral("_"));
    QString path = m_station.scripts().scriptsDir() + QLatin1Char('/') + base + QStringLiteral(".pal");
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = m_station.scripts().scriptsDir() + QStringLiteral("/%1 (%2).pal").arg(base).arg(n);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return -1;
    f.write((source.isEmpty() ? tr("{ %1 }\n\nWriteLn('Hello from %1');\n").arg(name) : source).toUtf8());
    f.close();
    ScriptHost::Record r;
    r.name = name;
    r.path = path;
    m_station.scripts().save(r);
    refresh();
    return r.id;
}

bool ScriptsPanel::saveCurrent()
{
    const QString path = pathOf(m_loaded);
    if (path.isEmpty())
        return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        m_status->setText(tr("Could not save %1").arg(path));
        return false;
    }
    f.write(m_editor->toPlainText().toUtf8());
    m_editor->document()->setModified(false);
    m_status->setText(tr("Saved"));
    return true;
}

bool ScriptsPanel::checkSyntax()
{
    pal::ScriptError e;
    if (pal::parse(m_editor->toPlainText(), &e)) {
        m_editor->clearError();
        m_status->setText(tr("Syntax OK"));
        return true;
    }
    m_editor->showError(e.pos.line, e.pos.col);
    m_status->setText(tr("Line %1, column %2: %3").arg(e.pos.line).arg(e.pos.col).arg(e.message));
    return false;
}

void ScriptsPanel::startCurrent()
{
    if (m_loaded < 0)
        return;
    saveCurrent(); // roda sempre o que está no editor
    if (!checkSyntax())
        return;
    QString err;
    if (!m_station.scripts().run(m_loaded, &err))
        m_status->setText(err);
    updateStates();
}

void ScriptsPanel::stopCurrent()
{
    if (m_loaded >= 0)
        m_station.scripts().stop(m_loaded);
}

void ScriptsPanel::updateStates()
{
    ScriptHost &h = m_station.scripts();
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem *it = m_list->item(i);
        const int64_t id = it->data(Qt::UserRole).toLongLong();
        const int run = h.runId(id);
        QString st = tr("stopped");
        QColor c(0x75, 0x75, 0x75);
        if (run) {
            switch (h.runtime().state(run)) {
            case RtState::Running: st = tr("running"); c = QColor(0x2E, 0x7D, 0x32); break;
            case RtState::Waiting: st = tr("waiting"); c = QColor(0x15, 0x65, 0xC0); break;
            case RtState::Finished: st = tr("finished"); break;
            case RtState::Error: st = tr("error"); c = QColor(0xC6, 0x28, 0x28); break;
            case RtState::Stopped: break;
            }
        }
        QString name;
        for (const ScriptHost::Record &r : h.scripts())
            if (r.id == id)
                name = r.name;
        it->setText(QStringLiteral("%1 — %2").arg(name, st));
        it->setForeground(c);
    }
    const bool running = m_loaded >= 0 && h.running(m_loaded);
    m_start->setEnabled(m_loaded >= 0 && !running);
    m_stop->setEnabled(running);
    m_remove->setEnabled(m_loaded >= 0);
}

} // namespace brs
