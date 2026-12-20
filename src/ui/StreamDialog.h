// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
// BrStream — configuração de um encoder (seção 12): formato, taxa e servidor.
#pragma once

#include <QDialog>
#include <QStringList>

#include "library/Library.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace brs {

class EncoderDialog : public QDialog {
    Q_OBJECT
public:
    // formats: os disponíveis nesta instalação (o HE-AAC só com o fdkaac).
    EncoderDialog(const EncoderConfig &cfg, const QStringList &formats, QWidget *parent = nullptr);
    EncoderConfig config() const;

private:
    void fillBitrates();
    EncoderConfig m_cfg;
    QLineEdit *m_name;
    QCheckBox *m_enabled;
    QComboBox *m_format;
    QLabel *m_formatNote;
    QComboBox *m_bitrate;
    QComboBox *m_protocol;
    QLineEdit *m_host;
    QSpinBox *m_port;
    QLineEdit *m_mount;
    QLineEdit *m_user;
    QLineEdit *m_password;
    QCheckBox *m_tls;
    QCheckBox *m_public;
    QLineEdit *m_station;
    QLineEdit *m_genre;
    QLineEdit *m_description;
    QLineEdit *m_url;
};

} // namespace brs
