// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "uitememanager.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <utility>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMessageBox>
#include <QPalette>
#include <QResource>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUuid>
#include <QDebug>

#include "gui/uithemecommon.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    constexpr qint64 themeDataMaxSize = 1024 * 1024;
    constexpr int themeIconRole = Qt::UserRole + 0x514;
    constexpr auto themeIconProperty = "qbitraThemeIcon";
    constexpr auto themePixmapProperty = "qbitraThemePixmap";
    constexpr auto themePixmapSizeProperty = "qbitraThemePixmapSize";
    constexpr auto themePixmapDprProperty = "qbitraThemePixmapDpr";

    QHash<QString, QColor> colorsFromJson(const QJsonObject &object)
    {
        QHash<QString, QColor> result;
        for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        {
            const QColor color {it.value().toString()};
            if (color.isValid())
                result.insert(it.key(), color);
            else
                qWarning() << "Ignoring invalid color for UI theme ID" << it.key();
        }
        return result;
    }

    QJsonObject readJsonObject(const QString &filePath, QString *error = nullptr)
    {
        QFile file(filePath);
        if (!file.open(QIODevice::ReadOnly))
        {
            if (error)
                *error = file.errorString();
            return {};
        }
        const QByteArray content = file.read(themeDataMaxSize + 1);
        if (file.error() != QFileDevice::NoError)
        {
            if (error)
                *error = file.errorString();
            return {};
        }
        if (content.size() > themeDataMaxSize)
        {
            if (error)
                *error = QObject::tr("Theme configuration is larger than 1 MiB.");
            return {};
        }

        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(content, &parseError);
        if (parseError.error != QJsonParseError::NoError)
        {
            if (error)
                *error = parseError.errorString();
            return {};
        }
        if (!document.isObject())
        {
            if (error)
                *error = QObject::tr("Theme configuration must contain a JSON object.");
            return {};
        }
        return document.object();
    }

    QString findIconFile(const QString &root, const QString &id, const bool dark)
    {
        const QStringList directories {root + (dark ? u"/icons/dark"_s : u"/icons/light"_s), root + u"/icons"_s};
        for (const QString &directory : directories)
        {
            for (const QString &extension : {u".svg"_s, u".png"_s})
            {
                const QString path = directory + u'/' + id + extension;
                if (QFile::exists(path))
                    return path;
            }
        }
        return {};
    }

    QString normalizedThemeRoot(const QString &path, QString *error)
    {
        QFileInfo info(path);
        if (!info.exists())
        {
            if (error)
                *error = QObject::tr("The selected UI theme path does not exist.");
            return {};
        }
        if (info.isDir())
            return info.absoluteFilePath();
        if (info.fileName().compare(u"config.json"_s, Qt::CaseInsensitive) == 0)
            return info.absolutePath();
        if (info.suffix().compare(u"qbtheme"_s, Qt::CaseInsensitive) == 0)
            return info.absoluteFilePath();
        if (error)
            *error = QObject::tr("Select a .qbtheme file, a theme folder, or its config.json file.");
        return {};
    }

    void refreshWidgetTree(QTreeWidgetItem *item)
    {
        if (!item)
            return;
        const QString name = item->data(0, themeIconRole).toString();
        if (!name.isEmpty())
            item->setIcon(0, Remote::themedIcon(name));
        for (int row = 0; row < item->childCount(); ++row)
            refreshWidgetTree(item->child(row));
    }
}

class Remote::UIThemeManager::ThemeSource final
{
public:
    ~ThemeSource()
    {
        if (!m_resourceMount.isEmpty())
            QResource::unregisterResource(m_resourceFile, m_resourceMount);
    }

    bool load(const QString &path, QString *error)
    {
        if (error)
            error->clear();
        const QString normalized = normalizedThemeRoot(path.trimmed(), error);
        if (normalized.isEmpty())
            return false;
        const QFileInfo info(normalized);
        if (info.isDir())
        {
            m_root = normalized;
        }
        else
        {
            // Independent resource paths allow validation and loading while a previous theme is active.
            const QString mount = u"/uitheme/"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
            m_resourceFile = info.absoluteFilePath();
            if (!QResource::registerResource(m_resourceFile, mount))
            {
                if (error)
                    *error = QObject::tr("The .qbtheme file is not a readable Qt resource bundle.");
                return false;
            }
            m_resourceMount = mount;
            m_root = u':' + mount;
        }

        const QString configPath = m_root + u'/' + CONFIG_FILE_NAME;
        const bool hasConfig = QFile::exists(configPath);
        if (hasConfig)
        {
            QString parseError;
            const QJsonObject config = readJsonObject(configPath, &parseError);
            if (!parseError.isEmpty())
            {
                if (error)
                    *error = QObject::tr("Could not read theme configuration: %1").arg(parseError);
                return false;
            }
            m_colors = colorsFromJson(config.value(KEY_COLORS).toObject());
            m_lightColors = colorsFromJson(config.value(KEY_COLORS_LIGHT).toObject());
            m_darkColors = colorsFromJson(config.value(KEY_COLORS_DARK).toObject());
        }

        if (!loadStyleSheet(STYLESHEET_FILE_NAME, m_commonStyleSheet, error)
            || !loadStyleSheet(u"stylesheet.light.qss"_s, m_lightStyleSheet, error)
            || !loadStyleSheet(u"stylesheet.dark.qss"_s, m_darkStyleSheet, error))
            return false;
        if (!hasConfig && !m_commonStyleSheet && !m_lightStyleSheet && !m_darkStyleSheet
            && QDir(m_root + u"/icons"_s).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot).isEmpty())
        {
            if (error)
                *error = QObject::tr("The selected theme contains no configuration, stylesheet, or icons.");
            return false;
        }
        return true;
    }

    QColor color(const QString &id, const ThemeColorMode mode) const
    {
        const auto &modeColors = (mode == ThemeColorMode::Dark) ? m_darkColors : m_lightColors;
        if (const QColor color = modeColors.value(id); color.isValid())
            return color;
        return m_colors.value(id);
    }

    QString iconPath(const QString &id, const ThemeColorMode mode) const
    {
        return findIconFile(m_root, id, mode == ThemeColorMode::Dark);
    }

    QByteArray styleSheet(const ThemeColorMode mode) const
    {
        const auto &override = (mode == ThemeColorMode::Dark) ? m_darkStyleSheet : m_lightStyleSheet;
        if (!override)
            return m_commonStyleSheet.value_or(QByteArray());
        if (!m_commonStyleSheet)
            return *override;
        return *m_commonStyleSheet + '\n' + *override;
    }

private:
    bool loadStyleSheet(const QString &name, std::optional<QByteArray> &content, QString *error)
    {
        const QString path = m_root + u'/' + name;
        if (!QFile::exists(path))
            return true;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
        {
            if (error)
                *error = QObject::tr("Could not read theme stylesheet %1: %2").arg(name, file.errorString());
            return false;
        }
        QByteArray data = file.read(themeDataMaxSize + 1);
        if (file.error() != QFileDevice::NoError)
        {
            if (error)
                *error = QObject::tr("Could not read theme stylesheet %1: %2").arg(name, file.errorString());
            return false;
        }
        if (data.size() > themeDataMaxSize)
        {
            if (error)
                *error = QObject::tr("Theme stylesheet %1 is larger than 1 MiB.").arg(name);
            return false;
        }
        data.replace(QByteArrayLiteral(":/uitheme/"), (QDir::fromNativeSeparators(m_root) + u'/').toUtf8());
        content = std::move(data);
        return true;
    }

    QString m_root;
    QString m_resourceFile;
    QString m_resourceMount;
    std::optional<QByteArray> m_commonStyleSheet;
    std::optional<QByteArray> m_lightStyleSheet;
    std::optional<QByteArray> m_darkStyleSheet;
    QHash<QString, QColor> m_colors;
    QHash<QString, QColor> m_lightColors;
    QHash<QString, QColor> m_darkColors;
};

Remote::UIThemeManager::UIThemeManager(QObject *parent)
    : QObject(parent)
{
    loadDefaultTheme();
}

Remote::UIThemeManager::~UIThemeManager() = default;

Remote::UIThemeManager *Remote::UIThemeManager::instance()
{
    static UIThemeManager *manager = nullptr;
    if (!manager)
        manager = new UIThemeManager(qApp);
    return manager;
}

void Remote::UIThemeManager::initialize(const QSettings *settings)
{
    loadDefaultTheme();
    m_useCustomTheme = settings && settings->value(u"GUI/UseCustomUITheme"_s, false).toBool();
    m_customThemePath = settings ? settings->value(u"GUI/CustomUIThemePath"_s).toString() : QString();
    m_useSystemIcons = settings && settings->value(u"GUI/UseSystemIcons"_s, false).toBool();
    m_customTheme.reset();
    if (m_useCustomTheme && !m_customThemePath.isEmpty())
    {
        auto source = std::make_unique<ThemeSource>();
        QString error;
        if (source->load(m_customThemePath, &error))
            m_customTheme = std::move(source);
        else
            qWarning() << "Could not load custom UI theme" << m_customThemePath << error;
    }
    emit themeChanged();
}

bool Remote::UIThemeManager::validateTheme(const QString &themePath, QString *error) const
{
    ThemeSource candidate;
    return candidate.load(themePath, error);
}

bool Remote::UIThemeManager::reloadCustomTheme(QString *error)
{
    if (!m_useCustomTheme || m_customThemePath.isEmpty())
    {
        if (error)
            *error = tr("No external UI theme is selected.");
        return false;
    }
    auto candidate = std::make_unique<ThemeSource>();
    if (!candidate->load(m_customThemePath, error))
        return false;
    m_customTheme = std::move(candidate);
    emit themeChanged();
    return true;
}

void Remote::UIThemeManager::setTheme(const bool useCustomTheme, const QString &themePath, const bool useSystemIcons)
{
    if (useCustomTheme && !themePath.trimmed().isEmpty()
        && ((m_customThemePath != themePath) || !m_customTheme))
    {
        auto source = std::make_unique<ThemeSource>();
        QString error;
        if (!source->load(themePath, &error))
        {
            qWarning() << "Could not load custom UI theme" << themePath << error;
            return;
        }
        m_customTheme = std::move(source);
    }
    else if (!useCustomTheme || themePath.trimmed().isEmpty())
        m_customTheme.reset();
    m_useCustomTheme = useCustomTheme;
    m_useSystemIcons = useSystemIcons;
    m_customThemePath = themePath;
    emit themeChanged();
}

void Remote::UIThemeManager::setColorMode(const ThemeColorMode mode)
{
    if (m_colorMode == mode)
        return;
    m_colorMode = mode;
    emit colorModeChanged();
}

bool Remote::UIThemeManager::useCustomTheme() const
{
    return m_useCustomTheme;
}

QString Remote::UIThemeManager::customThemePath() const
{
    return m_customThemePath;
}

QString Remote::UIThemeManager::defaultThemeDirectory() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + u"/themes/default"_s;
}

void Remote::UIThemeManager::loadDefaultTheme()
{
    m_defaultLightColors.clear();
    m_defaultDarkColors.clear();
    const QString configPath = defaultThemeDirectory() + u"/config.json"_s;
    if (!QFileInfo::exists(configPath))
        return;
    QString error;
    const QJsonObject config = readJsonObject(configPath, &error);
    if (!error.isEmpty())
    {
        qWarning() << "Could not read default UI theme configuration" << error;
        return;
    }
    const QHash<QString, QColor> light = colorsFromJson(config.value(KEY_COLORS_LIGHT).toObject());
    const QHash<QString, QColor> dark = colorsFromJson(config.value(KEY_COLORS_DARK).toObject());
    m_defaultLightColors = light;
    m_defaultDarkColors = dark;
}

QColor Remote::UIThemeManager::defaultThemeColor(const QString &id, const ThemeColorMode mode) const
{
    const auto &overrides = (mode == ThemeColorMode::Dark) ? m_defaultDarkColors : m_defaultLightColors;
    if (const QColor color = overrides.value(id); color.isValid())
        return color;
    static const auto colors = defaultUIThemeColors();
    const UIThemeColor defaults = colors.value(id);
    return (mode == ThemeColorMode::Dark) ? defaults.dark : defaults.light;
}

QColor Remote::UIThemeManager::color(const QString &id) const
{
    if (m_useCustomTheme && m_customTheme)
    {
        if (const QColor color = m_customTheme->color(id, m_colorMode); color.isValid())
            return color;
    }
    return defaultThemeColor(id, m_colorMode);
}

QString Remote::UIThemeManager::builtinThemeIconPath(const QString &id, const ThemeColorMode mode) const
{
    if (mode == ThemeColorMode::Dark)
    {
        const QString darkPath = u":/icons/dark/%1.svg"_s.arg(id);
        if (QFile::exists(darkPath))
            return darkPath;
    }
    const QString svgPath = u":/icons/%1.svg"_s.arg(id);
    if (QFile::exists(svgPath))
        return svgPath;
    const QString pngPath = u":/icons/%1.png"_s.arg(id);
    if (QFile::exists(pngPath))
        return pngPath;
    return {};
}

QString Remote::UIThemeManager::defaultThemeIconPath(const QString &id, const ThemeColorMode mode) const
{
    const QString root = defaultThemeDirectory();
    const QString directory = root + ((mode == ThemeColorMode::Dark) ? u"/icons/dark"_s : u"/icons/light"_s);
    QString iconPath;
    for (const QString &extension : {u".svg"_s, u".png"_s})
    {
        const QString path = directory + u'/' + id + extension;
        if (QFile::exists(path))
        {
            iconPath = path;
            break;
        }
    }
    return iconPath.isEmpty() ? builtinThemeIconPath(id, mode) : iconPath;
}

QIcon Remote::UIThemeManager::icon(const QString &id) const
{
#if (defined(Q_OS_UNIX) && !defined(Q_OS_MACOS))
    if (m_useSystemIcons)
    {
        const QIcon systemIcon = QIcon::fromTheme(id);
        if (!systemIcon.isNull() && !systemIcon.availableSizes().isEmpty())
            return systemIcon;
    }
#endif

    const ThemeColorMode mode = m_colorMode;
    if (m_useCustomTheme && m_customTheme)
    {
        const QString path = m_customTheme->iconPath(id, mode);
        if (!path.isEmpty())
            return QIcon(path);
    }
    return QIcon(defaultThemeIconPath(id, mode));
}

void Remote::UIThemeManager::applyStyleSheet()
{
    const QByteArray styleSheet = (m_useCustomTheme && m_customTheme) ? m_customTheme->styleSheet(m_colorMode) : QByteArray();
    const QString text = QString::fromUtf8(styleSheet);
    if (qApp->styleSheet() != text)
        qApp->setStyleSheet(text);
}

void Remote::UIThemeManager::applyPalette()
{
    QPalette palette = qApp->palette();
    const auto applyColors = [&palette](const auto &colorForId)
    {
        for (const auto &[name, role] : UI_THEME_PALETTE_ROLES)
        {
            const QString id = u"Palette."_s + name;
            const auto baseGroup = (role == QPalette::ToolTipBase || role == QPalette::ToolTipText)
                ? QPalette::All : QPalette::Active;
            if (const QColor color = colorForId(id); color.isValid())
                palette.setColor(baseGroup, role, color);
            if (const QColor color = colorForId(id + u"Inactive"); color.isValid())
                palette.setColor(QPalette::Inactive, role, color);
            if (const QColor color = colorForId(id + u"Disabled"); color.isValid())
                palette.setColor(QPalette::Disabled, role, color);
        }
    };

    const auto &defaults = (m_colorMode == ThemeColorMode::Dark) ? m_defaultDarkColors : m_defaultLightColors;
    if (!defaults.isEmpty())
        applyColors([&defaults](const QString &id) { return defaults.value(id); });
    if (m_useCustomTheme && m_customTheme)
        applyColors([this](const QString &id) { return m_customTheme->color(id, m_colorMode); });
    if (qApp->palette() != palette)
        qApp->setPalette(palette);
}

bool Remote::UIThemeManager::storeDefaultTheme(const QHash<QString, QColor> &lightColors,
    const QHash<QString, QColor> &darkColors, const QHash<QString, QString> &lightIcons,
    const QHash<QString, QString> &darkIcons, QString *error)
{
    const QString root = defaultThemeDirectory();
    if (!QDir().mkpath(root))
    {
        if (error)
            *error = tr("Could not create the default theme folder.");
        return false;
    }

    QJsonObject config;
    const QString configPath = root + u"/config.json"_s;
    if (QFileInfo::exists(configPath))
    {
        QString readError;
        config = readJsonObject(configPath, &readError);
        if (!readError.isEmpty())
        {
            if (error)
                *error = readError;
            return false;
        }
    }
    config.insert(u"version"_s, 2);
    const auto toObject = [](const QHash<QString, QColor> &values)
    {
        QJsonObject result;
        for (auto it = values.cbegin(); it != values.cend(); ++it)
        {
            if (it.value().isValid())
                result.insert(it.key(), it.value().name(QColor::HexArgb));
        }
        return result;
    };
    const QJsonObject light = toObject(lightColors);
    const QJsonObject dark = toObject(darkColors);
    if (light.isEmpty())
        config.remove(KEY_COLORS_LIGHT);
    else
        config.insert(KEY_COLORS_LIGHT, light);
    if (dark.isEmpty())
        config.remove(KEY_COLORS_DARK);
    else
        config.insert(KEY_COLORS_DARK, dark);

    const QByteArray configData = QJsonDocument(config).toJson();
    QSaveFile configFile(configPath);
    if (!configFile.open(QIODevice::WriteOnly)
        || (configFile.write(configData) != configData.size())
        || !configFile.commit())
    {
        if (error)
            *error = configFile.errorString();
        return false;
    }

    const auto writeIcons = [this, &root, error](const QHash<QString, QString> &icons, const ThemeColorMode mode)
    {
        const QString directory = root + ((mode == ThemeColorMode::Light) ? u"/icons/light"_s : u"/icons/dark"_s);
        if (!QDir().mkpath(directory))
        {
            if (error)
                *error = tr("Could not create the theme icon folder.");
            return false;
        }
        for (const QString &id : defaultUIThemeIcons())
        {
            const QString iconName = id;
            const auto it = icons.constFind(iconName);
            if (it == icons.cend())
            {
                for (const QString &suffix : {u"svg"_s, u"png"_s})
                {
                    const QString stalePath = directory + u'/' + iconName + u'.' + suffix;
                    if (QFileInfo::exists(stalePath) && !QFile::remove(stalePath))
                    {
                        if (error)
                            *error = tr("Could not remove customized icon: %1").arg(stalePath);
                        return false;
                    }
                }
                continue;
            }

            QFile source(it.value());
            if (!source.open(QIODevice::ReadOnly))
            {
                if (error)
                    *error = tr("Could not read icon file: %1").arg(it.value());
                return false;
            }
            const QByteArray content = source.readAll();
            const QString suffix = QFileInfo(it.value()).suffix().toLower();
            if ((suffix != u"svg") && (suffix != u"png"))
            {
                if (error)
                    *error = tr("UI theme icons must be SVG or PNG files.");
                return false;
            }
            for (const QString &oldSuffix : {u"svg"_s, u"png"_s})
            {
                const QString oldPath = directory + u'/' + it.key() + u'.' + oldSuffix;
                if ((oldSuffix != suffix) && QFileInfo::exists(oldPath) && !QFile::remove(oldPath))
                {
                    if (error)
                        *error = tr("Could not replace icon file: %1").arg(oldPath);
                    return false;
                }
            }
            const QString targetPath = directory + u'/' + iconName + u'.' + suffix;
            QSaveFile target(targetPath);
            if (!target.open(QIODevice::WriteOnly) || (target.write(content) != content.size()) || !target.commit())
            {
                if (error)
                    *error = target.errorString();
                return false;
            }
        }
        return true;
    };
    if (!writeIcons(lightIcons, ThemeColorMode::Light) || !writeIcons(darkIcons, ThemeColorMode::Dark))
        return false;

    loadDefaultTheme();
    emit themeChanged();
    return true;
}

void Remote::UIThemeManager::apply()
{
    applyStyleSheet();
    applyPalette();
    const auto refreshWidgets = []
    {
        for (QWidget *widget : qApp->allWidgets())
        {
            const QString iconName = widget->property(themeIconProperty).toString();
            if (!iconName.isEmpty())
            {
                if (auto *button = qobject_cast<QAbstractButton *>(widget))
                    button->setIcon(Remote::UIThemeManager::instance()->icon(iconName));
            }
            const QString pixmapName = widget->property(themePixmapProperty).toString();
            const QSize pixmapSize = widget->property(themePixmapSizeProperty).toSize();
            const qreal devicePixelRatio = widget->property(themePixmapDprProperty).toReal();
            if (!pixmapName.isEmpty() && pixmapSize.isValid())
            {
                if (auto *label = qobject_cast<QLabel *>(widget))
                    label->setPixmap(Remote::UIThemeManager::instance()->icon(pixmapName).pixmap(pixmapSize, devicePixelRatio));
            }
            if (auto *list = qobject_cast<QListWidget *>(widget))
            {
                for (int row = 0; row < list->count(); ++row)
                {
                    QListWidgetItem *item = list->item(row);
                    const QString name = item->data(themeIconRole).toString();
                    if (!name.isEmpty())
                        item->setIcon(Remote::UIThemeManager::instance()->icon(name));
                }
            }
            if (auto *tree = qobject_cast<QTreeWidget *>(widget))
            {
                for (int row = 0; row < tree->topLevelItemCount(); ++row)
                    refreshWidgetTree(tree->topLevelItem(row));
            }
        }
        QSet<QAction *> actions;
        const auto collectActions = [&actions](const QObject *root)
        {
            const auto ownedActions = root->findChildren<QAction *>();
            for (QAction *action : ownedActions)
                actions.insert(action);
        };
        collectActions(qApp);
        for (QWidget *window : qApp->topLevelWidgets())
            collectActions(window);
        for (QAction *action : std::as_const(actions))
        {
            const QString name = action->property(themeIconProperty).toString();
            if (!name.isEmpty())
                action->setIcon(Remote::UIThemeManager::instance()->icon(name));
        }
    };
    refreshWidgets();
}

QIcon Remote::themedIcon(const QString &name)
{
    return UIThemeManager::instance()->icon(name);
}

QColor Remote::themedColor(const QString &id)
{
    return UIThemeManager::instance()->color(id);
}

void Remote::setThemedIcon(QWidget *widget, const QString &name)
{
    if (!widget)
        return;
    widget->setProperty(themeIconProperty, name);
    if (auto *button = qobject_cast<QAbstractButton *>(widget))
        button->setIcon(themedIcon(name));
}

void Remote::setThemedIcon(QAction *action, const QString &name)
{
    if (!action)
        return;
    action->setProperty(themeIconProperty, name);
    action->setIcon(themedIcon(name));
}

void Remote::setThemedIcon(QListWidgetItem *item, const QString &name)
{
    if (!item)
        return;
    item->setData(themeIconRole, name);
    item->setIcon(themedIcon(name));
}

void Remote::setThemedIcon(QTreeWidgetItem *item, const QString &name, const int column)
{
    if (!item)
        return;
    item->setData(column, themeIconRole, name);
    item->setIcon(column, themedIcon(name));
}

void Remote::setThemedPixmap(QLabel *label, const QString &name, const QSize &size, const qreal devicePixelRatio)
{
    if (!label)
        return;
    label->setProperty(themePixmapProperty, name);
    label->setProperty(themePixmapSizeProperty, size);
    label->setProperty(themePixmapDprProperty, devicePixelRatio);
    label->setPixmap(themedIcon(name).pixmap(size, devicePixelRatio));
}
