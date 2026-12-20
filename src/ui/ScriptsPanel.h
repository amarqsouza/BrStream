// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — painel de scripts (seção 11.1): lista, iniciar/parar, iniciar com
// o programa, editor com realce e números de linha, e o log de cada script.
#pragma once

#include <QWidget>

class QCheckBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

namespace brs {

class CodeEditor;
class Station;

class ScriptsPanel : public QWidget {
    Q_OBJECT
public:
    explicit ScriptsPanel(Station &station, QWidget *parent = nullptr);

    // Para os testes.
    QListWidget *list() const { return m_list; }
    CodeEditor *editor() const { return m_editor; }
    QPlainTextEdit *log() const { return m_log; }
    int64_t currentId() const;
    void select(int64_t id);
    int64_t createScript(const QString &name, const QString &source = {});
    bool saveCurrent();
    bool checkSyntax();
    void startCurrent();
    void stopCurrent();

protected:
    void changeEvent(QEvent *e) override;

private:
    void retranslateUi();
    void refresh();
    void loadCurrent();
    void updateStates();
    QString pathOf(int64_t id) const;

    Station &m_station;
    QListWidget *m_list;
    QPushButton *m_new, *m_import, *m_remove, *m_start, *m_stop, *m_save, *m_check;
    QCheckBox *m_autostart;
    CodeEditor *m_editor;
    QPlainTextEdit *m_log;
    QLabel *m_status;
    int64_t m_loaded = -1;
    bool m_loading = false;
};

} // namespace brs
