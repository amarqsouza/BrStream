// SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/StreamDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QStandardItemModel>

#include "app/Station.h"

namespace brs {

EncoderDialog::EncoderDialog(const EncoderConfig &cfg, const QStringList &formats, QWidget *parent)
    : QDialog(parent), m_cfg(cfg)
{
    setWindowTitle(tr("Encoder"));
    auto *form = new QFormLayout(this);
    m_name = new QLineEdit(cfg.name, this);
    m_enabled = new QCheckBox(tr("Start with \"Start all\""), this);
    m_enabled->setChecked(cfg.enabled);
    m_format = new QComboBox(this);
    for (const QString &f : {QStringLiteral("mp3"), QStringLiteral("aac"), QStringLiteral("heaac"), QStringLiteral("heaacv2")}) {
        m_format->addItem(Station::formatLabel(f), f);
        if (!formats.contains(f)) {
            // Sem o fdkaac, o HE-AAC aparece desabilitado com o aviso.
            auto *model = qobject_cast<QStandardItemModel *>(m_format->model());
            if (model)
                model->item(m_format->count() - 1)->setEnabled(false);
        }
    }
    m_format->setCurrentIndex(std::max(0, m_format->findData(cfg.format)));
    m_formatNote = new QLabel(this);
    m_formatNote->setStyleSheet(QStringLiteral("color:#e65100;"));
    if (!formats.contains(QStringLiteral("heaac")))
        m_formatNote->setText(tr("HE-AAC: install the fdkaac package"));
    m_bitrate = new QComboBox(this);
    m_protocol = new QComboBox(this);
    m_protocol->addItem(tr("Icecast 2"), int(ServerConfig::Protocol::Icecast));
    m_protocol->addItem(tr("SHOUTcast v1"), int(ServerConfig::Protocol::Shoutcast1));
    m_protocol->setCurrentIndex(cfg.target.protocol == ServerConfig::Protocol::Icecast ? 0 : 1);
    m_host = new QLineEdit(cfg.target.host, this);
    m_port = new QSpinBox(this);
    m_port->setRange(1, 65535);
    m_port->setValue(cfg.target.port);
    m_mount = new QLineEdit(cfg.target.mount, this);
    m_user = new QLineEdit(cfg.target.user, this);
    m_password = new QLineEdit(cfg.target.password, this);
    m_password->setEchoMode(QLineEdit::Password);
    m_tls = new QCheckBox(tr("Use TLS"), this);
    m_tls->setChecked(cfg.target.tls);
    m_public = new QCheckBox(tr("List in public directories"), this);
    m_public->setChecked(cfg.target.isPublic);
    m_station = new QLineEdit(cfg.target.name, this);
    m_genre = new QLineEdit(cfg.target.genre, this);
    m_description = new QLineEdit(cfg.target.description, this);
    m_url = new QLineEdit(cfg.target.url, this);

    form->addRow(tr("Name"), m_name);
    form->addRow(QString(), m_enabled);
    form->addRow(tr("Format"), m_format);
    form->addRow(QString(), m_formatNote);
    form->addRow(tr("Bitrate"), m_bitrate);
    form->addRow(tr("Server type"), m_protocol);
    form->addRow(tr("Host"), m_host);
    form->addRow(tr("Port"), m_port);
    form->addRow(tr("Mountpoint"), m_mount);
    form->addRow(tr("User"), m_user);
    form->addRow(tr("Password"), m_password);
    form->addRow(QString(), m_tls);
    form->addRow(QString(), m_public);
    form->addRow(tr("Station name"), m_station);
    form->addRow(tr("Genre"), m_genre);
    form->addRow(tr("Description"), m_description);
    form->addRow(tr("Website"), m_url);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(bb);
    auto syncProtocol = [this] {
        const bool ice = m_protocol->currentIndex() == 0;
        m_mount->setEnabled(ice);
        m_user->setEnabled(ice);
        m_tls->setEnabled(ice);
    };
    connect(m_protocol, &QComboBox::currentIndexChanged, this, syncProtocol);
    connect(m_format, &QComboBox::currentIndexChanged, this, &EncoderDialog::fillBitrates);
    syncProtocol();
    fillBitrates();
    m_bitrate->setCurrentIndex(std::max(0, m_bitrate->findData(cfg.bitrateKbps)));
}

// Taxas por formato (seção 12.1).
void EncoderDialog::fillBitrates()
{
    const int cur = m_bitrate->currentData().toInt();
    const QString f = m_format->currentData().toString();
    m_bitrate->clear();
    QList<int> rates;
    if (f.startsWith(QLatin1String("heaac")))
        rates = {24, 32, 40, 48, 56, 64};
    else
        rates = {32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    for (int k : rates)
        m_bitrate->addItem(tr("%1 kbps").arg(k), k);
    const int idx = m_bitrate->findData(cur);
    m_bitrate->setCurrentIndex(idx >= 0 ? idx : m_bitrate->findData(f.startsWith(QLatin1String("heaac")) ? 48 : 128));
}

EncoderConfig EncoderDialog::config() const
{
    EncoderConfig e = m_cfg;
    e.name = m_name->text().trimmed();
    e.enabled = m_enabled->isChecked();
    e.format = m_format->currentData().toString();
    e.bitrateKbps = m_bitrate->currentData().toInt();
    e.target.protocol = ServerConfig::Protocol(m_protocol->currentData().toInt());
    e.target.host = m_host->text().trimmed();
    e.target.port = m_port->value();
    e.target.mount = m_mount->text().trimmed();
    if (!e.target.mount.isEmpty() && !e.target.mount.startsWith(QLatin1Char('/')))
        e.target.mount.prepend(QLatin1Char('/'));
    e.target.user = m_user->text().trimmed();
    e.target.password = m_password->text();
    e.target.tls = m_tls->isChecked();
    e.target.isPublic = m_public->isChecked();
    e.target.name = m_station->text();
    e.target.genre = m_genre->text();
    e.target.description = m_description->text();
    e.target.url = m_url->text();
    e.target.bitrateKbps = e.bitrateKbps;
    return e;
}

} // namespace brs
