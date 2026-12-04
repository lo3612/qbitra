// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Category field layout follows src/gui/torrentcategorydialog.ui.
// Tag dialog retains src/gui/torrenttagsdialog.ui and its upstream authorship.
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "labeldialog.h"

#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "branding.h"
#include "connection.h"
#include "ui_torrenttagsdialog.h"

using namespace Qt::Literals::StringLiterals;

Remote::LabelDialog::LabelDialog(Connection *connection, const Mode mode, const QString &category, QWidget *parent)
    : QDialog(parent)
    , m_connection {connection}
    , m_mode {mode}
    , m_category {category}
{
    setObjectName(u"remoteLabelDialog"_s);
    setWindowIcon(applicationIcon());
    QVBoxLayout *layout = nullptr;
    if (mode == Mode::CreateTags)
    {
        Ui::TorrentTagsDialog ui;
        ui.setupUi(this);
        // setupUi assigns the upstream form's object name.
        setObjectName(u"remoteLabelDialog"_s);
        layout = ui.verticalLayout;
        m_buttons = ui.buttonBox;
        auto *contentLayout = new QVBoxLayout(ui.scrollAreaWidgetContents);
        auto *hint = new QLabel(tr("Create tags on the remote server, one name per line. "
            "Commas and surrounding whitespace are not supported. Existing tags remain unchanged."), this);
        hint->setWordWrap(true);
        contentLayout->addWidget(hint);
        m_tags = new QPlainTextEdit(this);
        m_tags->setObjectName(u"newTagNames"_s);
        m_tags->setTabChangesFocus(true);
        contentLayout->addWidget(m_tags);
        setWindowTitle(tr("Create tags"));
        connect(m_tags, &QPlainTextEdit::textChanged, this, &LabelDialog::updateControls);
    }
    else
    {
        layout = new QVBoxLayout(this);
        auto *grid = new QGridLayout;
        m_name = new QLineEdit(this);
        m_name->setText(category);
        m_name->setObjectName(u"labelName"_s);
        auto *nameLabel = new QLabel(tr("Name:"), this);
        nameLabel->setBuddy(m_name);
        grid->addWidget(nameLabel, 0, 0);
        grid->addWidget(m_name, 0, 1);
        m_savePath = new QLineEdit(this);
        m_savePath->setObjectName(u"remoteCategorySavePath"_s);
        m_savePath->setPlaceholderText(tr("Use the server's category/default path"));
        auto *pathLabel = new QLabel(tr("Save path on remote server:"), this);
        pathLabel->setBuddy(m_savePath);
        grid->addWidget(pathLabel, 1, 0);
        grid->addWidget(m_savePath, 1, 1);
        layout->addLayout(grid);
        auto *hint = new QLabel(this);
        hint->setWordWrap(true);
        if (mode == Mode::EditCategory)
        {
            setWindowTitle(tr("Edit category save path"));
            m_name->setText(category);
            m_name->setReadOnly(true);
            m_originalSavePath = connection->store()->categories().value(category).toObject().value(u"savePath"_s).toString();
            m_savePath->setText(m_originalSavePath);
            hint->setText(tr("This changes the category's save path on the remote server. "
                "An empty path restores the server's category/default path. "
                "Automatically managed torrents, including affected subcategories, may move files or change "
                "management mode according to server settings. Category renaming is not supported here."));
        }
        else
        {
            setWindowTitle(tr("Create category"));
            hint->setText(tr("The category and save path belong to the remote server. "
                "Use / to separate subcategories. An empty path uses the server's category/default path."));
            const auto &profile = connection->profile();
            if (!profile || !profile->supports(Feature::CategorySavePath))
            {
                m_savePath->setEnabled(false);
                hint->setText(tr("This server supports category names only. Its default save path will be used."));
            }
        }
        layout->addWidget(hint);
        m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        m_buttons->setObjectName(u"buttonBox"_s);
        layout->addWidget(m_buttons);
        resize(510, 210);
        connect(m_name, &QLineEdit::textChanged, this, &LabelDialog::updateControls);
        connect(m_savePath, &QLineEdit::textChanged, this, &LabelDialog::updateControls);
    }
    m_result = new QLabel(this);
    m_result->setObjectName(u"labelManagementResult"_s);
    m_result->setTextFormat(Qt::PlainText);
    m_result->setWordWrap(true);
    m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_result->hide();
    layout->insertWidget(layout->count() - 1, m_result);
    m_buttons->button(QDialogButtonBox::Ok)->setText(mode == Mode::EditCategory ? tr("Apply save path") : tr("Create"));
    connect(m_buttons, &QDialogButtonBox::accepted, this, &LabelDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &LabelDialog::reject);
    connect(connection, &Connection::commandFinished, this, [this](const quint64 id)
    {
        if (!m_inFlight || (!m_issuing && (id != m_requestID)))
            return;
        m_inFlight = false;
        QDialog::accept();
    });
    connect(connection, &Connection::commandFailed, this, [this](const quint64 id, Connection::Failure, const QString &message)
    {
        if (!m_inFlight || (!m_issuing && (id != m_requestID)))
            return;
        m_inFlight = false;
        m_result->setText(tr("%1\nCheck the synchronized server state before submitting again. No automatic retry was made.").arg(message));
        m_result->show();
        updateControls();
    });
    const auto invalidate = [this]
    {
        if (!m_sameSession)
            return;
        m_sameSession = false;
        m_inFlight = false;
        QDialog::reject();
    };
    connect(connection, &Connection::sessionReset, this, invalidate);
    connect(connection, &Connection::stateChanged, this, [invalidate](const Connection::State state)
    {
        if (state != Connection::State::Connected)
            invalidate();
    });
    connect(connection->store(), &SyncStore::changed, this, &LabelDialog::updateControls);
    updateControls();
}

void Remote::LabelDialog::accept()
{
    if (m_inFlight || !m_sameSession || (m_connection->state() != Connection::State::Connected))
        return;
    if (m_mode == Mode::EditCategory)
    {
        const auto current = m_connection->store()->categories().value(m_category).toObject().value(u"savePath"_s);
        if (!m_connection->canEditCategory(m_category) || !current.isString() || (current.toString() != m_originalSavePath))
        {
            m_result->setText(tr("The category or its options changed. Close and reopen this dialog before editing."));
            m_result->show();
            return;
        }
        if (m_savePath->text() == m_originalSavePath)
            return;
    }
    m_inFlight = true;
    m_issuing = true;
    m_result->setText(tr("Waiting for the remote server to respond…"));
    m_result->show();
    updateControls();
    quint64 id = 0;
    if (m_mode == Mode::CreateTags)
    {
        QStringList tags = m_tags->toPlainText().split(u'\n');
        tags.removeAll(QString());
        id = m_connection->createTags(tags);
    }
    else if (m_mode == Mode::EditCategory)
        id = m_connection->editCategory(m_category, m_savePath->text());
    else
    {
        const auto &profile = m_connection->profile();
        const auto path = (profile && profile->supports(Feature::CategorySavePath))
            ? std::optional<QString>(m_savePath->text()) : std::nullopt;
        id = m_connection->createCategory(m_name->text(), path);
    }
    m_issuing = false;
    if (m_inFlight)
        m_requestID = id;
}

void Remote::LabelDialog::reject()
{
    if (!m_inFlight)
        QDialog::reject();
}

void Remote::LabelDialog::closeEvent(QCloseEvent *event)
{
    if (m_inFlight)
        event->ignore();
    else
        QDialog::closeEvent(event);
}

void Remote::LabelDialog::updateControls()
{
    const bool ready = m_sameSession && !m_inFlight && (m_connection->state() == Connection::State::Connected);
    if (m_name)
        m_name->setEnabled(ready);
    if (m_savePath)
    {
        const auto &profile = m_connection->profile();
        m_savePath->setEnabled(ready && profile && profile->supports(Feature::CategorySavePath));
    }
    if (m_tags)
        m_tags->setEnabled(ready);
    const bool hasInput = m_tags ? !m_tags->toPlainText().trimmed().isEmpty() : !m_name->text().trimmed().isEmpty();
    const bool changed = (m_mode != Mode::EditCategory) || (m_savePath->text() != m_originalSavePath);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(ready && hasInput && changed
        && ((m_mode != Mode::EditCategory) || m_connection->canEditCategory(m_category)));
    m_buttons->button(QDialogButtonBox::Cancel)->setEnabled(!m_inFlight);
}
