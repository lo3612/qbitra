// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDialog>

class QCloseEvent;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;

namespace Remote
{
    class Connection;

    class LabelDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(LabelDialog)

    public:
        enum class Mode
        {
            CreateCategory,
            EditCategory,
            CreateTags
        };

        explicit LabelDialog(Connection *connection, Mode mode, const QString &category = {}, QWidget *parent = nullptr);

    public slots:
        void accept() override;
        void reject() override;

    protected:
        void closeEvent(QCloseEvent *event) override;

    private:
        void updateControls();

        Connection *m_connection;
        Mode m_mode;
        QString m_category;
        QString m_originalSavePath;
        QLineEdit *m_name = nullptr;
        QLineEdit *m_savePath = nullptr;
        QPlainTextEdit *m_tags = nullptr;
        QLabel *m_result;
        QDialogButtonBox *m_buttons;
        quint64 m_requestID = 0;
        bool m_inFlight = false;
        bool m_issuing = false;
        bool m_sameSession = true;
    };
}
