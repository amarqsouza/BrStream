// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — editor de um botão do quadro de vinhetas (seção 9.1, modo de edição).
#pragma once

#include <QWidget>

#include "app/SfxBoard.h"

class QCheckBox;
class QFileSystemModel;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeView;

namespace brs {

class Station;

class SfxButtonEditor : public QWidget {
    Q_OBJECT
public:
    explicit SfxButtonEditor(Station &station, QWidget *parent = nullptr);

    void setButton(const SfxButton &b);
    SfxButton button() const { return m_button; }

    // Para os testes e para soltar arquivos: escolhe o arquivo sem o explorador.
    void setFile(const QString &path);
    QLineEdit *labelEdit() const { return m_label; }
    QListWidget *gallery() const { return m_gallery; }
    QLabel *counter() const { return m_counter; }

Q_SIGNALS:
    void changed(const brs::SfxButton &b);

protected:
    void changeEvent(QEvent *e) override;

private:
    void retranslateUi();
    void fillGallery(const QString &filter);
    void emitChanged();

    Station &m_station;
    SfxButton m_button;
    bool m_loading = false;
    QLineEdit *m_search;
    QListWidget *m_gallery;
    QPushButton *m_customIcon;
    QLabel *m_labelTitle;
    QLineEdit *m_label;
    QLabel *m_counter;
    QLabel *m_fileTitle;
    QTreeView *m_explorer;
    QFileSystemModel *m_fs;
    QPushButton *m_previewBtn;
    QLabel *m_file;
    QLabel *m_longWarning;
    QPushButton *m_color;
    QPushButton *m_noColor;
    QLabel *m_hotkeyTitle;
    QKeySequenceEdit *m_hotkey;
    QCheckBox *m_duck;
    QCheckBox *m_stopOthers;
    QCheckBox *m_loop;
    QPushButton *m_clear;
};

} // namespace brs
