// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "appearance.h"

#include <memory>

#include <QApplication>
#include <QEvent>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QTimer>

#include "gui/uithemecommon.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    using Remote::ThemeColorMode;
    using Remote::UIThemeManager;

    bool isLightPalette(const QPalette &palette)
    {
        return (palette.color(QPalette::Window).lightnessF() >= 0.5)
            && (palette.color(QPalette::Base).lightnessF() >= 0.5)
            && (palette.color(QPalette::Text).lightnessF() < 0.5);
    }

    QPalette fallbackPalette(const bool dark)
    {
        std::unique_ptr<QStyle> fusionStyle {QStyleFactory::create(u"Fusion"_s)};
        QPalette palette = fusionStyle ? fusionStyle->standardPalette() : QApplication::style()->standardPalette();
        if (!dark)
        {
            // Keep the platform-light fallback conservative for native Windows
            // controls that still choose their disabled raster internally.
            palette.setColor(QPalette::Window, QColor(240, 240, 240));
            palette.setColor(QPalette::WindowText, QColor(32, 32, 32));
            palette.setColor(QPalette::Base, QColor(255, 255, 255));
            palette.setColor(QPalette::AlternateBase, QColor(246, 246, 246));
            palette.setColor(QPalette::Text, QColor(32, 32, 32));
            palette.setColor(QPalette::Button, QColor(240, 240, 240));
            palette.setColor(QPalette::ButtonText, QColor(32, 32, 32));
            palette.setColor(QPalette::ToolTipBase, QColor(255, 255, 225));
            palette.setColor(QPalette::ToolTipText, QColor(32, 32, 32));
            palette.setColor(QPalette::BrightText, Qt::white);
            palette.setColor(QPalette::Highlight, QColor(0, 103, 192));
            palette.setColor(QPalette::HighlightedText, Qt::white);
            palette.setColor(QPalette::Link, QColor(0, 95, 184));
            palette.setColor(QPalette::LinkVisited, QColor(112, 55, 160));
            palette.setColor(QPalette::PlaceholderText, QColor(104, 104, 104));
            for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
                palette.setColor(QPalette::Disabled, role, QColor(115, 115, 115));
            palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(170, 170, 170));
            palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(32, 32, 32));
            return palette;
        }

        // These are the Fusion dark-palette roles. Keeping the role relationships
        // intact matters more than matching one platform's private theme colors.
        const QColor window {53, 53, 53};
        const QColor windowText {245, 245, 245};
        const QColor base {25, 25, 25};
        const QColor alternateBase {53, 53, 53};
        const QColor button {53, 53, 53};
        const QColor buttonText {245, 245, 245};
        const QColor highlight {42, 130, 218};
        const QColor highlightedText {255, 255, 255};
        const QColor link {120, 190, 255};
        const QColor visitedLink {215, 175, 255};
        const QColor placeholder {160, 160, 160};

        for (const auto group : {QPalette::Active, QPalette::Inactive})
        {
            palette.setColor(group, QPalette::Window, window);
            palette.setColor(group, QPalette::WindowText, windowText);
            palette.setColor(group, QPalette::Base, base);
            palette.setColor(group, QPalette::AlternateBase, alternateBase);
            palette.setColor(group, QPalette::Text, windowText);
            palette.setColor(group, QPalette::Button, button);
            palette.setColor(group, QPalette::ButtonText, buttonText);
            palette.setColor(group, QPalette::BrightText, Qt::white);
            palette.setColor(group, QPalette::Highlight, highlight);
            palette.setColor(group, QPalette::HighlightedText, highlightedText);
            palette.setColor(group, QPalette::Link, link);
            palette.setColor(group, QPalette::LinkVisited, visitedLink);
            palette.setColor(group, QPalette::PlaceholderText, placeholder);
        }
        palette.setColor(QPalette::Disabled, QPalette::Window, window);
        palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(160, 160, 160));
        palette.setColor(QPalette::Disabled, QPalette::Base, base);
        palette.setColor(QPalette::Disabled, QPalette::AlternateBase, alternateBase);
        palette.setColor(QPalette::Disabled, QPalette::Text, QColor(160, 160, 160));
        palette.setColor(QPalette::Disabled, QPalette::Button, button);
        palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(160, 160, 160));
        palette.setColor(QPalette::Disabled, QPalette::BrightText, QColor(160, 160, 160));
        palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(75, 75, 75));
        palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(205, 205, 205));
        palette.setColor(QPalette::Disabled, QPalette::Link, QColor(105, 150, 190));
        palette.setColor(QPalette::Disabled, QPalette::LinkVisited, QColor(145, 125, 175));
        palette.setColor(QPalette::Disabled, QPalette::PlaceholderText, QColor(105, 105, 105));
        return palette;
    }

    class AppearanceController final : public QObject
    {
    public:
        explicit AppearanceController(QApplication *application)
            : QObject(application)
            , m_systemStyle {QApplication::style()->objectName()}
            , m_systemPalette {QApplication::palette()}
        {
            // Our retained stylesheets only set geometry. Keep their text and fonts inherited
            // instead of letting Qt cache the old widget palette when the stylesheet is polished.
            QCoreApplication::setAttribute(Qt::AA_UseStyleSheetPropagationInWidgetStyles);
            setObjectName(u"remoteAppearanceController"_s);
            connect(UIThemeManager::instance(), &UIThemeManager::themeChanged, this, [this]
            {
                apply(requested);
            });
            application->installEventFilter(this);
            connect(application->styleHints(), &QStyleHints::colorSchemeChanged, this,
                [this]
                {
                    if (m_updating)
                        return;
                    // Qt signals before its platform palette has been refreshed.
                    // Read the latest choices when the deferred callback runs.
                    QTimer::singleShot(0, this, [this]
                    {
                        if ((requestedStyle == Remote::StyleChoice::System)
                            || (requested == Remote::ColorScheme::System))
                            apply(requested);
                        else
                            schedulePaletteCheck();
                    });
                });
        }

        Remote::ColorScheme requested = Remote::ColorScheme::System;
        Remote::StyleChoice requestedStyle = Remote::StyleChoice::System;

        void applyStyle(const Remote::StyleChoice choice)
        {
            requestedStyle = choice;
            apply(requested);
        }

        void apply(const Remote::ColorScheme scheme)
        {
            m_updating = true;
            requested = scheme;
            // Zero resolve mask removes our fallback overrides, restoring the platform palette.
            QPalette platformPalette;
            platformPalette.setResolveMask(0);
            QApplication::setPalette(platformPalette);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
            switch (effectiveScheme())
            {
            case Remote::ColorScheme::System:
                qApp->styleHints()->unsetColorScheme();
                break;
            case Remote::ColorScheme::Light:
                qApp->styleHints()->setColorScheme(Qt::ColorScheme::Light);
                break;
            case Remote::ColorScheme::Dark:
                qApp->styleHints()->setColorScheme(Qt::ColorScheme::Dark);
                break;
            }
#endif
            // Re-polish after applying the effective scheme. System remains native and light.
            applySelectedStyle();
            UIThemeManager::instance()->setColorMode(darkAppearanceActive()
                ? ThemeColorMode::Dark : ThemeColorMode::Light);
            UIThemeManager::instance()->apply();
            m_updating = false;
            schedulePaletteCheck();
        }

    protected:
        bool eventFilter(QObject *object, QEvent *event) override
        {
            if ((object == qApp) && (event->type() == QEvent::ApplicationPaletteChange) && !m_updating)
                schedulePaletteCheck();
            return QObject::eventFilter(object, event);
        }

    private:
        Remote::ColorScheme effectiveScheme() const
        {
            return (requestedStyle == Remote::StyleChoice::System) ? Remote::ColorScheme::Light : requested;
        }

        bool darkAppearanceActive() const
        {
            const auto scheme = effectiveScheme();
            if (scheme == Remote::ColorScheme::Dark)
                return true;
            if (scheme == Remote::ColorScheme::Light)
                return false;
            if (qApp->styleHints()->colorScheme() == Qt::ColorScheme::Dark)
                return true;
            if (qApp->styleHints()->colorScheme() == Qt::ColorScheme::Light)
                return false;
            return m_systemPalette.color(QPalette::Window).lightnessF() < 0.5;
        }

        void applySelectedStyle()
        {
            QStyle *style = QStyleFactory::create((requestedStyle == Remote::StyleChoice::System) ? m_systemStyle : u"Fusion"_s);
            if (!style)
                return;
            QApplication::setStyle(style);
        }

        void applyThemeColors(const ThemeColorMode mode)
        {
            auto *theme = UIThemeManager::instance();
            theme->setColorMode(mode);
            theme->applyStyleSheet();
            theme->applyPalette();
        }

        void schedulePaletteCheck()
        {
            if (m_checkPending || m_updating)
                return;
            m_checkPending = true;
            // QStyleHints emits before Qt has installed the new platform palette.
            QTimer::singleShot(0, this, [this]
            {
                m_checkPending = false;
                if (requestedStyle == Remote::StyleChoice::System)
                {
                    if (isLightPalette(QApplication::palette()))
                    {
                        m_updating = true;
                        applyThemeColors(ThemeColorMode::Light);
                        m_updating = false;
                        return;
                    }
                    // Qt < 6.8 cannot request a platform color scheme. Restore
                    // the native light palette, using the existing light fallback
                    // only when the platform still supplies dark colors.
                    const QPalette nativePalette = QApplication::style()->standardPalette();
                    m_updating = true;
                    QApplication::setPalette(isLightPalette(nativePalette) ? nativePalette : fallbackPalette(false));
                    applyThemeColors(ThemeColorMode::Light);
                    m_updating = false;
                    return;
                }
                // Like upstream UIThemeManager, let Qt supply all Fusion palette
                // roles on platforms supporting color-scheme requests. A palette
                // assembled here would override Window/Base and leave bevel roles
                // from the light palette in dark mode.
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
                if ((QApplication::platformName() != u"offscreen") && (QApplication::platformName() != u"minimal"))
                {
                    m_updating = true;
                    applyThemeColors(darkAppearanceActive() ? ThemeColorMode::Dark : ThemeColorMode::Light);
                    m_updating = false;
                    return;
                }
#endif
                // Older Qt and headless plugins cannot provide a dark palette.
                m_updating = true;
                QApplication::setPalette(fallbackPalette(darkAppearanceActive()));
                applyThemeColors(darkAppearanceActive() ? ThemeColorMode::Dark : ThemeColorMode::Light);
                m_updating = false;
            });
        }

        bool m_updating = false;
        bool m_checkPending = false;
        QString m_systemStyle;
        QPalette m_systemPalette;
    };

    AppearanceController *controller()
    {
        const auto children = qApp->children();
        for (QObject *child : children)
        {
            if (child->objectName() == u"remoteAppearanceController")
                return static_cast<AppearanceController *>(child);
        }
        return new AppearanceController(qApp);
    }
}

Remote::ColorScheme Remote::colorSchemeFromKey(const QStringView key)
{
    if (key == u"light")
        return ColorScheme::Light;
    if (key == u"dark")
        return ColorScheme::Dark;
    return ColorScheme::System;
}

QString Remote::colorSchemeKey(const ColorScheme scheme)
{
    switch (scheme)
    {
    case ColorScheme::System: return u"system"_s;
    case ColorScheme::Light: return u"light"_s;
    case ColorScheme::Dark: return u"dark"_s;
    }
    return u"system"_s;
}

Remote::ColorScheme Remote::colorScheme()
{
    return controller()->requested;
}

Remote::StyleChoice Remote::styleChoiceFromKey(const QStringView key)
{
    if (key == u"fusion")
        return StyleChoice::Fusion;
    return StyleChoice::System;
}

QString Remote::styleKey(const StyleChoice choice)
{
    switch (choice)
    {
    case StyleChoice::System: return u"system"_s;
    case StyleChoice::Fusion: return u"fusion"_s;
    }
    return u"system"_s;
}

Remote::StyleChoice Remote::styleChoice()
{
    return controller()->requestedStyle;
}

QColor Remote::torrentStateColor(const QString &state)
{
    static const QHash<QString, QString> keys {
        {u"downloading"_s, u"Downloading"_s}, {u"stalledDL"_s, u"StalledDownloading"_s},
        {u"metaDL"_s, u"DownloadingMetadata"_s}, {u"forcedMetaDL"_s, u"ForcedDownloadingMetadata"_s},
        {u"forcedDL"_s, u"ForcedDownloading"_s}, {u"uploading"_s, u"Uploading"_s},
        {u"stalledUP"_s, u"StalledUploading"_s}, {u"forcedUP"_s, u"ForcedUploading"_s},
        {u"queuedDL"_s, u"QueuedDownloading"_s}, {u"queuedUP"_s, u"QueuedUploading"_s},
        {u"checkingDL"_s, u"CheckingDownloading"_s}, {u"checkingUP"_s, u"CheckingUploading"_s},
        {u"checkingResumeData"_s, u"CheckingResumeData"_s}, {u"stoppedDL"_s, u"StoppedDownloading"_s},
        {u"stoppedUP"_s, u"StoppedUploading"_s}, {u"moving"_s, u"Moving"_s},
        {u"missingFiles"_s, u"MissingFiles"_s}, {u"error"_s, u"Error"_s}
    };
    return themedColor(u"TransferList."_s + keys.value(state));
}

void Remote::initializeAppearance(const QSettings *settings)
{
    const auto style = settings ? styleChoiceFromKey(settings->value(u"GUI/Style"_s, u"fusion"_s).toString())
                                : StyleChoice::Fusion;
    const auto scheme = settings ? colorSchemeFromKey(settings->value(u"GUI/ColorScheme"_s, u"dark"_s).toString())
                                 : ColorScheme::Dark;
    setStyleChoice(style);
    setColorScheme(scheme);
    UIThemeManager::instance()->initialize(settings);
}

void Remote::setColorScheme(const ColorScheme scheme, QSettings *settings)
{
    if (settings)
        settings->setValue(u"GUI/ColorScheme"_s, colorSchemeKey(scheme));
    controller()->apply(scheme);
}

void Remote::setStyleChoice(const StyleChoice choice, QSettings *settings)
{
    if (settings)
        settings->setValue(u"GUI/Style"_s, styleKey(choice));
    controller()->applyStyle(choice);
}
