// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/SfxPanel.h"

#include <QDrag>
#include <QDragEnterEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QSpinBox>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

#include "app/Station.h"
#include "library/Playlist.h"
#include "ui/IconGallery.h"
#include "ui/MimeTypes.h"
#include "ui/OutputSelector.h"
#include "ui/QueueModel.h"
#include "ui/SfxButtonEditor.h"

namespace brs {

// ---- Botão ------------------------------------------------------------------

SfxButtonWidget::SfxButtonWidget(SfxPanel *panel, int slot) : QAbstractButton(panel), m_panel(panel), m_slot(slot)
{
    setAcceptDrops(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    connect(this, &QAbstractButton::clicked, this, [this] { m_panel->activate(m_slot); });
}

void SfxButtonWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const SfxButton &b = m_panel->buttonAt(m_slot);
    const bool editing = m_panel->editing();
    const bool selected = editing && m_panel->selectedSlot() == m_slot;
    int64_t remaining = -1;
    const double prog = m_panel->station().sfx().progress(m_panel->currentPage(), m_slot,
                                                          m_panel->station().snapshot(), &remaining);
    const bool playing = !editing ? m_panel->station().sfx().isPlaying(m_panel->currentPage(), m_slot) : prog >= 0;
    QColor bg = b.color.isEmpty() ? QColor(52, 56, 64) : QColor(b.color);
    if (b.isEmpty())
        bg = QColor(40, 42, 46);
    if (playing)
        bg = bg.lighter(160); // tocando: destacado
    const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
    p.setPen(QPen(selected ? QColor(255, 193, 7) : (playing ? QColor(255, 255, 255) : QColor(20, 20, 20)), selected ? 3 : 1.5));
    p.setBrush(bg);
    p.drawRoundedRect(r, 8, 8);
    const QColor fg = bg.lightness() > 150 ? Qt::black : Qt::white;
    if (b.isEmpty()) {
        if (editing) {
            p.setPen(QPen(QColor(150, 150, 150), 3));
            const QPointF c = r.center();
            p.drawLine(c + QPointF(-10, 0), c + QPointF(10, 0));
            p.drawLine(c + QPointF(0, -10), c + QPointF(0, 10));
        }
        return;
    }
    const int labelH = fontMetrics().height() + 4;
    const int iconSide = int(std::min(r.width() - 12, r.height() - labelH - 10));
    if (iconSide > 8) {
        const QPixmap pm = icons::pixmap(b.icon.isEmpty() ? QStringLiteral("note") : b.icon, iconSide, fg);
        p.drawPixmap(QPointF(r.center().x() - iconSide / 2.0, r.top() + 5), pm);
    }
    p.setPen(fg);
    p.drawText(QRectF(r.left() + 2, r.bottom() - labelH, r.width() - 4, labelH), Qt::AlignCenter,
               fontMetrics().elidedText(b.label, Qt::ElideRight, int(r.width() - 6)));
    if (prog >= 0) {
        // Barra de progresso e tempo restante sobre o ícone.
        const QRectF bar(r.left() + 6, r.bottom() - labelH - 6, (r.width() - 12) * prog, 4);
        p.fillRect(QRectF(r.left() + 6, bar.top(), r.width() - 12, 4), QColor(0, 0, 0, 120));
        p.fillRect(bar, QColor(76, 175, 80));
        if (remaining >= 0) {
            QFont f = font();
            f.setBold(true);
            p.setFont(f);
            p.setPen(Qt::white);
            p.drawText(r.adjusted(4, 4, -4, 0), Qt::AlignTop | Qt::AlignRight, formatDuration(remaining));
        }
    }
}

void SfxButtonWidget::mousePressEvent(QMouseEvent *e)
{
    m_pressPos = e->position().toPoint();
    QAbstractButton::mousePressEvent(e);
}

void SfxButtonWidget::mouseMoveEvent(QMouseEvent *e)
{
    // No modo de edição, arrastar um botão sobre outro troca as posições.
    if (m_panel->editing() && (e->buttons() & Qt::LeftButton)
        && (e->position().toPoint() - m_pressPos).manhattanLength() > 8) {
        setDown(false);
        auto *drag = new QDrag(this);
        auto *md = new QMimeData;
        md->setData(mime::kSfxButton, QByteArray::number(m_slot));
        drag->setMimeData(md);
        drag->setPixmap(grab().scaled(48, 44, Qt::KeepAspectRatio));
        drag->exec(Qt::MoveAction);
        return;
    }
    QAbstractButton::mouseMoveEvent(e);
}

void SfxButtonWidget::dragEnterEvent(QDragEnterEvent *e)
{
    // Fora do modo de edição o drop é recusado (para não trocar uma vinheta sem querer).
    if (!m_panel->editing()) {
        e->ignore();
        return;
    }
    if (e->mimeData()->hasFormat(mime::kSfxButton))
        e->acceptProposedAction();
    else if (e->mimeData()->hasUrls())
        mime::acceptCopy(e);
}

void SfxButtonWidget::dropEvent(QDropEvent *e)
{
    if (!m_panel->editing())
        return;
    if (e->mimeData()->hasFormat(mime::kSfxButton)) {
        m_panel->swapButtons(e->mimeData()->data(mime::kSfxButton).toInt(), m_slot);
        e->acceptProposedAction();
    } else {
        for (const QUrl &u : e->mimeData()->urls())
            if (u.isLocalFile() && playlist::isAudioFile(u.toLocalFile())) {
                m_panel->assignFile(m_slot, u.toLocalFile());
                break;
            }
        mime::acceptCopy(e);
    }
}

// ---- Painel -----------------------------------------------------------------

SfxPanel::SfxPanel(Station &station, QWidget *parent) : QWidget(parent), m_station(station)
{
    auto *root = new QHBoxLayout(this);
    auto *left = new QVBoxLayout;
    auto *top = new QHBoxLayout;
    m_tabs = new QTabBar(this);
    m_tabs->setDocumentMode(true);
    m_tabs->setExpanding(false);
    top->addWidget(m_tabs, 1);
    m_output = new OutputSelector(station, Source::Sfx, false, this);
    top->addWidget(m_output);
    left->addLayout(top);

    m_editBar = new QWidget(this);
    auto *eb = new QHBoxLayout(m_editBar);
    eb->setContentsMargins(0, 0, 0, 0);
    m_gridLabel = new QLabel(this);
    m_rows = new QSpinBox(this);
    m_rows->setRange(2, 6);
    m_cols = new QSpinBox(this);
    m_cols->setRange(2, 8);
    m_addPage = new QToolButton(this);
    m_renamePage = new QToolButton(this);
    m_removePage = new QToolButton(this);
    m_export = new QToolButton(this);
    m_import = new QToolButton(this);
    for (QWidget *w : {static_cast<QWidget *>(m_gridLabel), static_cast<QWidget *>(m_rows), static_cast<QWidget *>(m_cols),
                       static_cast<QWidget *>(m_addPage), static_cast<QWidget *>(m_renamePage),
                       static_cast<QWidget *>(m_removePage), static_cast<QWidget *>(m_export),
                       static_cast<QWidget *>(m_import)})
        eb->addWidget(w);
    eb->addStretch(1);
    m_editBar->hide();
    left->addWidget(m_editBar);

    m_frame = new QFrame(this);
    m_frame->setObjectName(QStringLiteral("sfxFrame"));
    m_grid = new QGridLayout(m_frame);
    m_grid->setSpacing(4);
    left->addWidget(m_frame, 1);

    auto *bottom = new QHBoxLayout;
    m_editingLabel = new QLabel(this);
    m_editingLabel->setStyleSheet(QStringLiteral("color:#ffc107;font-weight:bold;"));
    m_save = new QPushButton(this);
    m_cancel = new QPushButton(this);
    m_gear = new QToolButton(this);
    m_gear->setText(QStringLiteral("⚙"));
    m_gear->setCheckable(true);
    bottom->addWidget(m_editingLabel);
    bottom->addStretch(1);
    bottom->addWidget(m_save);
    bottom->addWidget(m_cancel);
    bottom->addWidget(m_gear); // canto inferior direito
    left->addLayout(bottom);
    root->addLayout(left, 1);

    m_editor = new SfxButtonEditor(station, this);
    m_editor->hide();
    m_editor->setMinimumWidth(260);
    root->addWidget(m_editor);

    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        if (i >= 0)
            setCurrentPage(i);
    });
    connect(m_gear, &QToolButton::clicked, this, [this](bool on) {
        if (on)
            beginEdit();
        else
            saveEdit();
    });
    connect(m_save, &QPushButton::clicked, this, &SfxPanel::saveEdit);
    connect(m_cancel, &QPushButton::clicked, this, &SfxPanel::cancelEdit);
    connect(m_rows, &QSpinBox::valueChanged, this, [this](int) { setGrid(m_rows->value(), m_cols->value()); });
    connect(m_cols, &QSpinBox::valueChanged, this, [this](int) { setGrid(m_rows->value(), m_cols->value()); });
    connect(m_addPage, &QToolButton::clicked, this, [this] {
        SfxPage p;
        p.name = tr("Page %1").arg(m_edit.size() + 1);
        p.buttons.resize(12);
        m_edit.push_back(p);
        rebuildTabs();
        setCurrentPage(int(m_edit.size()) - 1);
    });
    connect(m_renamePage, &QToolButton::clicked, this, [this] {
        bool ok = false;
        const QString n = QInputDialog::getText(this, tr("Rename page"), tr("Name:"), QLineEdit::Normal,
                                                m_edit[size_t(m_page)].name, &ok);
        if (ok && !n.isEmpty()) {
            m_edit[size_t(m_page)].name = n;
            rebuildTabs();
        }
    });
    connect(m_removePage, &QToolButton::clicked, this, [this] {
        if (m_edit.size() <= 1)
            return;
        m_edit.erase(m_edit.begin() + m_page);
        rebuildTabs();
        setCurrentPage(std::max(0, m_page - 1));
    });
    connect(m_export, &QToolButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, tr("Export jingle board"), QString(), tr("Jingle board (*.brfx)"));
        QString err;
        if (!f.isEmpty() && !m_station.sfx().exportBrfx(f.endsWith(QLatin1String(".brfx")) ? f : f + QStringLiteral(".brfx"), &err))
            QMessageBox::warning(this, tr("Export"), err);
    });
    connect(m_import, &QToolButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Import jingle board"), QString(), tr("Jingle board (*.brfx)"));
        if (f.isEmpty())
            return;
        SfxBoard tmp(m_station.engine(), m_station.media());
        QString err;
        if (!tmp.importBrfx(f, &err)) {
            QMessageBox::warning(this, tr("Import"), err);
            return;
        }
        m_edit = tmp.pages();
        rebuildTabs();
        setCurrentPage(0);
    });
    connect(m_editor, &SfxButtonEditor::changed, this, [this](const SfxButton &b) {
        if (m_editing && m_selected >= 0) {
            m_edit[size_t(m_page)].buttons[size_t(m_selected)] = b;
            m_buttons[size_t(m_selected)]->update();
        }
    });
    connect(&station, &Station::snapshotUpdated, this, &SfxPanel::updateProgress);
    connect(&station, &Station::sfxChanged, this, &SfxPanel::updateProgress);

    rebuildTabs();
    rebuildGrid();
    applyHotkeys();
    retranslateUi();
}

const std::vector<SfxPage> &SfxPanel::pages() const { return m_editing ? m_edit : m_station.sfx().pages(); }

const SfxButton &SfxPanel::buttonAt(int slot) const
{
    static const SfxButton empty;
    const auto &ps = pages();
    if (m_page >= int(ps.size()) || slot < 0 || slot >= int(ps[size_t(m_page)].buttons.size()))
        return empty;
    return ps[size_t(m_page)].buttons[size_t(slot)];
}

void SfxPanel::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslateUi();
    QWidget::changeEvent(e);
}

void SfxPanel::retranslateUi()
{
    m_editingLabel->setText(m_editing ? tr("Editing") : QString());
    m_save->setText(tr("Save"));
    m_cancel->setText(tr("Cancel"));
    m_gear->setToolTip(tr("Edit the jingle board"));
    m_gridLabel->setText(tr("Rows × columns:"));
    m_addPage->setText(tr("New page"));
    m_renamePage->setText(tr("Rename"));
    m_removePage->setText(tr("Remove page"));
    m_export->setText(tr("Export…"));
    m_import->setText(tr("Import…"));
    m_save->setVisible(m_editing);
    m_cancel->setVisible(m_editing);
}

void SfxPanel::rebuildTabs()
{
    const QSignalBlocker b(m_tabs);
    while (m_tabs->count())
        m_tabs->removeTab(0);
    for (const auto &p : pages())
        m_tabs->addTab(p.name);
    m_tabs->setVisible(pages().size() > 1 || m_editing);
    m_tabs->setCurrentIndex(std::min(m_page, m_tabs->count() - 1));
}

void SfxPanel::setCurrentPage(int p)
{
    m_page = std::clamp(p, 0, std::max(0, int(pages().size()) - 1));
    m_selected = -1;
    {
        const QSignalBlocker b(m_tabs);
        m_tabs->setCurrentIndex(m_page);
    }
    rebuildGrid();
}

void SfxPanel::rebuildGrid()
{
    for (auto *b : m_buttons)
        b->deleteLater();
    m_buttons.clear();
    const auto &ps = pages();
    if (ps.empty())
        return;
    const SfxPage &page = ps[size_t(std::min(m_page, int(ps.size()) - 1))];
    for (int r = 0; r < page.rows; ++r)
        for (int c = 0; c < page.cols; ++c) {
            auto *w = new SfxButtonWidget(this, r * page.cols + c);
            m_grid->addWidget(w, r, c);
            m_buttons.push_back(w);
        }
    const QSignalBlocker b1(m_rows), b2(m_cols);
    m_rows->setValue(page.rows);
    m_cols->setValue(page.cols);
    // Borda de outra cor no modo de edição.
    m_frame->setStyleSheet(m_editing ? QStringLiteral("#sfxFrame{border:2px solid #ffc107;border-radius:6px;}")
                                     : QStringLiteral("#sfxFrame{border:2px solid transparent;}"));
}

void SfxPanel::beginEdit()
{
    if (m_editing)
        return;
    m_editing = true;
    m_edit = m_station.sfx().pages(); // cópia de trabalho
    m_gear->setChecked(true);
    m_editBar->show();
    m_editor->show();
    rebuildTabs();
    rebuildGrid();
    retranslateUi();
}

void SfxPanel::saveEdit()
{
    if (!m_editing)
        return;
    m_editing = false;
    m_station.sfx().setPages(m_edit);
    m_station.sfx().save(m_station.library());
    m_edit.clear();
    m_station.stopPreview();
    m_gear->setChecked(false);
    m_editBar->hide();
    m_editor->hide();
    m_selected = -1;
    setCurrentPage(m_page);
    rebuildTabs();
    applyHotkeys();
    retranslateUi();
}

void SfxPanel::cancelEdit()
{
    if (!m_editing)
        return;
    m_editing = false; // as mudanças feitas desde a engrenagem são descartadas
    m_edit.clear();
    m_station.stopPreview();
    m_gear->setChecked(false);
    m_editBar->hide();
    m_editor->hide();
    m_selected = -1;
    setCurrentPage(m_page);
    rebuildTabs();
    retranslateUi();
}

void SfxPanel::activate(int slot)
{
    if (m_editing) {
        // No modo de edição clicar não toca: abre o editor do botão.
        m_selected = slot;
        m_editor->setButton(buttonAt(slot));
        for (auto *b : m_buttons)
            b->update();
        return;
    }
    m_station.sfx().toggle(m_page, slot);
    updateProgress();
}

void SfxPanel::triggerIndex(int index)
{
    if (!m_editing)
        activate(index);
}

void SfxPanel::swapButtons(int a, int b)
{
    if (!m_editing || a == b)
        return;
    auto &btns = m_edit[size_t(m_page)].buttons;
    if (a < 0 || b < 0 || a >= int(btns.size()) || b >= int(btns.size()))
        return;
    std::swap(btns[size_t(a)], btns[size_t(b)]);
    for (auto *w : m_buttons)
        w->update();
}

void SfxPanel::assignFile(int slot, const QString &path)
{
    if (!m_editing)
        return;
    activate(slot); // seleciona e abre o editor
    m_editor->setFile(path);
}

void SfxPanel::setGrid(int rows, int cols)
{
    if (!m_editing)
        return;
    m_edit[size_t(m_page)].resize(rows, cols);
    m_selected = -1;
    rebuildGrid();
}

void SfxPanel::updateProgress()
{
    for (auto *b : m_buttons)
        b->update();
}

void SfxPanel::applyHotkeys()
{
    for (QObject *o : m_shortcuts)
        delete o;
    m_shortcuts.clear();
    // Atalho próprio de cada botão (da página ativa).
    const auto &ps = m_station.sfx().pages();
    for (size_t p = 0; p < ps.size(); ++p)
        for (size_t s = 0; s < ps[p].buttons.size(); ++s) {
            const SfxButton &b = ps[p].buttons[s];
            if (b.hotkey.isEmpty() || b.isEmpty())
                continue;
            auto *sc = new QShortcut(QKeySequence(b.hotkey), window(), nullptr, nullptr, Qt::ApplicationShortcut);
            connect(sc, &QShortcut::activated, this, [this, p, s] {
                if (!m_editing)
                    m_station.sfx().toggle(int(p), int(s));
            });
            m_shortcuts.push_back(sc);
        }
}

} // namespace brs
