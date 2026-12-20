// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/SfxButtonEditor.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStandardPaths>
#include <QTreeView>
#include <QVBoxLayout>

#include "app/Station.h"
#include "library/Playlist.h"
#include "ui/IconGallery.h"

namespace brs {

SfxButtonEditor::SfxButtonEditor(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QVBoxLayout(this);
    m_search = new QLineEdit(this);
    m_gallery = new QListWidget(this);
    m_gallery->setViewMode(QListView::IconMode);
    m_gallery->setIconSize(QSize(36, 36));
    m_gallery->setGridSize(QSize(64, 60));
    m_gallery->setResizeMode(QListView::Adjust);
    m_gallery->setMovement(QListView::Static);
    m_gallery->setMaximumHeight(140);
    m_customIcon = new QPushButton(this);
    root->addWidget(m_search);
    root->addWidget(m_gallery);
    root->addWidget(m_customIcon);

    auto *labelRow = new QHBoxLayout;
    m_labelTitle = new QLabel(this);
    m_label = new QLineEdit(this);
    m_label->setMaxLength(SfxBoard::kLabelMax);
    m_counter = new QLabel(this);
    labelRow->addWidget(m_labelTitle);
    labelRow->addWidget(m_label, 1);
    labelRow->addWidget(m_counter);
    root->addLayout(labelRow);

    // Mini explorador: árvore de pastas, só áudio, ▶ para pré-ouvir.
    m_fileTitle = new QLabel(this);
    m_fs = new QFileSystemModel(this);
    m_fs->setRootPath(QDir::homePath());
    QStringList filters;
    for (const QString &e : playlist::audioExtensions())
        filters << QStringLiteral("*.") + e;
    m_fs->setNameFilters(filters);
    m_fs->setNameFilterDisables(false);
    m_explorer = new QTreeView(this);
    m_explorer->setModel(m_fs);
    m_explorer->setRootIndex(m_fs->index(QDir::homePath()));
    for (int c = 1; c < m_fs->columnCount(); ++c)
        m_explorer->hideColumn(c);
    m_explorer->header()->hide();
    m_explorer->setMinimumHeight(140);
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (QFileInfo::exists(music))
        m_explorer->setCurrentIndex(m_fs->index(music));
    auto *fileRow = new QHBoxLayout;
    m_previewBtn = new QPushButton(QStringLiteral("▶"), this);
    m_previewBtn->setCheckable(true);
    m_previewBtn->setMaximumWidth(40);
    m_file = new QLabel(this);
    m_file->setWordWrap(true);
    fileRow->addWidget(m_previewBtn);
    fileRow->addWidget(m_file, 1);
    m_longWarning = new QLabel(this);
    m_longWarning->setStyleSheet(QStringLiteral("color:#e65100;"));
    m_longWarning->setWordWrap(true);
    root->addWidget(m_fileTitle);
    root->addWidget(m_explorer, 1);
    root->addLayout(fileRow);
    root->addWidget(m_longWarning);

    auto *colorRow = new QHBoxLayout;
    m_color = new QPushButton(this);
    m_noColor = new QPushButton(this);
    colorRow->addWidget(m_color);
    colorRow->addWidget(m_noColor);
    root->addLayout(colorRow);
    auto *hk = new QHBoxLayout;
    m_hotkeyTitle = new QLabel(this);
    m_hotkey = new QKeySequenceEdit(this);
    m_hotkey->setMaximumSequenceLength(1);
    hk->addWidget(m_hotkeyTitle);
    hk->addWidget(m_hotkey, 1);
    root->addLayout(hk);
    m_duck = new QCheckBox(this);
    m_stopOthers = new QCheckBox(this);
    m_loop = new QCheckBox(this);
    m_clear = new QPushButton(this);
    root->addWidget(m_duck);
    root->addWidget(m_stopOthers);
    root->addWidget(m_loop);
    root->addWidget(m_clear);

    connect(m_search, &QLineEdit::textChanged, this, &SfxButtonEditor::fillGallery);
    connect(m_gallery, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        m_button.icon = it->data(Qt::UserRole).toString();
        emitChanged();
    });
    connect(m_customIcon, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Custom image"), QDir::homePath(), tr("Images (*.png *.svg *.jpg)"));
        if (!f.isEmpty()) {
            m_button.icon = f; // recortada em quadrado ao desenhar
            emitChanged();
        }
    });
    connect(m_label, &QLineEdit::textChanged, this, [this](const QString &t) {
        m_counter->setText(QStringLiteral("%1/%2").arg(t.size()).arg(SfxBoard::kLabelMax));
        m_button.label = t;
        emitChanged();
    });
    connect(m_explorer, &QTreeView::clicked, this, [this](const QModelIndex &i) {
        if (!m_fs->isDir(i))
            setFile(m_fs->filePath(i));
    });
    connect(m_previewBtn, &QPushButton::toggled, this, [this](bool on) {
        if (on && !m_button.path.isEmpty())
            m_station.preview(m_button.path); // na placa de monitoramento padrão
        else
            m_station.stopPreview();
    });
    connect(m_color, &QPushButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(m_button.color.isEmpty() ? QColor(60, 60, 60) : QColor(m_button.color), this);
        if (c.isValid()) {
            m_button.color = c.name();
            emitChanged();
        }
    });
    connect(m_noColor, &QPushButton::clicked, this, [this] {
        m_button.color.clear();
        emitChanged();
    });
    connect(m_hotkey, &QKeySequenceEdit::keySequenceChanged, this, [this](const QKeySequence &k) {
        m_button.hotkey = k.toString(QKeySequence::PortableText);
        emitChanged();
    });
    connect(m_duck, &QCheckBox::toggled, this, [this](bool v) {
        m_button.duckMusic = v;
        emitChanged();
    });
    connect(m_stopOthers, &QCheckBox::toggled, this, [this](bool v) {
        m_button.stopOthers = v;
        emitChanged();
    });
    connect(m_loop, &QCheckBox::toggled, this, [this](bool v) {
        m_button.loop = v;
        emitChanged();
    });
    connect(m_clear, &QPushButton::clicked, this, [this] { setButton(SfxButton{}), emitChanged(); });
    retranslateUi();
}

void SfxButtonEditor::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void SfxButtonEditor::retranslateUi()
{
    m_search->setPlaceholderText(tr("Search icons…"));
    m_customIcon->setText(tr("Custom image…"));
    m_labelTitle->setText(tr("Name:"));
    m_fileTitle->setText(tr("File:"));
    m_previewBtn->setToolTip(tr("Listen on the monitoring card"));
    m_color->setText(tr("Background color…"));
    m_noColor->setText(tr("No color"));
    m_hotkeyTitle->setText(tr("Shortcut:"));
    m_duck->setText(tr("Duck the music while playing"));
    m_stopOthers->setText(tr("Stop the other jingles"));
    m_loop->setText(tr("Loop"));
    m_clear->setText(tr("Clear button"));
    fillGallery(m_search->text());
}

void SfxButtonEditor::fillGallery(const QString &filter)
{
    m_gallery->clear();
    for (const QString &n : icons::names()) {
        const QString label = icons::label(n);
        if (!filter.isEmpty() && !label.contains(filter, Qt::CaseInsensitive) && !n.contains(filter, Qt::CaseInsensitive))
            continue;
        auto *it = new QListWidgetItem(icons::icon(n, palette().color(QPalette::Text)), label, m_gallery);
        it->setData(Qt::UserRole, n);
    }
}

void SfxButtonEditor::setFile(const QString &path)
{
    m_button.path = path;
    if (m_button.label.isEmpty()) {
        const QSignalBlocker b(m_label);
        m_button.label = QFileInfo(path).completeBaseName().left(SfxBoard::kLabelMax);
        m_label->setText(m_button.label);
        m_counter->setText(QStringLiteral("%1/%2").arg(m_button.label.size()).arg(SfxBoard::kLabelMax));
    }
    m_file->setText(QFileInfo(path).fileName());
    m_longWarning->setText(m_station.sfx().isLongFile(path)
                               ? tr("Longer than 30 s: it will play from disk, not from RAM.")
                               : QString());
    emitChanged();
}

void SfxButtonEditor::setButton(const SfxButton &b)
{
    m_loading = true;
    m_button = b;
    m_label->setText(b.label);
    m_counter->setText(QStringLiteral("%1/%2").arg(b.label.size()).arg(SfxBoard::kLabelMax));
    m_file->setText(b.path.isEmpty() ? tr("(no file)") : QFileInfo(b.path).fileName());
    m_longWarning->setText(!b.path.isEmpty() && m_station.sfx().isLongFile(b.path)
                               ? tr("Longer than 30 s: it will play from disk, not from RAM.")
                               : QString());
    m_hotkey->setKeySequence(QKeySequence(b.hotkey));
    m_duck->setChecked(b.duckMusic);
    m_stopOthers->setChecked(b.stopOthers);
    m_loop->setChecked(b.loop);
    m_previewBtn->setChecked(false);
    m_loading = false;
}

void SfxButtonEditor::emitChanged()
{
    if (!m_loading)
        Q_EMIT changed(m_button);
}

} // namespace brs
