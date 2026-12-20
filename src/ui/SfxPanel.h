// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — quadro de vinhetas (seção 9.1): grade de botões com ícone e nome,
// páginas em abas, engrenagem para o modo de edição (Salvar/Cancelar), arrastar
// um botão sobre outro para trocar, soltar arquivos só no modo de edição.
#pragma once

#include <QAbstractButton>
#include <QWidget>

#include <vector>

#include "app/SfxBoard.h"

class QGridLayout;
class QLabel;
class QPushButton;
class QSpinBox;
class QTabBar;
class QToolButton;
class QFrame;

namespace brs {

class Station;
class SfxButtonEditor;
class SfxPanel;
class OutputSelector;

class SfxButtonWidget : public QAbstractButton {
    Q_OBJECT
public:
    SfxButtonWidget(SfxPanel *panel, int slot);
    int slot() const { return m_slot; }
    QSize sizeHint() const override { return {84, 76}; }
    QSize minimumSizeHint() const override { return {48, 44}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

private:
    SfxPanel *m_panel;
    int m_slot;
    QPoint m_pressPos;
};

class SfxPanel : public QWidget {
    Q_OBJECT
public:
    explicit SfxPanel(Station &station, QWidget *parent = nullptr);

    bool editing() const { return m_editing; }
    int currentPage() const { return m_page; }
    void setCurrentPage(int p);
    // Modo de edição: a engrenagem liga; Salvar grava; Cancelar descarta.
    void beginEdit();
    void saveEdit();
    void cancelEdit();
    // Botão clicado: toca/para (normal) ou abre o editor (edição).
    void activate(int slot);
    // Teclas 1–9 e 0: os 10 primeiros botões da página ativa.
    void triggerIndex(int index);
    // Edição: troca dois botões de lugar; associa um arquivo a um botão.
    void swapButtons(int a, int b);
    void assignFile(int slot, const QString &path);
    void setGrid(int rows, int cols);

    const std::vector<SfxPage> &pages() const; // as em edição, se editando
    const SfxButton &buttonAt(int slot) const;
    SfxButtonEditor *editor() const { return m_editor; }
    int selectedSlot() const { return m_selected; }
    QToolButton *gearButton() const { return m_gear; }
    Station &station() { return m_station; }

protected:
    void changeEvent(QEvent *e) override;

private:
    void rebuildGrid();
    void rebuildTabs();
    void retranslateUi();
    void updateProgress();
    void applyHotkeys();

    Station &m_station;
    bool m_editing = false;
    std::vector<SfxPage> m_edit;
    int m_page = 0;
    int m_selected = -1;
    QTabBar *m_tabs;
    QFrame *m_frame;
    QGridLayout *m_grid;
    std::vector<SfxButtonWidget *> m_buttons;
    SfxButtonEditor *m_editor;
    QLabel *m_editingLabel;
    QToolButton *m_gear;
    QPushButton *m_save;
    QPushButton *m_cancel;
    QWidget *m_editBar;
    QSpinBox *m_rows;
    QSpinBox *m_cols;
    QLabel *m_gridLabel;
    QToolButton *m_addPage;
    QToolButton *m_renamePage;
    QToolButton *m_removePage;
    QToolButton *m_export;
    QToolButton *m_import;
    OutputSelector *m_output;
    std::vector<QObject *> m_shortcuts;
};

} // namespace brs
