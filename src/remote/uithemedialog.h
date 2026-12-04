// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QDialog>
#include <QHash>
#include <QString>

class QSettings;

namespace Remote
{
    class UIThemeDialog final : public QDialog
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(UIThemeDialog)

    public:
        explicit UIThemeDialog(QSettings *settings, QWidget *parent = nullptr);
        ~UIThemeDialog() override;
        void accept() override;

    private:
        class ColorCell;
        class IconCell;

        QSettings *m_settings = nullptr;
        QHash<QString, ColorCell *> m_lightColors;
        QHash<QString, ColorCell *> m_darkColors;
        QHash<QString, IconCell *> m_lightIcons;
        QHash<QString, IconCell *> m_darkIcons;
    };
}
