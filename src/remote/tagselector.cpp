// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "tagselector.h"

#include <algorithm>
#include <functional>

#include <QCheckBox>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QSet>
#include <QSignalBlocker>
#include <QStyle>
#include <QTextOption>
#include <QToolButton>
#include <QVBoxLayout>

using namespace Qt::Literals::StringLiterals;

namespace
{
    class SummaryButton final : public QToolButton
    {
    public:
        using QToolButton::QToolButton;

        QSize sizeHint() const override
        {
            QSize size = QToolButton::sizeHint();
            size.setWidth(fontMetrics().averageCharWidth() * 24 + size.height());
            return size;
        }

        QSize minimumSizeHint() const override
        {
            QSize size = QToolButton::minimumSizeHint();
            size.setWidth(fontMetrics().averageCharWidth() * 10 + size.height());
            return size;
        }
    };

    class TagPopup final : public QFrame
    {
    public:
        explicit TagPopup(QWidget *parent)
            : QFrame(parent, Qt::Popup)
        {
            setFrameShape(QFrame::StyledPanel);
        }

        std::function<void()> closeRequested;
        std::function<bool()> preeditActive;

    protected:
        void keyPressEvent(QKeyEvent *event) override
        {
            // Editors receive composition keys first. Only handle keys which
            // they leave unhandled, without ending an active IME composition.
            const bool editorKey = (event->key() == Qt::Key_Escape) || (event->key() == Qt::Key_Return)
                || (event->key() == Qt::Key_Enter);
            if (editorKey && preeditActive && preeditActive())
            {
                event->ignore();
                return;
            }
            if (editorKey)
            {
                if (event->key() == Qt::Key_Escape)
                {
                    if (closeRequested) closeRequested();
                    event->accept();
                    return;
                }
                if ((event->key() == Qt::Key_Return) || (event->key() == Qt::Key_Enter))
                {
                    event->accept();
                    return;
                }
            }
            QFrame::keyPressEvent(event);
        }
    };
}

Remote::TagSelector::TagSelector(QWidget *parent)
    : QWidget(parent)
    , m_summary {new SummaryButton(this)}
    , m_popup {new TagPopup(this)}
    , m_search {new QLineEdit(m_popup)}
    , m_list {new QListWidget(m_popup)}
    , m_selectedOnly {new QCheckBox(tr("Selected only"), m_popup)}
    , m_fullName {new QPlainTextEdit(m_popup)}
    , m_description {new QLabel(m_popup)}
    , m_status {new QLabel(m_popup)}
    , m_newNames {new QLineEdit(m_popup)}
    , m_addNames {new QPushButton(tr("Add"), m_popup)}
    , m_clear {new QPushButton(tr("Clear selected"), m_popup)}
    , m_done {new QPushButton(tr("Done"), m_popup)}
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_summary);
    setFocusProxy(m_summary);
    m_summary->setObjectName(u"torrentTagSummary"_s);
    m_summary->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_summary->setFocusPolicy(Qt::StrongFocus);
    m_summary->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_summary->setArrowType(Qt::DownArrow);
    m_summary->setAccessibleName(tr("Tags"));
    m_summary->setToolTip(tr("Choose tags for this submission"));
    m_summary->installEventFilter(this);

    m_popup->setObjectName(u"torrentTagPopup"_s);
    auto *popup = static_cast<TagPopup *>(m_popup);
    popup->closeRequested = [this] { closePopup(); };
    popup->preeditActive = [this] { return m_preeditActive || m_preeditKey; };
    auto *popupLayout = new QVBoxLayout(m_popup);
    popupLayout->setSizeConstraint(QLayout::SetNoConstraint);
    m_search->setObjectName(u"torrentTagSearch"_s);
    m_search->setPlaceholderText(tr("Search tags"));
    m_search->setAccessibleName(tr("Search tags"));
    m_search->setClearButtonEnabled(true);
    popupLayout->addWidget(m_search);
    m_selectedOnly->setObjectName(u"torrentTagSelectedOnly"_s);
    popupLayout->addWidget(m_selectedOnly);

    m_list->setObjectName(u"torrentTagList"_s);
    m_list->setAccessibleName(tr("Available and selected tags"));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_list->setUniformItemSizes(true);
    m_list->setTabKeyNavigation(false);
    m_list->setTextElideMode(Qt::ElideRight);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    popupLayout->addWidget(m_list, 1);

    m_fullName->setObjectName(u"torrentTagFullName"_s);
    m_fullName->setReadOnly(true);
    m_fullName->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    m_fullName->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    m_fullName->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_fullName->setTabChangesFocus(true);
    m_fullName->setFocusPolicy(Qt::StrongFocus);
    m_fullName->setAccessibleName(tr("Full tag name"));
    m_fullName->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    popupLayout->addWidget(m_fullName);
    for (QLabel *label : {m_description, m_status})
    {
        label->setTextFormat(Qt::PlainText);
        label->setWordWrap(true);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    popupLayout->addWidget(m_description);

    auto *newNamesLayout = new QHBoxLayout;
    m_newNames->setObjectName(u"torrentTagNewNames"_s);
    m_newNames->setPlaceholderText(tr("New tags, separated by commas"));
    m_newNames->setAccessibleName(tr("New tag names"));
    m_newNames->setClearButtonEnabled(true);
    m_addNames->setObjectName(u"torrentTagAddNames"_s);
    newNamesLayout->addWidget(m_newNames, 1);
    newNamesLayout->addWidget(m_addNames);
    popupLayout->addLayout(newNamesLayout);
    popupLayout->addWidget(m_status);
    auto *buttons = new QHBoxLayout;
    m_clear->setObjectName(u"torrentTagClear"_s);
    m_done->setObjectName(u"torrentTagDone"_s);
    buttons->addWidget(m_clear);
    buttons->addStretch();
    buttons->addWidget(m_done);
    popupLayout->addLayout(buttons);
    for (QPushButton *button : {m_addNames, m_clear, m_done})
    {
        button->setAutoDefault(false);
        button->setDefault(false);
    }
    setTabOrder(m_search, m_selectedOnly);
    setTabOrder(m_selectedOnly, m_list);
    setTabOrder(m_list, m_fullName);
    setTabOrder(m_fullName, m_newNames);
    setTabOrder(m_newNames, m_addNames);
    setTabOrder(m_addNames, m_clear);
    setTabOrder(m_clear, m_done);
    m_addNames->setEnabled(false);
    m_popup->installEventFilter(this);
    for (QWidget *widget : m_popup->findChildren<QWidget *>())
        widget->installEventFilter(this);

    connect(m_summary, &QToolButton::clicked, this, &TagSelector::showPopup);
    connect(m_search, &QLineEdit::textChanged, this, &TagSelector::applyFilter);
    connect(m_selectedOnly, &QCheckBox::toggled, this, &TagSelector::applyFilter);
    connect(m_list, &QListWidget::currentItemChanged, this, &TagSelector::updateFullName);
    connect(m_list, &QListWidget::itemChanged, this, [this](const QListWidgetItem *item)
    {
        const QString name = item->text();
        QStringList selected = m_tags;
        if (item->checkState() == Qt::Checked)
            selected.append(name);
        else
            selected.removeAll(name);
        setTags(selected);
    });
    connect(m_newNames, &QLineEdit::textChanged, this, [this]
    {
        m_addNames->setEnabled(!m_newNames->text().trimmed().isEmpty());
    });
    connect(m_addNames, &QPushButton::clicked, this, &TagSelector::addNames);
    connect(m_clear, &QPushButton::clicked, this, [this] { setTags({}); });
    connect(m_done, &QPushButton::clicked, this, &TagSelector::closePopup);
    rebuildCandidates();
    updateSummary();
}

QStringList Remote::TagSelector::tags() const
{
    return m_tags;
}

QStringList Remote::TagSelector::normalizedTags(const QStringList &tags)
{
    QStringList result;
    QSet<QString> seen;
    for (const QString &tag : tags)
    {
        const QString name = tag.trimmed();
        if (!name.isEmpty() && !seen.contains(name))
        {
            result.append(name);
            seen.insert(name);
        }
    }
    return result;
}

void Remote::TagSelector::setTags(const QStringList &tags)
{
    const QStringList selected = normalizedTags(tags);
    if (m_tags == selected)
        return;
    m_tags = selected;
    rebuildCandidates();
    updateSummary();
    emit tagsChanged();
}

void Remote::TagSelector::setAvailableTags(const QStringList &tags)
{
    const QStringList available = normalizedTags(tags);
    if (m_availableTags == available)
        return;
    m_availableTags = available;
    rebuildCandidates();
}

void Remote::TagSelector::updateSummary()
{
    QString text = tr("No tags selected");
    if (!m_tags.isEmpty())
    {
        text = tr("%n tags selected", nullptr, static_cast<int>(m_tags.size()));
        if (m_tags.size() <= 2)
        {
            const QString names = m_tags.join(u", "_s);
            const int available = m_summary->width() - m_summary->height() * 2;
            if (m_summary->fontMetrics().horizontalAdvance(names) <= available)
                text = names;
        }
    }
    m_summary->setText(text);
    m_summary->setAccessibleDescription(tr("%n tags selected", nullptr, static_cast<int>(m_tags.size())));
    m_clear->setEnabled(!m_tags.isEmpty());
}

void Remote::TagSelector::rebuildCandidates()
{
    const QString current = m_list->currentItem() ? m_list->currentItem()->text() : QString();
    QStringList candidates = m_availableTags;
    candidates.append(m_tags);
    candidates = normalizedTags(candidates);
    std::sort(candidates.begin(), candidates.end(), [](const QString &left, const QString &right)
    {
        const int compared = QString::compare(left, right, Qt::CaseInsensitive);
        return compared ? (compared < 0) : (left < right);
    });
    const QSet<QString> selected(m_tags.cbegin(), m_tags.cend());
    const QSet<QString> available(m_availableTags.cbegin(), m_availableTags.cend());
    const QSignalBlocker blocker(m_list);
    m_list->clear();
    for (const QString &name : candidates)
    {
        auto *item = new QListWidgetItem(name, m_list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(selected.contains(name) ? Qt::Checked : Qt::Unchecked);
        const QString description = available.contains(name) ? tr("Existing server tag.")
            : tr("Local draft tag; the server has not been changed.");
        item->setToolTip(description);
        item->setData(Qt::AccessibleDescriptionRole, description);
        if (name == current)
            m_list->setCurrentItem(item);
    }
    applyFilter();
}

void Remote::TagSelector::applyFilter()
{
    const QString query = m_search->text();
    QListWidgetItem *firstVisible = nullptr;
    int shown = 0;
    for (int row = 0; row < m_list->count(); ++row)
    {
        QListWidgetItem *item = m_list->item(row);
        const bool visible = item->text().contains(query, Qt::CaseInsensitive)
            && (!m_selectedOnly->isChecked() || (item->checkState() == Qt::Checked));
        item->setHidden(!visible);
        if (visible)
        {
            ++shown;
            if (!firstVisible) firstVisible = item;
        }
    }
    if (!m_list->currentItem() || m_list->currentItem()->isHidden())
        m_list->setCurrentItem(firstVisible);
    m_status->setText(tr("%1 tags shown; %2 selected").arg(shown).arg(m_tags.size()));
    updateFullName();
}

void Remote::TagSelector::updateFullName()
{
    const QListWidgetItem *item = m_list->currentItem();
    if (!item || item->isHidden())
    {
        if (m_selectedOnly->isChecked() && m_tags.isEmpty())
        {
            m_fullName->setPlainText(tr("No tags selected"));
            m_description->setText(tr("Turn off Selected only to choose from available tags."));
        }
        else if (!m_list->count())
        {
            m_fullName->setPlainText(tr("No tags are available yet."));
            m_description->setText(tr("Add new tags below for this submission."));
        }
        else
        {
            m_fullName->setPlainText(tr("No tags match the current filters."));
            m_description->setText(tr("Change the search or turn off Selected only."));
        }
        return;
    }
    const QString name = item->text();
    m_fullName->setPlainText(name);
    m_description->setText(m_availableTags.contains(name) ? tr("Existing server tag.")
        : tr("Local draft tag; the server has not been changed."));
}

void Remote::TagSelector::addNames()
{
    const QString input = m_newNames->text();
    if (input.contains(QChar::Null) || input.contains(u'\r') || input.contains(u'\n'))
    {
        m_status->setText(tr("Tag names cannot contain line breaks or null characters."));
        m_newNames->setFocus();
        return;
    }
    const QStringList additions = normalizedTags(input.split(u','));
    if (additions.isEmpty())
    {
        m_status->setText(tr("Enter at least one tag name."));
        m_newNames->setFocus();
        return;
    }
    QStringList selected = m_tags;
    selected.append(additions);
    setTags(selected);
    m_newNames->clear();
    m_newNames->setFocus();
}

void Remote::TagSelector::showPopup()
{
    if (m_popup->isVisible())
    {
        closePopup();
        return;
    }
    const int lineHeight = fontMetrics().lineSpacing();
    m_fullName->setMinimumHeight(lineHeight * 3 + m_fullName->frameWidth() * 2);
    m_fullName->setMaximumHeight(lineHeight * 5 + m_fullName->frameWidth() * 2);
    m_list->setMinimumHeight(lineHeight * 5);
    const QPoint below = m_summary->mapToGlobal(QPoint(0, m_summary->height()));
    QScreen *target = QGuiApplication::screenAt(below);
    if (!target) target = m_summary->screen();
    const QRect available = target->availableGeometry();
    const int margin = (std::max)(0, style()->pixelMetric(QStyle::PM_LayoutLeftMargin, nullptr, this));
    const QRect bounds = available.adjusted(margin, margin, -margin, -margin);
    const QSize preferred((std::max)(width(), fontMetrics().averageCharWidth() * 52), lineHeight * 28);
    m_popup->resize(preferred.boundedTo(bounds.size()));
    const int above = m_summary->mapToGlobal(QPoint()).y() - m_popup->height();
    const int y = (below.y() + m_popup->height() <= bounds.bottom() + 1) ? below.y() : above;
    m_popup->move(std::clamp(below.x(), bounds.left(), (std::max)(bounds.left(), bounds.right() - m_popup->width() + 1)),
        std::clamp(y, bounds.top(), (std::max)(bounds.top(), bounds.bottom() - m_popup->height() + 1)));
    applyFilter();
    m_popup->show();
    m_search->setFocus(Qt::PopupFocusReason);
}

void Remote::TagSelector::closePopup()
{
    m_popup->hide();
    m_preeditKey = false;
    if (isEnabled() && isVisible())
        m_summary->setFocus(Qt::PopupFocusReason);
}

void Remote::TagSelector::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if ((event->type() == QEvent::EnabledChange) && !isEnabled())
        closePopup();
}

bool Remote::TagSelector::eventFilter(QObject *watched, QEvent *event)
{
    if ((event->type() == QEvent::KeyPress) && !m_preeditActive && !m_preeditKey
        && ((watched == m_addNames) || (watched == m_clear) || (watched == m_done)))
    {
        auto *key = static_cast<QKeyEvent *>(event);
        if (((key->key() == Qt::Key_Return) || (key->key() == Qt::Key_Enter))
            && (key->modifiers() == Qt::NoModifier))
        {
            static_cast<QPushButton *>(watched)->click();
            key->accept();
            return true;
        }
    }
    if ((watched == m_summary) && ((event->type() == QEvent::ShortcutOverride) || (event->type() == QEvent::KeyPress)))
    {
        auto *key = static_cast<QKeyEvent *>(event);
        if ((((key->key() == Qt::Key_Return) || (key->key() == Qt::Key_Enter))
            && (key->modifiers() == Qt::NoModifier))
            || ((key->key() == Qt::Key_Down) && (key->modifiers() == Qt::AltModifier)))
        {
            if (event->type() == QEvent::KeyPress) showPopup();
            key->accept();
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }
    if ((watched == m_search) || (watched == m_newNames))
    {
        if (event->type() == QEvent::InputMethod)
            m_preeditActive = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
        else if (event->type() == QEvent::FocusOut)
        {
            m_preeditActive = false;
            m_preeditKey = false;
        }
        else if ((event->type() == QEvent::KeyPress) || (event->type() == QEvent::KeyRelease))
        {
            const auto *key = static_cast<QKeyEvent *>(event);
            if ((key->key() == Qt::Key_Return) || (key->key() == Qt::Key_Enter) || (key->key() == Qt::Key_Escape))
                m_preeditKey = (event->type() == QEvent::KeyPress) && m_preeditActive;
            if ((watched == m_search) && (event->type() == QEvent::KeyPress) && !m_preeditActive
                && (key->key() == Qt::Key_Down) && (key->modifiers() == Qt::NoModifier) && m_list->currentItem())
            {
                m_list->setFocus(Qt::TabFocusReason);
                m_list->scrollToItem(m_list->currentItem());
                event->accept();
                return true;
            }
        }
    }
    if ((event->type() == QEvent::ShortcutOverride) && !m_preeditActive)
    {
        auto *key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return) || (key->key() == Qt::Key_Enter) || (key->key() == Qt::Key_Escape))
        {
            key->accept();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void Remote::TagSelector::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    closePopup();
}

void Remote::TagSelector::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateSummary();
}
