// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>
#include <optional>

#include <QDialog>
#include <QJsonObject>
#include <QMap>
#include <QPointer>
#include <QStringList>

class QCloseEvent;
class QDialogButtonBox;
class QLabel;
class QMessageBox;
class QPushButton;

namespace Ui
{
    class TorrentShareLimitsWidget;
}

namespace Remote
{
    class Connection;

    // Uses the official sharing form, with values and execution kept on the server.
    class TorrentShareLimitsDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(TorrentShareLimitsDialog)

    public:
        enum class Scope
        {
            Torrent,
            Category
        };

        explicit TorrentShareLimitsDialog(Connection *connection, Scope scope, const QString &target, QWidget *parent = nullptr);
        explicit TorrentShareLimitsDialog(Connection *connection, const QStringList &torrentIDs, QWidget *parent = nullptr);
        ~TorrentShareLimitsDialog() override;

    public slots:
        void accept() override;
        void reject() override;

    protected:
        void closeEvent(QCloseEvent *event) override;

    private:
        TorrentShareLimitsDialog(Connection *connection, Scope scope, const QStringList &targets, QWidget *parent);

        struct Values
        {
            double ratio;
            int seedingTime;
            int inactiveSeedingTime;
            QString action;
            QString mode;

            friend bool operator==(const Values &, const Values &) = default;
        };

        std::optional<Values> parseValues(const QJsonObject &object) const;
        static QJsonObject sharingFields(const QJsonObject &object);
        QJsonObject cachedTargets() const;
        QJsonObject responseTargets(const QJsonValue &value) const;
        Values editorValues() const;
        QMap<QString, QString> writeParameters(const Values &values) const;
        QString confirmationText(const Values &values) const;
        void displayValues(const Values &values);
        void displayMixedFields(const QList<Values> &values);
        void handleRead(const QJsonValue &value);
        void readValues(bool verifyWrite = false);
        void updateControls();
        void invalidateSession();
        bool supported() const;
        bool busy() const;
        bool hasChanges() const;

        Connection *m_connection;
        Scope m_scope;
        QStringList m_targets;
        std::unique_ptr<Ui::TorrentShareLimitsWidget> m_ui;
        QWidget *m_editor;
        QLabel *m_report;
        QLabel *m_status;
        QDialogButtonBox *m_buttons;
        QPushButton *m_reload;
        QPointer<QMessageBox> m_confirmation;
        std::optional<Values> m_baseline;
        std::optional<Values> m_submitted;
        QJsonObject m_cachedSnapshot;
        quint64 m_readID = 0;
        quint64 m_writeID = 0;
        bool m_sameSession = true;
        bool m_reading = false;
        bool m_writing = false;
        bool m_confirming = false;
        bool m_verifying = false;
        bool m_reloadRequired = false;
        bool m_mixed = false;
        bool m_ratioEditable = false;
        bool m_seedingTimeEditable = false;
        bool m_inactiveSeedingTimeEditable = false;
        bool m_inactiveSupported = false;
        bool m_actionSupported = false;
        bool m_extendedSupported = false;
    };
}
