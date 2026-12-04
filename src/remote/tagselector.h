// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QStringList>
#include <QWidget>

class QCheckBox;
class QEvent;
class QHideEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QResizeEvent;
class QToolButton;

namespace Remote
{
    // All edits are a local draft. The caller owns submission to the server.
    class TagSelector final : public QWidget
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(TagSelector)

    public:
        explicit TagSelector(QWidget *parent = nullptr);

        QStringList tags() const;
        void setTags(const QStringList &tags);
        void setAvailableTags(const QStringList &tags);
        static QStringList normalizedTags(const QStringList &tags);

    signals:
        void tagsChanged();

    protected:
        void changeEvent(QEvent *event) override;
        bool eventFilter(QObject *watched, QEvent *event) override;
        void hideEvent(QHideEvent *event) override;
        void resizeEvent(QResizeEvent *event) override;

    private:
        void updateSummary();
        void rebuildCandidates();
        void applyFilter();
        void updateFullName();
        void addNames();
        void showPopup();
        void closePopup();

        QStringList m_tags;
        QStringList m_availableTags;
        QToolButton *m_summary;
        QWidget *m_popup;
        QLineEdit *m_search;
        QListWidget *m_list;
        QCheckBox *m_selectedOnly;
        QPlainTextEdit *m_fullName;
        QLabel *m_description;
        QLabel *m_status;
        QLineEdit *m_newNames;
        QPushButton *m_addNames;
        QPushButton *m_clear;
        QPushButton *m_done;
        bool m_preeditActive = false;
        bool m_preeditKey = false;
    };
}
