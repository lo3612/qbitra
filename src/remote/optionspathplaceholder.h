// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QWidget>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QLineEdit>
#include <QToolButton>
#include "connection.h"
#include "remotepathdialog.h"

namespace Remote
{
    // Server paths have manual entry and optional WebAPI directory browsing.
    class OptionsPathPlaceholder final : public QWidget
    {
    public:
        explicit OptionsPathPlaceholder(QWidget *parent = nullptr)
            : QWidget(parent)
        {
            auto *layout = new QHBoxLayout(this);
            layout->setContentsMargins(0, 0, 0, 0);
            m_edit = new QLineEdit(this);
            m_edit->setObjectName(QStringLiteral("remotePathValue"));
            m_browse = new QToolButton(this);
            m_browse->setText(QStringLiteral("…"));
            m_browse->setMinimumSize(m_browse->minimumSizeHint());
            layout->addWidget(m_edit);
            layout->addWidget(m_browse);
            m_browse->hide();
            connect(m_browse, &QToolButton::clicked, this, [this]
            {
                if (!m_localFileDialogCaption.isEmpty())
                {
                    const QString path = QFileDialog::getOpenFileName(this, m_localFileDialogCaption,
                        m_edit->text(), m_localFileDialogFilter);
                    if (!path.isEmpty())
                        m_edit->setText(path);
                    return;
                }
                if (!m_connection || !RemotePathDialog::isSupported(m_connection))
                    return;
                RemotePathDialog dialog(m_connection, m_edit->text(), this);
                if (dialog.exec() == QDialog::Accepted)
                    m_edit->setText(dialog.selectedPath());
            });
        }

        void bindConnection(Connection *connection)
        {
            m_connection = connection;
            m_browse->setVisible(RemotePathDialog::isSupported(connection));
        }

        QString text() const
        {
            return m_edit->text();
        }

        void setText(const QString &text)
        {
            m_edit->setText(text);
        }

        void setLocalFileDialog(const QString &caption, const QString &filter)
        {
            m_localFileDialogCaption = caption;
            m_localFileDialogFilter = filter;
            m_browse->setVisible(true);
            m_browse->setAccessibleName(caption);
        }

    private:
        QLineEdit *m_edit = nullptr;
        QToolButton *m_browse = nullptr;
        Connection *m_connection = nullptr;
        QString m_localFileDialogCaption;
        QString m_localFileDialogFilter;
    };
}
