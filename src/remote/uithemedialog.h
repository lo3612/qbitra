// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDialog>
#include <QHash>
#include <QString>

#include "defaultthemestore.h"

class QSettings;

namespace Remote
{
    class UIThemeDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(UIThemeDialog)

    public:
        explicit UIThemeDialog(const DefaultThemeDraft &draft, QWidget *parent = nullptr);
        explicit UIThemeDialog(QSettings *settings, QWidget *parent = nullptr);
        const DefaultThemeDraft &draft() const;
        ~UIThemeDialog() override;
        void accept() override;

    private:
        class ColorCell;
        class IconCell;

        DefaultThemeDraft m_draft;
        QString m_loadError;
        QHash<QString, ColorCell *> m_lightColors;
        QHash<QString, ColorCell *> m_darkColors;
        QHash<QString, IconCell *> m_lightIcons;
        QHash<QString, IconCell *> m_darkIcons;
    };
}
