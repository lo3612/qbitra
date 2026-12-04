// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "remotepathdialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardItemModel>
#include <QStringList>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

#include "connection.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString normalizedPath(QString path)
    {
        if (path.contains(QChar::Null))
            return {};
        // Only recognizable Windows paths use backslashes as separators.
        // Slash-rooted POSIX paths may contain literal backslashes.
        if (path.startsWith(u"\\\\") || ((path.size() >= 3) && path.at(0).isLetter()
            && (path.at(1) == u':') && ((path.at(2) == u'/') || (path.at(2) == u'\\'))))
        {
            path.replace(u'\\', u'/');
        }
        QString root;
        const QStringList parts = path.split(u'/', Qt::SkipEmptyParts);
        qsizetype firstPart = 0;
        if (path.startsWith(u"//") && !path.startsWith(u"///"))
        {
            // A UNC share is the remote root, irrespective of the client platform.
            if (parts.size() < 2)
                return path;
            root = u"//"_s + parts.at(0) + u'/' + parts.at(1);
            firstPart = 2;
        }
        else if (path.startsWith(u'/'))
        {
            root = u"/"_s;
        }
        else if ((path.size() >= 3) && path.at(0).isLetter() && (path.at(1) == u':') && (path.at(2) == u'/'))
        {
            root = path.first(3);
            firstPart = 1;
        }
        else
        {
            return path;
        }

        QStringList normalized;
        for (qsizetype index = firstPart; index < parts.size(); ++index)
        {
            const QString &part = parts.at(index);
            if (part == u".")
                continue;
            if (part == u"..")
            {
                if (!normalized.isEmpty())
                    normalized.removeLast();
            }
            else
            {
                normalized.append(part);
            }
        }
        if (normalized.isEmpty())
            return root;
        return root + (root.endsWith(u'/') ? QString() : u"/"_s) + normalized.join(u'/');
    }

    bool isAbsoluteRemotePath(const QString &path)
    {
        return !path.contains(QChar::Null) && (path.startsWith(u'/')
            || ((path.size() >= 3) && path.at(0).isLetter() && (path.at(1) == u':') && (path.at(2) == u'/')));
    }

    QString parentPath(const QString &path)
    {
        if ((path == u"/") || ((path.size() == 3) && (path.at(1) == u':')))
            return path;
        if (path.startsWith(u"//") && (path.count(u'/') <= 3))
            return path; // A remote UNC share is a navigation root.
        const qsizetype separator = path.lastIndexOf(u'/');
        if (separator == 0)
            return u"/"_s;
        if ((separator == 2) && (path.at(1) == u':'))
            return path.first(3);
        return (separator > 0) ? path.first(separator) : path;
    }
}

Remote::RemotePathDialog::RemotePathDialog(Connection *connection, const QString &initialPath, QWidget *parent)
    : QDialog(parent)
    , m_connection {connection}
    , m_path {new QLineEdit(this)}
    , m_go {new QPushButton(tr("Go"), this)}
    , m_up {new QPushButton(tr("Up"), this)}
    , m_tree {new QTreeView(this)}
    , m_model {new QStandardItemModel(this)}
    , m_status {new QLabel(this)}
    , m_buttons {new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this)}
{
    setObjectName(u"remotePathDialog"_s);
    setWindowTitle(tr("Choose a directory on the remote server"));
    resize(640, 420);
    m_path->setObjectName(u"remoteDirectoryPath"_s);
    m_go->setObjectName(u"remoteDirectoryGo"_s);
    m_up->setObjectName(u"remoteDirectoryUp"_s);
    m_tree->setObjectName(u"remoteDirectoryList"_s);
    m_status->setObjectName(u"remoteDirectoryStatus"_s);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    auto *layout = new QVBoxLayout(this);
    auto *notice = new QLabel(tr("These directories belong to the remote server. Local computer folders are not shown."), this);
    notice->setWordWrap(true);
    layout->addWidget(notice);
    auto *navigation = new QHBoxLayout;
    navigation->addWidget(m_up);
    navigation->addWidget(m_path, 1);
    navigation->addWidget(m_go);
    layout->addLayout(navigation);
    m_model->setHorizontalHeaderLabels({tr("Directory")});
    m_tree->setModel(m_model);
    m_tree->setRootIsDecorated(false);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(m_tree, 1);
    layout->addWidget(m_status);
    layout->addWidget(m_buttons);
    m_buttons->button(QDialogButtonBox::Ok)->setText(tr("Use this directory"));
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_buttons, &QDialogButtonBox::accepted, this, [this]
    {
        if (!m_requestID && !m_listedPath.isEmpty() && isSupported(m_connection)
            && (normalizedPath(m_path->text()) == m_listedPath))
            accept();
    });
    connect(m_go, &QPushButton::clicked, this, [this] { navigate(m_path->text()); });
    connect(m_path, &QLineEdit::textChanged, this, &RemotePathDialog::updateControls);
    connect(m_path, &QLineEdit::returnPressed, m_go, &QPushButton::click);
    connect(m_up, &QPushButton::clicked, this, [this] { navigate(parentPath(m_listedPath)); });
    connect(m_tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index)
    {
        navigate(index.data(Qt::UserRole).toString());
    });
    connect(m_connection, &Connection::resourceReceived, this,
        [this](const quint64 id, const QJsonValue &value, int)
    {
        if (id != m_requestID)
            return;
        m_requestID = 0;
        bool valid = value.isArray();
        QList<QStandardItem *> entries;
        for (const QJsonValue &entry : value.toArray())
        {
            const QString path = normalizedPath(entry.toString());
            if (!entry.isString() || !isAbsoluteRemotePath(path) || (path == m_requestedPath)
                || (parentPath(path) != m_requestedPath))
            {
                valid = false;
                break;
            }
            auto *item = new QStandardItem(path.section(u'/', -1));
            item->setData(path, Qt::UserRole);
            entries.append(item);
        }
        if (valid)
        {
            for (QStandardItem *item : entries)
                m_model->appendRow(item);
            m_model->sort(0);
            m_listedPath = m_requestedPath;
            m_status->setText(tr("Directory read from the remote server."));
        }
        else
        {
            qDeleteAll(entries);
            m_status->setText(tr("The server returned an invalid directory listing."));
        }
        updateControls();
    });
    connect(m_connection, &Connection::resourceFailed, this,
        [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (id != m_requestID)
            return;
        m_requestID = 0;
        m_status->setText(message);
        updateControls();
    });
    connect(m_connection, &Connection::sessionReset, this, &QDialog::reject);
    connect(m_connection, &Connection::stateChanged, this, [this](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            reject();
    });
    m_path->setText(initialPath.isEmpty() ? u"/"_s : initialPath);
    updateControls();
    QTimer::singleShot(0, this, [this] { navigate(m_path->text()); });
}

bool Remote::RemotePathDialog::isSupported(const Connection *connection)
{
    return connection && (connection->state() == Connection::State::Connected) && connection->profile()
        && connection->profile()->endpoint(Operation::DirectoryContent).has_value();
}

QString Remote::RemotePathDialog::selectedPath() const
{
    return m_listedPath;
}

void Remote::RemotePathDialog::navigate(const QString &path)
{
    if (m_requestID || !isSupported(m_connection))
        return;
    const QString normalized = normalizedPath(path);
    if (!isAbsoluteRemotePath(normalized))
    {
        m_status->setText(tr("Enter an absolute directory path on the remote server."));
        return;
    }
    m_listedPath.clear();
    m_requestedPath = normalized;
    m_path->setText(normalized);
    m_model->removeRows(0, m_model->rowCount());
    m_status->setText(tr("Reading the remote directory…"));
    m_requestID = m_connection->readResource(Operation::DirectoryContent,
        {{u"dirPath"_s, normalized}, {u"mode"_s, u"dirs"_s}, {u"withMetadata"_s, u"false"_s}});
    updateControls();
}

void Remote::RemotePathDialog::updateControls()
{
    const bool available = !m_requestID && isSupported(m_connection);
    m_path->setEnabled(available);
    m_go->setEnabled(available);
    m_tree->setEnabled(available);
    m_up->setEnabled(available && !m_listedPath.isEmpty() && (parentPath(m_listedPath) != m_listedPath));
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(available && !m_listedPath.isEmpty()
        && (normalizedPath(m_path->text()) == m_listedPath));
}
