// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <QString>
#include <QStringView>

class QColor;
class QIcon;

class QSettings;

namespace Remote
{
    enum class ColorScheme
    {
        System,
        Light,
        Dark
    };

    enum class StyleChoice
    {
        System,
        Fusion
    };

    ColorScheme colorSchemeFromKey(QStringView key);
    QString colorSchemeKey(ColorScheme scheme);
    ColorScheme colorScheme();
    StyleChoice styleChoiceFromKey(QStringView key);
    QString styleKey(StyleChoice choice);
    StyleChoice styleChoice();
    QIcon themedIcon(const QString &name);
    QColor torrentStateColor(const QString &state);
    // System preserves the style active when the controller is first created.
    // System is always light; colorScheme() retains the requested Fusion preference.
    // New settings use Fusion with a dark color scheme.
    // Call after QApplication/settings creation.
    void initializeAppearance(const QSettings *settings = nullptr);
    // Changes existing native widgets; settings, when supplied, is GUI-only.
    void setColorScheme(ColorScheme scheme, QSettings *settings = nullptr);
    void setStyleChoice(StyleChoice choice, QSettings *settings = nullptr);
}
