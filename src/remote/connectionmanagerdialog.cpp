// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "connectionmanagerdialog.h"

#include <QCheckBox>
#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QMenu>
#include <QTimer>
#include <algorithm>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QListView>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QProgressBar>
#include <QProgressDialog>
#include <QScreen>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

#include "serverprofiledelegate.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool isEnterKey(const QKeyEvent *event)
    {
        return event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
    }

    class ProfileEditor final : public QDialog
    {
    public:
        ProfileEditor(const Remote::ServerProfile &profile, const std::optional<Remote::StoredCredential> &credential, QWidget *parent)
            : QDialog {parent}
            , m_profile {profile}
            , m_originalProfile {profile}
        {
            setObjectName(u"profileEditorDialog"_s);
            setWindowTitle(profile.id.isEmpty() ? Remote::ConnectionManagerDialog::tr("Add remote connection") : Remote::ConnectionManagerDialog::tr("Edit remote connection"));
            auto *layout = new QVBoxLayout(this);
            m_scrollArea = new QScrollArea(this);
            m_scrollArea->setObjectName(u"profileEditorScrollArea"_s);
            m_scrollArea->setWidgetResizable(true);
            m_scrollArea->setFrameShape(QFrame::NoFrame);
            m_scrollArea->setFocusPolicy(Qt::NoFocus);
            auto *content = new QWidget(m_scrollArea);
            auto *contentLayout = new QVBoxLayout(content);
            contentLayout->setSizeConstraint(QLayout::SetMinimumSize);
            contentLayout->setContentsMargins(0, 0, 0, 0);
            auto *connectionGroup = new QGroupBox(Remote::ConnectionManagerDialog::tr("Connection"), content);
            connectionGroup->setObjectName(u"profileConnectionGroup"_s);
            auto *connectionForm = new QFormLayout(connectionGroup);
            connectionForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
            m_name = new QLineEdit(profile.name, this);
            m_name->setObjectName(u"profileNameEdit"_s);
            m_host = new QLineEdit(profile.host, this);
            m_host->setObjectName(u"profileHostEdit"_s);
            m_host->setPlaceholderText(u"localhost"_s);
            m_host->setToolTip(Remote::ConnectionManagerDialog::tr("Enter a host name or IP address. Set the port, HTTPS and WebUI path separately."));
            m_port = new QSpinBox(this);
            m_port->setObjectName(u"profilePortSpin"_s);
            m_port->setRange(1, 65535);
            m_port->setValue(profile.port);
            m_https = new QCheckBox(Remote::ConnectionManagerDialog::tr("Use HTTPS"), this);
            m_https->setObjectName(u"profileHttpsCheck"_s);
            m_https->setChecked(profile.https);
            m_path = new QLineEdit(profile.webUiPath, this);
            m_path->setObjectName(u"profileWebUiPathEdit"_s);
            m_path->setPlaceholderText(u"/qbittorrent"_s);
            connectionForm->addRow(Remote::ConnectionManagerDialog::tr("Name:"), m_name);
            connectionForm->addRow(Remote::ConnectionManagerDialog::tr("Host name or IP address:"), m_host);
            connectionForm->addRow(Remote::ConnectionManagerDialog::tr("Port:"), m_port);
            connectionForm->addRow(QString(), m_https);
            connectionForm->addRow(Remote::ConnectionManagerDialog::tr("WebUI path (optional):"), m_path);
            contentLayout->addWidget(connectionGroup);
            auto *authenticationGroup = new QGroupBox(Remote::ConnectionManagerDialog::tr("Authentication"), content);
            authenticationGroup->setObjectName(u"profileAuthenticationGroup"_s);
            auto *authenticationForm = new QFormLayout(authenticationGroup);
            authenticationForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
            m_auth = new QComboBox(this);
            m_auth->setObjectName(u"profileAuthenticationCombo"_s);
            m_auth->addItems({Remote::ConnectionManagerDialog::tr("Username and password"), Remote::ConnectionManagerDialog::tr("API key")});
            m_auth->setCurrentIndex(profile.authentication == Remote::Authentication::ApiKey ? 1 : 0);
            m_username = new QLineEdit(profile.username, this);
            m_username->setObjectName(u"profileUsernameEdit"_s);
            m_secret = new QLineEdit(this);
            m_secret->setObjectName(u"profileSecretEdit"_s);
            m_secret->setEchoMode(QLineEdit::Password);
            m_secretLabel = new QLabel(this);
            m_secretLabel->setBuddy(m_secret);
            m_savedCredential = credential;
            auto *credentialActions = new QWidget(authenticationGroup);
            credentialActions->setObjectName(u"profileCredentialActions"_s);
            auto *credentialLayout = new QHBoxLayout(credentialActions);
            credentialLayout->setContentsMargins(0, 0, 0, 0);
            auto *replace = new QPushButton(Remote::ConnectionManagerDialog::tr("Replace credentials"), credentialActions);
            auto *clear = new QPushButton(Remote::ConnectionManagerDialog::tr("Clear credentials"), credentialActions);
            for (auto *button : {replace, clear})
            {
                button->setAutoDefault(false);
                credentialLayout->addWidget(button);
            }
            credentialLayout->addStretch();
            credentialActions->setVisible(credential.has_value());
            if (credential)
            {
                m_secret->setPlaceholderText(Remote::ConnectionManagerDialog::tr("Existing credentials will be kept"));
                m_secret->setReadOnly(true);
            }
            const auto discardExisting = [this, credentialActions]
            {
                m_savedCredential.reset();
                m_secret->clear();
                m_secret->setPlaceholderText({});
                m_secret->setReadOnly(false);
                credentialActions->hide();
            };
            connect(replace, &QPushButton::clicked, this, [this, discardExisting]
            {
                discardExisting();
                m_secret->setFocus();
            });
            connect(clear, &QPushButton::clicked, this, discardExisting);
            m_remember = new QCheckBox(Remote::ConnectionManagerDialog::tr("Remember credentials securely"), this);
            m_remember->setObjectName(u"profileRememberCredentialsCheck"_s);
            m_remember->setChecked(profile.rememberCredentials);
            if (!Remote::CredentialStore::isAvailable())
            {
                m_remember->setChecked(false);
                m_remember->setEnabled(false);
            }
            m_credentialHint = new QLabel(this);
            m_credentialHint->setObjectName(u"profileCredentialHint"_s);
            m_credentialHint->setTextFormat(Qt::PlainText);
            m_credentialHint->setWordWrap(true);
            authenticationForm->addRow(Remote::ConnectionManagerDialog::tr("Authentication:"), m_auth);
            authenticationForm->addRow(Remote::ConnectionManagerDialog::tr("Username:"), m_username);
            authenticationForm->addRow(m_secretLabel, m_secret);
            authenticationForm->addRow(QString(), credentialActions);
            authenticationForm->addRow(QString(), m_remember);
            authenticationForm->addRow(m_credentialHint);
            contentLayout->addWidget(authenticationGroup);
            auto *optionsGroup = new QGroupBox(Remote::ConnectionManagerDialog::tr("Advanced options"), content);
            optionsGroup->setObjectName(u"profileOptionsGroup"_s);
            auto *optionsForm = new QFormLayout(optionsGroup);
            optionsForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
            m_autoReconnect = new QCheckBox(Remote::ConnectionManagerDialog::tr("Automatically reconnect after a network failure"), this);
            m_autoReconnect->setObjectName(u"profileAutoReconnectCheck"_s);
            m_autoReconnect->setChecked(profile.autoReconnect);
            m_autoConnectOnStartup = new QCheckBox(Remote::ConnectionManagerDialog::tr(
                "Automatically connect at startup when this is the default"), this);
            m_autoConnectOnStartup->setObjectName(u"profileAutoConnectOnStartupCheck"_s);
            m_autoConnectOnStartup->setChecked(profile.autoConnectOnStartup);
            m_default = new QCheckBox(Remote::ConnectionManagerDialog::tr("Use as the default connection"), this);
            m_default->setObjectName(u"profileDefaultCheck"_s);
            m_default->setChecked(profile.isDefault);
            m_note = new QPlainTextEdit(profile.note, this);
            m_note->setObjectName(u"profileNoteEdit"_s);
            m_note->setTabChangesFocus(true);
            m_note->setFixedHeight((3 * m_note->fontMetrics().lineSpacing()) + (2 * m_note->frameWidth()) + 8);
            optionsForm->addRow(QString(), m_autoReconnect);
            optionsForm->addRow(QString(), m_autoConnectOnStartup);
            contentLayout->addWidget(m_default);
            optionsForm->addRow(Remote::ConnectionManagerDialog::tr("Notes:"), m_note);
            contentLayout->addWidget(optionsGroup);
            contentLayout->addStretch();
            m_scrollArea->setWidget(content);
            layout->addWidget(m_scrollArea);
            m_status = new QLabel(this);
            m_status->setObjectName(u"profileEditorStatus"_s);
            m_status->setTextFormat(Qt::PlainText);
            m_status->setWordWrap(true);
            m_status->hide();
            layout->addWidget(m_status);
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
            buttons->setObjectName(u"profileEditorButtons"_s);
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::accepted, this, [this] { m_connectAfterSave = false; validateAndAccept(); });
            auto *saveConnect = buttons->addButton(Remote::ConnectionManagerDialog::tr("Save and connect"), QDialogButtonBox::ActionRole);
            saveConnect->setObjectName(u"profileSaveConnectButton"_s);
            connect(saveConnect, &QPushButton::clicked, this, [this] { m_connectAfterSave = true; validateAndAccept(); });
            connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
            connect(m_auth, &QComboBox::currentIndexChanged, this, &ProfileEditor::updateAuthentication);
            connect(m_remember, &QCheckBox::toggled, this, &ProfileEditor::updateCredentialHint);
            updateAuthentication();
            updateCredentialHint();
            auto *save = buttons->button(QDialogButtonBox::Save);
            auto *cancel = buttons->button(QDialogButtonBox::Cancel);
            save->setDefault(!profile.id.isEmpty());
            saveConnect->setDefault(profile.id.isEmpty());
            cancel->setAutoDefault(false);
            setTabOrder(m_name, m_host);
            setTabOrder(m_host, m_port);
            setTabOrder(m_port, m_https);
            setTabOrder(m_https, m_path);
            setTabOrder(m_path, m_auth);
            setTabOrder(m_auth, m_username);
            setTabOrder(m_username, m_secret);
            setTabOrder(m_secret, m_remember);
            setTabOrder(m_remember, m_default);
            setTabOrder(m_default, m_autoReconnect);
            setTabOrder(m_autoReconnect, m_autoConnectOnStartup);
            setTabOrder(m_autoConnectOnStartup, m_note);
            setTabOrder(m_note, save);
            setTabOrder(save, saveConnect);
            setTabOrder(saveConnect, cancel);
            m_name->setFocus();
            if (profile.id.isEmpty())
                m_name->selectAll();
            const QRect available = screen()->availableGeometry();
            const int preferredHeight = content->sizeHint().height() + buttons->sizeHint().height()
                + (2 * layout->spacing()) + layout->contentsMargins().top() + layout->contentsMargins().bottom();
            resize(qMin(580, available.width() * 9 / 10), qMin(preferredHeight, available.height() * 9 / 10));
        }
        Remote::ServerProfile profile() const
        {
            return m_profile;
        }

        QString secret() const
        {
            return m_savedCredential ? m_savedCredential->secret : m_secret->text();
        }

        bool connectAfterSave() const { return m_connectAfterSave; }

    protected:
        bool focusNextPrevChild(const bool next) override
        {
            const bool moved = QDialog::focusNextPrevChild(next);
            auto *field = focusWidget();
            if (moved && field && m_scrollArea->widget()->isAncestorOf(field))
            {
                while (field->parentWidget() && (field->parentWidget()->focusProxy() == field))
                    field = field->parentWidget();
                const QRect fieldRect(field->mapTo(m_scrollArea->widget(), QPoint()), field->size());
                // Editable widgets otherwise scroll only their caret into view.
                m_scrollArea->ensureVisible(fieldRect.center().x(), fieldRect.center().y(),
                    ((fieldRect.width() + 1) / 2) + 1, ((fieldRect.height() + 1) / 2) + 1);
            }
            return moved;
        }

    private:
        void updateAuthentication()
        {
            const bool usesPassword = m_auth->currentIndex() == 0;
            m_username->setEnabled(usesPassword);
            m_secretLabel->setText(usesPassword ? Remote::ConnectionManagerDialog::tr("Password:")
                : Remote::ConnectionManagerDialog::tr("API key:"));
        }

        void updateCredentialHint()
        {
            const QString sessionHint = Remote::ConnectionManagerDialog::tr("Credentials are kept only for this application session.");
            if (!Remote::CredentialStore::isAvailable())
                m_credentialHint->setText(Remote::CredentialStore::unavailableReason() + u" "_s + sessionHint);
            else
                m_credentialHint->setText(m_remember->isChecked()
                    ? Remote::ConnectionManagerDialog::tr("Credentials are saved securely only after a successful connection.") : sessionHint);
        }

        void showStatus(const QString &message)
        {
            m_status->setText(message);
            m_status->show();
        }

        void validateAndAccept()
        {
            if (validateProfile())
                accept();
        }

        bool validateProfile()
        {
            m_profile.name = m_name->text().trimmed();
            m_profile.host = m_host->text().trimmed();
            m_profile.port = static_cast<quint16>(m_port->value());
            m_profile.https = m_https->isChecked();
            m_profile.authentication = m_auth->currentIndex() == 1 ? Remote::Authentication::ApiKey : Remote::Authentication::UsernamePassword;
            m_profile.username = m_username->text().trimmed();
            m_profile.webUiPath = m_path->text().trimmed();
            m_profile.rememberCredentials = m_remember->isChecked();
            m_profile.autoReconnect = m_autoReconnect->isChecked();
            m_profile.autoConnectOnStartup = m_autoConnectOnStartup->isChecked();
            m_profile.isDefault = m_default->isChecked();
            m_profile.note = m_note->toPlainText().trimmed();
            QString error;
            Remote::ServerProfileField invalidField;
            if (!Remote::isValidServerProfile(m_profile, &error, &invalidField))
            {
                m_status->setText(error);
                m_status->show();
                QLineEdit *field = m_username;
                switch (invalidField)
                {
                case Remote::ServerProfileField::Name: field = m_name; break;
                case Remote::ServerProfileField::Host: field = m_host; break;
                case Remote::ServerProfileField::WebUiPath: field = m_path; break;
                case Remote::ServerProfileField::Username:
                case Remote::ServerProfileField::None: break;
                }
                field->setFocus();
                field->selectAll();
                m_scrollArea->ensureWidgetVisible(field);
                return false;
            }
            if (m_savedCredential && !Remote::hasSameCredentialIdentity(m_originalProfile, m_profile))
            {
                m_savedCredential.reset();
                m_secret->setPlaceholderText({});
                m_secret->setReadOnly(false);
                findChild<QWidget *>(u"profileCredentialActions"_s)->hide();
                showStatus(Remote::ConnectionManagerDialog::tr("The server address or account changed. Enter credentials for the new connection."));
                m_secret->setFocus();
                m_scrollArea->ensureWidgetVisible(m_secret);
                return false;
            }
            return true;
        }
        std::optional<Remote::StoredCredential> m_savedCredential;
        Remote::ServerProfile m_profile;
        const Remote::ServerProfile m_originalProfile;
        QLineEdit *m_name;
        bool m_connectAfterSave = false;
        QLineEdit *m_host;
        QSpinBox *m_port;
        QCheckBox *m_https;
        QComboBox *m_auth;
        QLineEdit *m_username;
        QLineEdit *m_secret;
        QLabel *m_secretLabel;
        QLineEdit *m_path;
        QCheckBox *m_remember;
        QLabel *m_credentialHint;
        QCheckBox *m_autoReconnect;
        QCheckBox *m_autoConnectOnStartup;
        QCheckBox *m_default;
        QPlainTextEdit *m_note;
        QLabel *m_status;
        QScrollArea *m_scrollArea;
    };
}

Remote::ConnectionManagerDialog::ConnectionManagerDialog(Connection *connection, QSettings *settings, QWidget *parent)
    : QDialog {parent}
    , m_connection {connection}
    , m_repository {settings}
    , m_model {new ServerProfileModel(this)}
{
    setWindowTitle(tr("Qbitra — Remote connections"));
    setObjectName(u"connectionManagerDialog"_s);
    auto *layout = new QVBoxLayout(this);
    auto *actions = new QHBoxLayout;
    m_add = new QPushButton(tr("Add…"), this);
    m_add->setObjectName(u"addServerProfileButton"_s);
    setThemedIcon(m_add, u"list-add"_s);
    m_more = new QPushButton(tr("More actions"), this);
    actions->addWidget(m_add);
    actions->addWidget(m_more);
    actions->addStretch();
    layout->addLayout(actions);

    auto *serversLabel = new QLabel(tr("Saved connections:"), this);
    layout->addWidget(serversLabel);
    auto *filterRow = new QHBoxLayout;
    m_filter = new QLineEdit(this);
    m_filter->setObjectName(u"serverProfilesFilter"_s);
    m_filter->setPlaceholderText(tr("Filter connections..."));
    m_sort = new QComboBox(this);
    m_sort->setObjectName(u"serverProfilesSort"_s);
    m_sort->addItems({tr("Saved order"), tr("Name"), tr("Default first")});
    filterRow->addWidget(m_filter, 1);
    filterRow->addWidget(m_sort);
    layout->addLayout(filterRow);
    m_servers = new QListView(this);
    m_servers->setObjectName(u"serverProfilesList"_s);
    m_servers->setModel(m_model);
    m_servers->setItemDelegate(new ServerProfileDelegate(m_servers));
    m_servers->setSelectionMode(QAbstractItemView::SingleSelection);
    m_servers->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_servers->setResizeMode(QListView::Adjust);
    m_servers->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_servers->setMinimumHeight(6 * fontMetrics().lineSpacing());
    m_servers->setAccessibleName(tr("Saved connections"));
    m_servers->installEventFilter(this);
    serversLabel->setBuddy(m_servers);
    layout->addWidget(m_servers, 1);
    m_emptyState = new QLabel(this);
    m_emptyState->setObjectName(u"connectionManagerEmptyState"_s);
    m_emptyState->setTextFormat(Qt::PlainText);
    m_emptyState->setAlignment(Qt::AlignCenter);
    m_emptyState->setWordWrap(true);
    m_emptyState->setMinimumHeight(6 * fontMetrics().lineSpacing());
    layout->addWidget(m_emptyState, 1);

    auto *menu = new QMenu(m_more);
    menu->setObjectName(u"serverProfileContextMenu"_s);
    m_edit = menu->addAction(tr("Edit…")); m_edit->setObjectName(u"editServerProfileAction"_s);
    m_default = menu->addAction(tr("Make default")); m_default->setObjectName(u"makeDefaultServerProfileAction"_s);
    m_remove = menu->addAction(tr("Delete")); m_remove->setObjectName(u"deleteServerProfileAction"_s);
    setThemedIcon(m_edit, u"edit-rename"_s);
    setThemedIcon(m_remove, u"list-remove"_s);
    m_more->setMenu(menu);
    m_servers->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_servers, &QWidget::customContextMenuRequested, this, [this, menu](const QPoint &point)
    {
        const auto index = m_servers->indexAt(point);
        if (!m_servers->isEnabled() || !index.isValid() || m_servers->isRowHidden(index.row()))
            return;
        m_servers->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);
        menu->popup(m_servers->viewport()->mapToGlobal(point));
    });

    m_summary = new QLabel(this);
    m_summary->setObjectName(u"connectionManagerSummary"_s);
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);
    m_status = new QLabel(this);
    m_status->setObjectName(u"connectionManagerStatus"_s);
    m_status->setTextFormat(Qt::PlainText);
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);

    m_certificateDetailsButton = new QPushButton(tr("Show certificate details"), this);
    m_certificateDetailsButton->setCheckable(true);
    layout->addWidget(m_certificateDetailsButton, 0, Qt::AlignLeft);
    m_certificateDetails = new QPlainTextEdit(this);
    m_certificateDetails->setAccessibleName(tr("Certificate error details"));
    m_certificateDetails->setReadOnly(true);
    m_certificateDetails->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    m_certificateDetails->setTabChangesFocus(true);
    m_certificateDetails->setFixedHeight((4 * m_certificateDetails->fontMetrics().lineSpacing())
        + (2 * m_certificateDetails->frameWidth()));
    m_certificateDetails->hide();
    layout->addWidget(m_certificateDetails);
    connect(m_certificateDetailsButton, &QPushButton::toggled, this, [this](const bool expanded)
    {
        m_certificateDetailsButton->setText(expanded ? tr("Hide certificate details") : tr("Show certificate details"));
        m_certificateDetails->setVisible(expanded);
    });

    m_connectionProgressBar = new QProgressBar(this);
    m_connectionProgressBar->setObjectName(u"connectionManagerProgress"_s);
    m_connectionProgressBar->setRange(0, 0);
    m_connectionProgressBar->setTextVisible(false);
    m_connectionProgressBar->setAccessibleName(tr("Remote connection"));
    layout->addWidget(m_connectionProgressBar);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this); buttons->setObjectName(u"connectionManagerButtons"_s);
    m_connect = buttons->addButton(tr("Connect"), QDialogButtonBox::AcceptRole); m_connect->setObjectName(u"connectServerProfileButton"_s);
    m_retryRead = buttons->addButton(tr("Retry reading"), QDialogButtonBox::ActionRole);
    layout->addWidget(buttons);
    connect(m_retryRead, &QPushButton::clicked, this, [this]
    {
        if (reloadProfiles())
        {
            if (m_servers->isVisible())
                m_servers->setFocus();
            else if (m_filter->isVisible())
                m_filter->setFocus();
            else
                m_add->setFocus();
        }
    });
    connect(m_add, &QPushButton::clicked, this, &ConnectionManagerDialog::addProfile);
    connect(m_edit, &QAction::triggered, this, &ConnectionManagerDialog::editProfile);
    connect(m_remove, &QAction::triggered, this, &ConnectionManagerDialog::removeProfile);
    connect(m_default, &QAction::triggered, this, &ConnectionManagerDialog::setDefaultProfile);
    connect(m_connect, &QPushButton::clicked, this, [this]
    {
        if (m_waitingForSync)
        {
            disconnectProfile();
            m_connectionStatus = tr("Connection canceled.");
            refreshStatus();
            if (m_servers->isEnabled())
                m_servers->setFocus();
        }
        else
        {
            const auto *profile = selectedProfile();
            const bool reauthenticate = profile && m_reauthenticationErrors.contains(profile->id);
            connectProfile(reauthenticate);
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_servers->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { updateSelection(); });
    connect(m_connection, &Connection::stateChanged, this, &ConnectionManagerDialog::updateConnectionState);
    connect(m_connection, &Connection::initialSyncStarted, this, [this]
    {
        if (m_waitingForSync && !m_connectionProgress)
        {
            m_connectionStatus = tr("Synchronizing…");
            refreshStatus();
        }
    });
    connect(m_connection, &Connection::synchronized, this, &ConnectionManagerDialog::onSynchronized);
    connect(m_connection, &Connection::sessionReset, this, [this]
    {
        m_activeProfileId.clear();
        m_activeProfile.reset();
        m_profileRequiringReconnect.clear();
        updateSelection();
    });
    connect(m_servers, &QListView::doubleClicked, this, [this](const QModelIndex &index)
    {
        if (m_waitingForSync || !index.isValid() || m_servers->isRowHidden(index.row()))
            return;
        m_servers->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);
        connectProfile();
    });
    connect(m_connection, &Connection::errorOccurred, this, [this](const Connection::Failure failure, const QString &message)
    {
        const bool switching = m_connectionProgress && m_waitingForSync;
        if (m_connection->state() == Connection::State::Reconnecting)
            m_connectionStatus = message;
        else
        {
            QString visibleMessage = message;
            QString rejectedProfileId;
            if ((failure == Connection::Failure::TLSCertificate) && m_waitingForSync && !m_connectionProgress)
            {
                m_certificateErrorProfileId = m_connectingProfileId;
                m_certificateDetails->setPlainText(message + u"\n\n"_s
                    + tr("Check the server certificate chain and your system's certificate trust settings."));
                visibleMessage.clear();
            }
            else if (failure == Connection::Failure::Transport && m_connectingProfile && !m_connectionProgress)
                visibleMessage.prepend(tr("Connection profile: %1").arg(m_connectingProfile->name) + u'\n');
            else if (failure == Connection::Failure::InvalidCredentials)
            {
                if (m_waitingForSync && !m_connectionProgress && m_reauthenticateOnCredentialRejection)
                    rejectedProfileId = m_connectingProfileId;
                QString credentialError;
                const auto &profile = m_connectingProfile ? m_connectingProfile : m_activeProfile;
                if (profile && !discardAuthenticationCredential(*profile, credentialError))
                    visibleMessage += u" "_s + credentialError;
            }
            m_enteredCredential.reset();
            m_waitingForSync = false;
            m_connectingProfileId.clear();
            m_connectingProfile.reset();
            if (rejectedProfileId.isEmpty())
                m_connectionStatus = visibleMessage;
            else
            {
                m_reauthenticationErrors.insert(rejectedProfileId, tr("Authentication failed.") + u" "_s + visibleMessage);
                m_connectionStatus.clear();
            }
            updateSelection();
        }
        refreshStatus();
        if (switching && !m_waitingForSync)
        {
            showError(m_connectionStatus);
            m_connectionProgress->reject();
        }
    });
    connect(this, &QDialog::rejected, this, [this]
    {
        if (m_waitingForSync)
            disconnectProfile();
    });
    QString startupProfile = m_repository.recentProfileId();
    const QString defaultProfileId = m_repository.defaultProfileId();
    const auto defaultProfile = m_repository.profile(defaultProfileId);
    m_startupAutoConnectPending = defaultProfile && defaultProfile->autoConnectOnStartup;
    if (m_startupAutoConnectPending)
        startupProfile = defaultProfileId;
    else if (startupProfile.isEmpty())
        startupProfile = defaultProfileId;
    reloadProfiles(startupProfile);
    connect(m_filter, &QLineEdit::textChanged, this, &ConnectionManagerDialog::filterProfiles);
    connect(m_sort, &QComboBox::currentIndexChanged, this, [this]
    {
        const auto *profile = selectedProfile();
        reloadProfiles(profile ? profile->id : QString());
    });
    updateConnectionState(m_connection->state());
    if (m_retryRead->isEnabled())
        m_retryRead->setFocus();
    else if (m_model->rowCount() == 0)
        m_add->setFocus();
    else
        m_servers->setFocus();
    resize(sizeHint().boundedTo(screen()->availableGeometry().size() * 0.9));
}

bool Remote::ConnectionManagerDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_servers && event->type() == QEvent::KeyPress)
    {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (isEnterKey(key))
        {
            if (!key->isAutoRepeat())
                connectProfile();
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

void Remote::ConnectionManagerDialog::keyPressEvent(QKeyEvent *event)
{
    // Buttons handle Enter themselves. Do not submit the default button when
    // a browse control (such as the filter) leaves the key unhandled.
    if (isEnterKey(event))
        event->accept();
    else
        QDialog::keyPressEvent(event);
}

void Remote::ConnectionManagerDialog::showEvent(QShowEvent *event)
{
    clearCertificateError();
    const QString id = selectedProfile() ? selectedProfile()->id : QString();
    reloadProfiles(id);
    QDialog::showEvent(event);
    if (!m_startupAutoConnectPending)
        return;
    m_startupAutoConnectPending = false;
    const QString defaultId = m_repository.defaultProfileId();
    const auto defaultProfile = m_repository.profile(defaultId);
    if (!defaultProfile || !defaultProfile->autoConnectOnStartup)
        return;
    QTimer::singleShot(0, this, [this, defaultId]
    {
        if (!isVisible() || m_waitingForSync || !reloadProfiles(defaultId))
            return;
        if (selectedProfile() && (selectedProfile()->id == defaultId))
            connectProfile();
    });
}

bool Remote::ConnectionManagerDialog::reloadProfiles(QString preferredId)
{
    const auto previousProfiles = m_repository.profiles();
    const bool recovering = !m_repository.loadError().isEmpty();
    if (!m_repository.reload())
    {
        showProfileLoadError();
        return false;
    }
    if (recovering && preferredId.isEmpty())
        preferredId = m_repository.recentProfileId();
    for (const auto &previous : previousProfiles)
    {
        const auto current = m_repository.profile(previous.id);
        const bool identityChanged = !current || !hasSameCredentialIdentity(previous, *current)
            || previous.credentialRevision != current->credentialRevision;
        if (identityChanged || previous.credentialReference != current->credentialReference
            || previous.rememberCredentials != current->rememberCredentials)
            m_reauthenticationErrors.remove(previous.id);
        if (identityChanged)
        {
            m_sessionCredentials.remove(previous.id);
            if (m_connectingProfileId == previous.id)
                disconnectProfile();
        }
        if (m_activeProfileId == previous.id)
        {
            if (!current)
                disconnectProfile();
            else if (identityChanged || previous.autoReconnect != current->autoReconnect
                || previous.rememberCredentials != current->rememberCredentials)
                m_profileRequiringReconnect = previous.id;
        }
    }
    auto profiles = m_repository.profiles();
    if (m_sort->currentIndex() != 0)
        std::stable_sort(profiles.begin(), profiles.end(), [this](const ServerProfile &a, const ServerProfile &b)
        {
            if (m_sort->currentIndex() == 2 && a.isDefault != b.isDefault)
                return a.isDefault;
            return QString::localeAwareCompare(a.name, b.name) < 0;
        });
    m_model->setProfiles(profiles);
    int selectedRow = 0;
    for (int row = 0; row < m_model->rowCount(); ++row)
    {
        if (m_model->profileAt(row)->isDefault)
            selectedRow = row;
        if (m_model->profileAt(row)->id == preferredId)
        {
            selectedRow = row;
            break;
        }
    }
    m_servers->setCurrentIndex(m_model->index(selectedRow));
    if (profiles.size() <= 1)
    {
        // Do not keep a filter the user can no longer see or clear.
        const QSignalBlocker blocker(m_filter);
        m_filter->clear();
    }
    filterProfiles();
    return true;
}

void Remote::ConnectionManagerDialog::showProfileLoadError()
{
    m_model->setProfiles({});
    updateSelection();
    if (m_connectionProgress)
    {
        showError(m_repository.loadError());
        m_operationStatus.clear();
    }
    else if (m_retryRead->isVisible() && m_retryRead->isEnabled())
        m_retryRead->setFocus();
}

void Remote::ConnectionManagerDialog::selectProfile(const QString &id)
{
    if (m_waitingForSync)
        return;
    m_filter->clear();
    if (!reloadProfiles(id))
        return;
    if (!selectedProfile() || selectedProfile()->id != id)
        return;
    QTimer::singleShot(0, this, [this, id]
    {
        if (isVisible() && selectedProfile() && selectedProfile()->id == id)
            connectProfile();
    });
}

int Remote::ConnectionManagerDialog::execProfile(const QString &id, QWidget *parent)
{
    if (isVisible() || m_connectionProgress || m_waitingForSync)
        return QDialog::Rejected;

    QProgressDialog progress(parent);
    progress.setObjectName(u"connectionSwitchProgress"_s);
    progress.setWindowTitle(tr("Switching server"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setRange(0, 0);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    progress.setCancelButtonText(tr("Cancel"));
    auto *label = new QLabel(&progress);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    progress.setLabel(label);
    m_connectionProgress = &progress;
    m_startupAutoConnectPending = false;
    connect(this, &QDialog::accepted, &progress, &QDialog::accept);
    connect(&progress, &QProgressDialog::canceled, &progress, &QDialog::reject);
    connect(&progress, &QDialog::rejected, this, [this]
    {
        if (m_waitingForSync)
            disconnectProfile();
    });

    m_filter->clear();
    if (!reloadProfiles(id))
    {
        m_connectionProgress = nullptr;
        return QDialog::Rejected;
    }
    if (!selectedProfile() || selectedProfile()->id != id)
    {
        showError(tr("This saved connection no longer exists. Choose another connection."));
        m_connectionProgress = nullptr;
        return QDialog::Rejected;
    }
    m_operationStatus.clear();
    m_connectionStatus = tr("Connecting…");
    refreshStatus();
    QTimer::singleShot(0, &progress, [this, &progress]
    {
        if (!progress.isVisible())
            return;
        connectProfile();
        // Credential entry may be canceled, or an already active profile reused.
        if (!m_waitingForSync && progress.isVisible())
            progress.reject();
    });
    const int result = progress.exec();
    m_connectionProgress = nullptr;
    return result;
}

void Remote::ConnectionManagerDialog::filterProfiles()
{
    int first = -1;
    for (int row = 0; row < m_model->rowCount(); ++row)
    {
        const auto *profile = m_model->profileAt(row);
        const QString text = profile->name + u' ' + serverProfileEndpoint(*profile);
        const bool shown = text.contains(m_filter->text(), Qt::CaseInsensitive);
        m_servers->setRowHidden(row, !shown);
        if (shown && first < 0) first = row;
    }
    m_noFilterMatches = (first < 0) && (m_model->rowCount() > 0);
    if (!selectedProfileIndex().isValid())
        m_servers->selectionModel()->setCurrentIndex(m_model->index(first), QItemSelectionModel::ClearAndSelect);
    updateSelection();
}

QModelIndex Remote::ConnectionManagerDialog::selectedProfileIndex() const
{
    if (!m_repository.loadError().isEmpty())
        return {};
    const auto index = m_servers->selectionModel()->selectedIndexes().value(0);
    return index.isValid() && !m_servers->isRowHidden(index.row()) ? index : QModelIndex();
}

const Remote::ServerProfile *Remote::ConnectionManagerDialog::selectedProfile() const
{
    return m_model->profileAt(selectedProfileIndex().row());
}

void Remote::ConnectionManagerDialog::updateSelection()
{
    const auto *profile = selectedProfile();
    if (!m_certificateErrorProfileId.isEmpty() && (!profile || (profile->id != m_certificateErrorProfileId)))
        clearCertificateError();
    const bool selected = profile != nullptr;
    const bool loadFailed = !m_repository.loadError().isEmpty();
    const bool busy = m_waitingForSync || loadFailed;
    const auto state = m_connection->state();
    m_connectionProgressBar->setVisible(m_waitingForSync || (state == Connection::State::Connecting)
        || (state == Connection::State::Authenticating) || (state == Connection::State::Reconnecting));
    const bool empty = m_model->rowCount() == 0;
    const bool showList = !loadFailed && !empty && !m_noFilterMatches;
    m_servers->setVisible(showList);
    m_emptyState->setVisible(!showList);
    if (!showList)
        m_emptyState->setText(loadFailed ? tr("Unable to read connection profiles.")
            : empty ? tr("No saved connections yet.\nChoose Add to set up your qBittorrent WebAPI server.")
            : tr("No connections match the filter."));
    const bool canBrowse = !loadFailed && (m_model->rowCount() > 1);
    m_filter->setVisible(canBrowse);
    m_sort->setVisible(canBrowse);
    m_retryRead->setVisible(loadFailed);
    m_retryRead->setEnabled(loadFailed && !m_waitingForSync);
    m_add->setEnabled(!busy);
    m_servers->setEnabled(!busy);
    m_filter->setEnabled(!busy);
    m_sort->setEnabled(!busy);
    m_more->setEnabled(selected && !busy);
    m_edit->setEnabled(selected && !busy);
    m_remove->setEnabled(selected && !busy);
    m_default->setEnabled(selected && !busy && !profile->isDefault);
    m_connect->setEnabled(m_waitingForSync || (selected && !busy));
    const bool active = profile && (m_connection->state() == Connection::State::Connected)
        && (m_activeProfileId == profile->id);
    const bool needsReconnect = profile && (m_profileRequiringReconnect == profile->id);
    const bool needsReauthentication = profile && !m_connectionProgress && m_reauthenticationErrors.contains(profile->id);
    m_connect->setText(m_waitingForSync ? tr("Cancel connection") : needsReauthentication ? tr("Re-authenticate")
        : needsReconnect ? tr("Reconnect") : active ? tr("Use connection") : tr("Connect"));
    m_add->setDefault(empty && !busy);
    m_connect->setDefault(selected && (!busy || m_waitingForSync));
    m_retryRead->setDefault(loadFailed && !m_waitingForSync);
    m_summary->setVisible(showList);
    if (profile)
    {
        QString summary = (profile->authentication == Authentication::ApiKey ? tr("API key")
            : tr("Username: %1").arg(profile->username));
        if (!profile->note.isEmpty())
        {
            const QString note = profile->note.simplified();
            summary += u'\n' + note.left(160) + (note.size() > 160 ? u"…"_s : QString());
        }
        if (needsReconnect)
            summary += u'\n' + tr("Settings changed. Reconnect to apply them.");
        m_summary->setText(summary);
    }
    else
        m_summary->setText(tr("No connection selected."));
    refreshStatus();
}

void Remote::ConnectionManagerDialog::refreshStatus()
{
    const bool certificateError = !m_certificateErrorProfileId.isEmpty() && !m_connectionProgress;
    m_certificateDetailsButton->setVisible(certificateError);
    const QString loadError = m_repository.loadError();
    const QString &operation = loadError.isEmpty() ? m_operationStatus : loadError;
    const auto *profile = selectedProfile();
    const QString reauthenticationError = (profile && !m_waitingForSync && !m_connectionProgress)
        ? m_reauthenticationErrors.value(profile->id) : QString();
    const QString connectionStatus = certificateError ? tr("TLS certificate verification failed.")
        : reauthenticationError.isEmpty() ? m_connectionStatus : reauthenticationError;
    QString status = operation.isEmpty() ? connectionStatus
        : connectionStatus.isEmpty() ? operation : connectionStatus + u'\n' + operation;
    if (m_connectingProfile && !m_connectionProgress)
    {
        const QString heading = m_switchingProfile ? tr("Switching to %1…") : tr("Connection profile: %1");
        status.prepend(heading.arg(m_connectingProfile->name) + u'\n');
    }
    m_status->setText(status);
    if (m_connectionProgress)
    {
        const QString target = profile ? profile->name : QString();
        m_connectionProgress->setLabelText(target + u'\n' + m_status->text());
    }
}

void Remote::ConnectionManagerDialog::clearCertificateError()
{
    if (m_certificateErrorProfileId.isEmpty())
        return;
    m_certificateErrorProfileId.clear();
    m_certificateDetailsButton->setChecked(false);
    m_certificateDetails->clear();
}

void Remote::ConnectionManagerDialog::addProfile()
{
    if (m_waitingForSync || !m_repository.loadError().isEmpty())
        return;
    ServerProfile blank {.name = tr("New connection"), .isDefault = m_repository.profiles().isEmpty()};
    ProfileEditor editor(blank, std::nullopt, this);
    if (editor.exec() != QDialog::Accepted)
        return;
    QString error;
    auto profile = editor.profile();
    if (!m_repository.saveProfile(profile, {}, &error))
    {
        showError(error);
        return;
    }
    if (!editor.secret().isEmpty())
        m_sessionCredentials.insert(profile.id, {profile.authentication, profile.username, editor.secret()});
    if (editor.connectAfterSave())
        selectProfile(profile.id);
    else
        reloadProfiles(profile.id);
}
void Remote::ConnectionManagerDialog::editProfile()
{
    const auto *current = selectedProfile();
    if (!current || m_waitingForSync)
        return;
    const ServerProfile original = *current;
    const auto credential = m_sessionCredentials.contains(original.id)
        ? std::optional<StoredCredential>(m_sessionCredentials.value(original.id))
        : (original.rememberCredentials && CredentialStore::isAvailable())
            ? CredentialStore::get(original.credentialReference) : std::nullopt;
    ProfileEditor editor(original, credential, this);
    if (editor.exec() != QDialog::Accepted)
        return;
    QString error;
    auto profile = editor.profile();
    const ServerProfile submitted = profile;
    const QString secret = editor.secret();
    const bool credentialChanged = credential ? (credential->secret != secret) : !secret.isEmpty();
    if (!m_repository.saveProfile(profile, {}, &error))
    {
        showError(error);
        return;
    }
    const bool identityChanged = !hasSameCredentialIdentity(original, profile);
    const bool mergedIdentityChanged = !hasSameCredentialIdentity(submitted, profile);
    if (credentialChanged || identityChanged || original.credentialRevision != profile.credentialRevision
        || original.credentialReference != profile.credentialReference || original.rememberCredentials != profile.rememberCredentials)
        m_reauthenticationErrors.remove(profile.id);
    QString credentialClearError;
    if (!mergedIdentityChanged && secret.isEmpty() && credential && profile.rememberCredentials && CredentialStore::isAvailable())
        m_repository.discardCredential(profile, &credentialClearError);
    if ((m_activeProfileId == profile.id)
        && (identityChanged || credentialChanged || (original.autoReconnect != profile.autoReconnect)
            || (!original.rememberCredentials && profile.rememberCredentials)))
        m_profileRequiringReconnect = profile.id;
    if (secret.isEmpty() || mergedIdentityChanged)
        m_sessionCredentials.remove(profile.id);
    else
        m_sessionCredentials.insert(profile.id, {profile.authentication, profile.username, secret});
    if (editor.connectAfterSave() && !mergedIdentityChanged && credentialClearError.isEmpty())
    {
        selectProfile(profile.id);
        return;
    }
    reloadProfiles(profile.id);
    if (mergedIdentityChanged)
        showError(tr("This connection's server address changed in another instance. Enter credentials again for the updated server."));
    if (!credentialClearError.isEmpty())
        showError(credentialClearError);
}
void Remote::ConnectionManagerDialog::removeProfile()
{
    const auto *current = selectedProfile();
    if (!current || m_waitingForSync) return;
    const QString id = current->id;
    const int row = selectedProfileIndex().row();
    const auto *neighbor = m_model->profileAt(row + 1 < m_model->rowCount() ? row + 1 : row - 1);
    const QString neighborId = neighbor ? neighbor->id : QString();
    QMessageBox confirmation(QMessageBox::Question, tr("Delete connection"), tr("Delete ‘%1’?").arg(current->name),
        QMessageBox::Yes | QMessageBox::No, this);
    confirmation.setTextFormat(Qt::PlainText);
    confirmation.setDefaultButton(QMessageBox::No);
    if (confirmation.exec() != QMessageBox::Yes)
        return;
    QString error;
    if (!m_repository.removeProfile(id, &error)) { showError(error); return; }
    if ((id == m_activeProfileId) || (id == m_connectingProfileId))
        disconnectProfile();
    m_sessionCredentials.remove(id);
    m_reauthenticationErrors.remove(id);
    if (m_profileRequiringReconnect == id) m_profileRequiringReconnect.clear();
    reloadProfiles(neighborId);
}
void Remote::ConnectionManagerDialog::setDefaultProfile()
{
    const auto *current = selectedProfile(); if (!current) return; QString error; if (!m_repository.setDefaultProfile(current->id, &error)) showError(error); else reloadProfiles(current->id);
}
bool Remote::ConnectionManagerDialog::connectionOptions(const ServerProfile &profile, ConnectionOptions &options,
    QString &error, std::optional<StoredCredential> &enteredCredential, const bool reauthenticate, bool &usedSavedCredential)
{
    const bool usesPassword = profile.authentication == Authentication::UsernamePassword;
    const bool hasSessionCredential = !reauthenticate && m_sessionCredentials.contains(profile.id);
    auto credential = hasSessionCredential ? m_sessionCredentials.value(profile.id) : StoredCredential();
    if (!reauthenticate && credential.secret.isEmpty() && profile.rememberCredentials && CredentialStore::isAvailable())
    {
        const auto stored = CredentialStore::get(profile.credentialReference, &error);
        if (stored)
            credential = *stored;
        else if (!error.isEmpty())
            return false;
    }
    usedSavedCredential = !credential.secret.isEmpty() && (credential.authentication == profile.authentication)
        && (!usesPassword || (credential.username == profile.username));
    if (!usedSavedCredential)
    {
        bool accepted = false;
        const QString label = usesPassword ? tr("Password for %1 on %2:").arg(profile.username, profile.name)
            : tr("API key for %1:").arg(profile.name);
        QWidget *promptParent = m_connectionProgress ? static_cast<QWidget *>(m_connectionProgress) : this;
        credential.secret = QInputDialog::getText(promptParent, tr("Remote connection"), label,
            QLineEdit::Password, {}, &accepted);
        if (!accepted || credential.secret.isEmpty())
            return false;
        credential.authentication = profile.authentication;
        credential.username = profile.username;
        enteredCredential = credential;
    }
    else if (hasSessionCredential)
        enteredCredential = credential;
    // A credential prompt can stay open while another instance edits this profile.
    if (!m_repository.reload())
    {
        showProfileLoadError();
        return false;
    }
    const auto current = m_repository.profile(profile.id);
    if (!current || !hasSameCredentialIdentity(profile, *current)
        || profile.credentialRevision != current->credentialRevision)
    {
        m_sessionCredentials.remove(profile.id);
        if (m_activeProfileId == profile.id)
            m_profileRequiringReconnect = profile.id;
        if (reloadProfiles(profile.id))
            error = tr("This connection changed in another instance. Select it again before connecting.");
        return false;
    }
    options = {
        .baseUrl = QUrl(serverProfileEndpoint(profile)),
        .username = usesPassword ? profile.username : QString(),
        .password = usesPassword ? credential.secret : QString(),
        .apiKey = usesPassword ? QString() : credential.secret,
        .autoReconnect = profile.autoReconnect
    };
    options.profileName = profile.name;
    return true;
}
void Remote::ConnectionManagerDialog::connectProfile(const bool reauthenticate)
{
    const auto *selected = selectedProfile();
    if (!selected || m_waitingForSync)
        return;
    const QString selectedId = selected->id;
    // Only the labeled action may open the replacement prompt. Quick switching
    // keeps its original credential flow.
    if (!m_connectionProgress && (m_reauthenticationErrors.contains(selectedId) != reauthenticate))
        return;
    if (!reloadProfiles(selectedId))
        return;
    selected = selectedProfile();
    if (!selected || selected->id != selectedId || (reauthenticate && !m_reauthenticationErrors.contains(selectedId)))
        return;
    const ServerProfile profile = *selected;
    if ((m_connection->state() == Connection::State::Connected) && (m_activeProfileId == profile.id)
        && (m_profileRequiringReconnect != profile.id))
    {
        accept();
        return;
    }
    ConnectionOptions options;
    QString error;
    std::optional<StoredCredential> enteredCredential = std::nullopt;
    bool usedSavedCredential = false;
    if (!connectionOptions(profile, options, error, enteredCredential, reauthenticate, usedSavedCredential))
    {
        if (!error.isEmpty())
            showError(error);
        return;
    }
    m_reauthenticateOnCredentialRejection = usedSavedCredential || reauthenticate;
    if (!m_connectionProgress)
        m_reauthenticationErrors.remove(profile.id);
    m_enteredCredential = std::move(enteredCredential);
    m_connectingProfileId = profile.id;
    m_connectingProfile = profile;
    // Capture the switch before disconnecting clears the active profile.
    m_switchingProfile = (m_connection->state() == Connection::State::Connected || !m_activeProfileId.isEmpty())
        && (m_activeProfileId != profile.id);
    m_waitingForSync = true;
    m_operationStatus.clear();
    m_connectionStatus = tr("Connecting…");
    updateSelection();
    if (!m_connectionProgress)
        m_connect->setFocus();
    // A selected profile can use the same endpoint with a different identity.
    if (m_connection->state() != Connection::State::Disconnected)
        m_connection->disconnectFromServer();
    m_connection->connectToServer(std::move(options));
}
void Remote::ConnectionManagerDialog::disconnectProfile()
{
    m_enteredCredential.reset();
    m_waitingForSync = false;
    m_connectingProfileId.clear();
    m_connectingProfile.reset();
    m_operationStatus.clear();
    m_connection->disconnectFromServer();
    m_connectionStatus = tr("Disconnected.");
    updateSelection();
}
void Remote::ConnectionManagerDialog::updateConnectionState(const Connection::State state)
{
    clearCertificateError();
    const int reconnectAttempts = m_connection->reconnectAttempts();
    const QString retryStatus = reconnectAttempts > 0
        ? tr("Retrying (%1/%2)…").arg(reconnectAttempts).arg(m_connection->maxReconnectAttempts()) : QString();
    switch (state)
    {
    case Connection::State::Disconnected:
        m_connectionStatus = tr("Disconnected.");
        break;
    case Connection::State::Connecting:
        m_connectionStatus = !retryStatus.isEmpty() ? retryStatus
            : !m_waitingForSync && !m_activeProfileId.isEmpty()
                ? tr("Connection interrupted. Reconnecting…") : tr("Connecting…");
        break;
    case Connection::State::Authenticating:
        m_connectionStatus = !retryStatus.isEmpty() ? retryStatus
            : !m_waitingForSync && !m_activeProfileId.isEmpty()
                ? tr("Reconnecting… Authenticating…") : tr("Authenticating…");
        break;
    case Connection::State::Connected:
    {
        const QString profileId = m_waitingForSync ? m_connectingProfileId : m_activeProfileId;
        const auto profile = m_repository.profile(profileId);
        m_connectionStatus = m_waitingForSync ? tr("Synchronizing…")
            : profile ? tr("Connected to %1.").arg(profile->name) : tr("Connected and synchronized.");
        break;
    }
    case Connection::State::Reconnecting:
        m_connectionStatus = retryStatus.isEmpty() ? tr("Connection interrupted. Reconnecting…") : retryStatus;
        break;
    case Connection::State::AuthenticationRequired:
        m_connectionStatus = tr("Authentication required.");
        break;
    case Connection::State::Failed:
        m_connectionStatus = tr("Connection failed.");
        break;
    }
    updateSelection();
    refreshStatus();
}
void Remote::ConnectionManagerDialog::onSynchronized()
{
    if (!m_waitingForSync)
        return;
    m_waitingForSync = false;
    m_activeProfileId = m_connectingProfileId;
    m_activeProfile = m_connectingProfile;
    m_reauthenticationErrors.remove(m_activeProfileId);
    const QString connectedProfileId = m_activeProfileId;
    QStringList warnings;
    QString credentialError;
    if (m_enteredCredential && m_activeProfile)
    {
        if (rememberCredential(*m_activeProfile, *m_enteredCredential, credentialError))
            m_activeProfile = m_repository.profile(m_activeProfileId);
        else
            warnings.append(tr("Connected, but the credential could not be saved. %1").arg(credentialError));
    }
    m_enteredCredential.reset();
    m_connectingProfileId.clear();
    m_connectingProfile.reset();
    QString settingsError;
    if (!m_repository.setRecentProfileId(m_activeProfileId, &settingsError))
        warnings.append(tr("Connected, but Qbitra could not remember the last server. %1").arg(settingsError));
    m_profileRequiringReconnect.clear();
    updateSelection();
    m_connectionStatus = tr("Connected and synchronized.");
    refreshStatus();
    if (!warnings.isEmpty())
        showError(warnings.join(u"\n\n"_s));
    if ((m_connection->state() == Connection::State::Connected) && (m_activeProfileId == connectedProfileId))
        accept();
}
void Remote::ConnectionManagerDialog::showError(const QString &message)
{
    m_operationStatus = message;
    refreshStatus();
    QWidget *promptParent = m_connectionProgress ? static_cast<QWidget *>(m_connectionProgress) : this;
    QMessageBox box(QMessageBox::Warning, tr("Remote connection"), message, QMessageBox::Ok, promptParent);
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

bool Remote::ConnectionManagerDialog::rememberCredential(const ServerProfile &profile, const StoredCredential &credential,
    QString &error)
{
    if (!m_repository.rememberCredential(profile, credential, &error))
        return false;
    m_sessionCredentials.insert(profile.id, credential);
    if (const auto updated = m_repository.profile(profile.id))
        m_model->upsert(*updated);
    return true;
}

bool Remote::ConnectionManagerDialog::discardAuthenticationCredential(const ServerProfile &profile, QString &error)
{
    if (!m_repository.discardCredential(profile, &error))
        return false;
    m_sessionCredentials.remove(profile.id);
    if (const auto updated = m_repository.profile(profile.id))
        m_model->upsert(*updated);
    return true;
}
