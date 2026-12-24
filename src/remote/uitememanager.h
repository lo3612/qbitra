// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>

#include <QColor>
#include <QIcon>
#include <QObject>
#include <QString>
#include <QHash>

#include "defaultthemestore.h"

class QSettings;
class QAction;
class QLabel;
class QSize;
class QWidget;
class QListWidgetItem;
class QTreeWidgetItem;

namespace Remote
{
    enum class ThemeColorMode
    {
        Light,
        Dark
    };

    class UIThemeManager final : public QObject
    {
        Q_OBJECT
        Q_DISABLE_COPY_MOVE(UIThemeManager)

    public:
        static UIThemeManager *instance();
        ~UIThemeManager() override;

        void initialize(const QSettings *settings);
        void setTheme(bool useCustomTheme, const QString &themePath, bool useSystemIcons);
        void setColorMode(ThemeColorMode mode);
        void apply();
        bool useCustomTheme() const;
        QString customThemePath() const;
        QString defaultThemeDirectory() const;

        bool validateTheme(const QString &themePath, QString *error = nullptr) const;
        bool reloadCustomTheme(QString *error = nullptr);
        void applyStyleSheet();
        void applyPalette();
        QColor color(const QString &id) const;
        QColor defaultThemeColor(const QString &id, ThemeColorMode mode) const;
        QString defaultThemeIconPath(const QString &id, ThemeColorMode mode) const;
        QString builtinThemeIconPath(const QString &id, ThemeColorMode mode) const;
        QIcon icon(const QString &id) const;

        bool loadDefaultThemeDraft(DefaultThemeDraft *draft, QString *error = nullptr) const;
        DefaultThemeSnapshot defaultThemeSnapshot() const;
        std::unique_ptr<DefaultThemeTransaction> prepareDefaultTheme(const DefaultThemeDraft &draft,
            const DefaultThemeSnapshot &baseline, QString *error = nullptr);
        bool commitDefaultTheme(DefaultThemeTransaction &transaction, QString *error = nullptr);

        bool storeDefaultTheme(const QHash<QString, QColor> &lightColors,
            const QHash<QString, QColor> &darkColors,
            const QHash<QString, QString> &lightIcons,
            const QHash<QString, QString> &darkIcons, QString *error = nullptr);

    signals:
        void themeChanged();
        void colorModeChanged();

    private:
        explicit UIThemeManager(QObject *parent = nullptr);
        void loadDefaultTheme();

        class ThemeSource;
        std::unique_ptr<ThemeSource> m_customTheme;
        mutable DefaultThemeSnapshot m_defaultSnapshot;
        QHash<QString, QIcon> m_defaultLightIcons;
        QHash<QString, QIcon> m_defaultDarkIcons;
        QHash<QString, QColor> m_defaultLightColors;
        QHash<QString, QColor> m_defaultDarkColors;
        ThemeColorMode m_colorMode = ThemeColorMode::Light;
        bool m_useCustomTheme = false;
        bool m_useSystemIcons = false;
        QString m_customThemePath;
    };

    QIcon themedIcon(const QString &name);
    QColor themedColor(const QString &id);
    void setThemedIcon(QWidget *widget, const QString &name);
    void setThemedIcon(QAction *action, const QString &name);
    void setThemedIcon(QListWidgetItem *item, const QString &name);
    void setThemedIcon(QTreeWidgetItem *item, const QString &name, int column = 0);
    void setThemedPixmap(QLabel *label, const QString &name, const QSize &size, qreal devicePixelRatio = 1.0);
}
