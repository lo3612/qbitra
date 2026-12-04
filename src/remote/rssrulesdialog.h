// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <optional>

#include <QDialog>
#include <QJsonObject>
#include <QMap>

#include "apiprofile.h"

class QLabel;
class QListWidget;
class QPushButton;
class QShowEvent;

namespace Remote
{
    class Connection;

    class RSSRulesDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(RSSRulesDialog)

    public:
        explicit RSSRulesDialog(Connection *connection, QWidget *parent = nullptr);

    protected:
        void showEvent(QShowEvent *event) override;

    private:
        enum class EditMode
        {
            Add,
            Existing,
            Draft
        };

        struct RuleDraft
        {
            QString originalName;
            QString name;
            QJsonObject patch;
            QJsonObject definition;
            bool expanded = false;
        };

        enum class Verification
        {
            None,
            Set,
            Rename,
            Remove,
            Clone,
            Import
        };

        bool available() const;
        bool busy() const;
        void refresh();
        void read(Operation operation, const QMap<QString, QString> &parameters = {});
        void updateControls();
        void invalidateSession();
        void rebuildRules();
        void editRule(EditMode mode);
        void completeSave(const QJsonObject &rules);
        void renameRule();
        void removeRule();
        void cloneRule();
        void importRules();
        void exportRules();
        void previewMatches();
        void showMatches(const QJsonValue &value);
        void submit(Operation operation, const QMap<QString, QString> &parameters, Verification verification,
            const QString &name, const QString &newName = {}, const QJsonObject &expectedPatch = {},
            const QByteArray &upload = {});
        bool verify(const QJsonObject &rules) const;
        QString selectedName() const;

        Connection *m_connection;
        QListWidget *m_list;
        QLabel *m_status;
        QLabel *m_lastMatch;
        QPushButton *m_add;
        QPushButton *m_edit;
        QPushButton *m_restoreDraft;
        QPushButton *m_rename;
        QPushButton *m_remove;
        QPushButton *m_clone;
        QPushButton *m_import;
        QPushButton *m_export;
        QPushButton *m_preview;
        QPushButton *m_reload;
        QJsonObject m_rules;
        QJsonObject m_expectedPatch;
        std::optional<RuleDraft> m_draft = std::nullopt;
        QJsonObject m_saveBaseline;
        QJsonObject m_savePatch;
        QString m_saveName;
        bool m_preparingSave = false;
        bool m_saveExisting = false;
        bool m_saveExpanded = false;
        QString m_expectedName;
        QString m_expectedNewName;
        QString m_exportPath;
        QString m_previewName;
        quint64 m_generation = 0;
        quint64 m_readID = 0;
        quint64 m_writeID = 0;
        bool m_loaded = false;
        bool m_confirming = false;
        bool m_requiresReload = false;
        Operation m_readOperation = Operation::RSSRules;
        Verification m_verification = Verification::None;
    };
}
