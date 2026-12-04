// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
#pragma once
#include <functional>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>

class QTableWidget;
class QCheckBox;
class QComboBox;
class QVBoxLayout;
class QWidget;
class QTreeView;
class QStandardItemModel;
class QPushButton;
class QLineEdit;
namespace Remote
{
    class Connection;
    class ServerPreferencesEditor final : public QObject
    {
        Q_OBJECT
    public:
        ServerPreferencesEditor(QWidget *owner, Connection *connection, QVBoxLayout *advancedLayout,
            std::function<void()> changed);
        void display(const QJsonObject &preferences);
        void setWritable(bool writable);
        QJsonObject changedFields() const;
        bool hasEditableFields() const;
        bool hasEditableFieldsWithin(const QWidget *container) const;
        bool editsComplete() const;

    private:
        struct Binding
        {
            QString key;
            QPointer<QWidget> widget;
            QPointer<QWidget> control;
            QStringList strings;
            QString minuteKey;
            bool inverted = false;
        };
        void bind(const QString &name, const QString &key, const QStringList &strings = {}, bool inverted = false);
        void observe(QWidget *widget);
        QJsonValue value(const Binding &binding) const;
        bool showValue(const Binding &binding, const QJsonValue &value);
        QWidget *makeEditor(const QString &key, const QJsonValue &value);
        void bindListButton(const QString &name, const QString &key, const QString &instructions);
        void requestInterfaceAddresses();
        void rebuildWatchedFolders();
        void editWatchedFolder(bool existing);
        QJsonObject m_watchedFolders;
        QPointer<QTreeView> m_watchedView;
        QStandardItemModel *m_watchedModel = nullptr;
        QList<QPointer<QPushButton>> m_watchButtons;
        QPointer<QLineEdit> m_apiKey;
        QList<QPointer<QPushButton>> m_keyButtons;
        quint64 m_keyRequest = 0;
        quint64 m_keyDeletion = 0;
        QPointer<QPushButton> m_testEmail;
        quint64 m_emailRequest = 0;
        QPointer<QCheckBox> m_searchHistory;
        QPointer<QCheckBox> m_searchResults;
        QPointer<QComboBox> m_networkInterface;
        QPointer<QComboBox> m_networkAddress;
        QString m_requestedInterface;
        quint64 m_interfaceRequest = 0;
        quint64 m_addressRequest = 0;
        QWidget *m_owner;
        Connection *m_connection;
        QTableWidget *m_table;
        QList<Binding> m_bindings;
        QList<Binding> m_extra;
        QJsonObject m_baseline;
        QJsonObject m_initial;
        std::function<void()> m_changed;
        bool m_loading = false;
        quint64 m_buildInfoID = 0;
        bool m_libtorrent2 = false;
        bool m_libtorrent21 = false;
    };
}
