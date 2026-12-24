// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "localization.h"

#include <algorithm>
#include <optional>
#include <utility>

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QTranslator>
#include <QWidget>

using namespace Qt::Literals::StringLiterals;

namespace
{
    struct PackLocale
    {
        QString key;
        QLocale locale;
        bool hasScript;
        bool hasTerritory;
    };

    QString numberDateMode = u"system"_s;
    QString numberDateInterfaceLanguage = u"en"_s;
    // The catalog actually installed by the last successful install, which is
    // independent of a saved language choice waiting for the next restart.
    QString installedLanguageKey = u"en"_s;

    QLocale localeForInterfaceLanguage(const QString &key)
    {
        if (key == u"zh_CN")
            return QLocale(QLocale::Chinese, QLocale::China);
        if (key == u"en")
            return QLocale(QLocale::English, QLocale::UnitedStates);
        const QLocale locale(QString(key).replace(u'-', u'_'));
        return (locale.language() == QLocale::C) ? QLocale(QLocale::English, QLocale::UnitedStates) : locale;
    }

    std::optional<PackLocale> parsePackLocale(const QStringView key)
    {
        static const QRegularExpression pattern(uR"(\A[A-Za-z]{2,3}(?:[-_]([A-Za-z]{4}))?(?:[-_]([A-Za-z]{2}|[0-9]{3}))?\z)"_s);
        const auto match = pattern.matchView(key);
        if (!match.hasMatch())
            return std::nullopt;

        const QString code = key.toString();
        const QLocale locale(QString(code).replace(u'-', u'_'));
        const QStringView script = match.capturedView(1);
        const QStringView territory = match.capturedView(2);
        if ((locale.language() == QLocale::C)
            || (!script.isEmpty() && (script.compare(QLocale::scriptToCode(locale.script()), Qt::CaseInsensitive) != 0))
            || (!territory.isEmpty() && (territory.compare(QLocale::territoryToCode(locale.territory()), Qt::CaseInsensitive) != 0)))
        {
            return std::nullopt;
        }
        return PackLocale {code, locale, !script.isEmpty(), !territory.isEmpty()};
    }

    QString builtInKey(const QStringView key)
    {
        const QString normalized = key.toString().replace(u'-', u'_');
        if (normalized.compare(u"en", Qt::CaseInsensitive) == 0)
            return u"en"_s;
        if (normalized.compare(u"zh_CN", Qt::CaseInsensitive) == 0)
            return u"zh_CN"_s;
        return {};
    }

    QDir translationDirectory()
    {
        return QDir(QCoreApplication::applicationDirPath() + u"/translations"_s);
    }

    bool loadPackCatalog(QTranslator &translator, const QString &catalog)
    {
        const QDir directory = translationDirectory();
        const QFileInfo file(directory, catalog + u".qm"_s);
        // The delimiter cannot occur in the catalog name, so Qt loads only this locale.
        return file.isFile() && translator.load(catalog, directory.absolutePath(), u"/"_s, u".qm"_s)
            && !translator.isEmpty();
    }

    QList<PackLocale> packLocales()
    {
        const QString prefix = u"qbitra_"_s;
        const QString suffix = u".qm"_s;
        const QStringList files = translationDirectory().entryList({prefix + u'*' + suffix}, QDir::Files | QDir::Readable, QDir::Name);
        QList<PackLocale> packs;
        for (const QString &file : files)
        {
            const QStringView name(file);
            if (!name.startsWith(prefix) || !name.endsWith(suffix))
                continue;

            const QStringView key = name.sliced(prefix.size(), name.size() - prefix.size() - suffix.size());
            if (!builtInKey(key).isEmpty())
                continue;
            if (auto pack = parsePackLocale(key))
                packs.append(std::move(*pack));
        }
        return packs;
    }

    int matchScore(const PackLocale &pack, const QLocale &locale)
    {
        if ((pack.locale.language() != locale.language()) || (pack.locale.script() != locale.script()))
            return 0;
        if (pack.hasTerritory)
            return (pack.locale.territory() == locale.territory()) ? 4 : 1;
        return pack.hasScript ? 3 : 2;
    }

    // Widgets resolve their locale once, when they are created. Existing widgets
    // are updated here; the filter applies the same locale to later widgets.
    void refreshWidgetNumberDateLocales()
    {
        auto *application = qobject_cast<QApplication *>(QCoreApplication::instance());
        if (!application)
            return;
        const QLocale locale = Remote::numberDateLocale();
        const QWidgetList widgets = application->allWidgets();
        for (QWidget *widget : widgets)
        {
            // Reformatting is not a user edit; keep locale-dependent value
            // signals from marking controls as modified.
            const QSignalBlocker blocker(widget);
            widget->setLocale(locale);
        }
    }

    class NumberDateLocaleFilter final : public QObject
    {
    public:
        using QObject::QObject;

    protected:
        bool eventFilter(QObject *watched, QEvent *event) override
        {
            if (event->type() != QEvent::Polish)
                return false;
            // Input controls such as QSpinBox and QDateTimeEdit format their
            // values with the widget locale, which defaults to the system locale.
            if (auto *widget = qobject_cast<QWidget *>(watched); widget && !widget->testAttribute(Qt::WA_SetLocale))
                widget->setLocale(Remote::numberDateLocale());
            return false;
        }
    };
}

QLocale Remote::numberDateLocale()
{
    return (numberDateMode == u"interface") ? localeForInterfaceLanguage(numberDateInterfaceLanguage) : QLocale::system();
}

void Remote::setNumberDateFormatMode(const QStringView mode)
{
    numberDateMode = (mode == u"interface") ? u"interface"_s : u"system"_s;
    refreshWidgetNumberDateLocales();
}

void Remote::setNumberDateInterfaceLanguage(const QStringView languageKey)
{
    const QString normalized = Localization::savedLanguageKey(languageKey);
    numberDateInterfaceLanguage = normalized.isEmpty() || (normalized == u"system")
        ? u"en"_s : normalized;
    refreshWidgetNumberDateLocales();
}

static void initializeTranslationResources()
{
    Q_INIT_RESOURCE(qbitra_translations);
}

Remote::Localization::Localization(QCoreApplication &application)
    : m_application {application}
{
    initializeTranslationResources();
    m_localeFilter = std::make_unique<NumberDateLocaleFilter>();
    m_application.installEventFilter(m_localeFilter.get());
    refreshWidgetNumberDateLocales();
}

Remote::Localization::~Localization()
{
    if (m_localeFilter)
        m_application.removeEventFilter(m_localeFilter.get());
    if (m_clientTranslator)
        m_application.removeTranslator(m_clientTranslator.get());
    if (m_qtTranslator)
        m_application.removeTranslator(m_qtTranslator.get());
}

bool Remote::Localization::install(const Language requested, const QLocale &systemLocale)
{
    return installSavedLanguage(languageKey(requested), systemLocale);
}

bool Remote::Localization::installSavedLanguage(const QStringView key, const QLocale &systemLocale)
{
    const QString requested = savedLanguageKey(key);
    if (requested != u"system")
        return installLanguageKey(requested);

    const QStringList uiLanguages = systemLocale.uiLanguages();
    const QLocale preferred = uiLanguages.isEmpty() ? systemLocale : QLocale(uiLanguages.front());
    const Language builtIn = resolveLanguage(Language::System, preferred);
    QList<std::pair<int, QString>> candidates;
    if (builtIn == Language::SimplifiedChinese)
        candidates.emplaceBack((preferred.territory() == QLocale::China) ? 4 : 1, u"zh_CN"_s);
    else if (preferred.language() == QLocale::English)
        candidates.emplaceBack(2, u"en"_s);

    for (const PackLocale &pack : packLocales())
    {
        const int score = matchScore(pack, preferred);
        if (score > 0)
            candidates.emplaceBack(score, pack.key);
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto &left, const auto &right)
    {
        return left.first > right.first;
    });
    for (const auto &candidate : candidates)
    {
        if (installLanguageKey(candidate.second))
            return true;
    }
    return installLanguageKey(languageKey(builtIn));
}

bool Remote::Localization::installLanguageKey(const QString &key)
{
    std::unique_ptr<QTranslator> qtTranslator;
    std::unique_ptr<QTranslator> clientTranslator;
    if (key == u"zh_CN")
    {
        qtTranslator = std::make_unique<QTranslator>();
        clientTranslator = std::make_unique<QTranslator>();
        if (!qtTranslator->load(u":/qbitra/translations/qtbase_zh_CN.qm"_s)
            || !clientTranslator->load(u":/qbitra/translations/qbitra_zh_CN.qm"_s))
        {
            return false;
        }
    }
    else if (key != u"en")
    {
        clientTranslator = std::make_unique<QTranslator>();
        if (!loadPackCatalog(*clientTranslator, u"qbitra_"_s + key))
            return false;
        qtTranslator = std::make_unique<QTranslator>();
        if (!loadPackCatalog(*qtTranslator, u"qtbase_"_s + key))
            qtTranslator.reset();
    }

    // Keep the previous translators installed until the replacement is ready.
    if (qtTranslator && !m_application.installTranslator(qtTranslator.get()))
        return false;
    if (clientTranslator && !m_application.installTranslator(clientTranslator.get()))
    {
        if (qtTranslator)
            m_application.removeTranslator(qtTranslator.get());
        return false;
    }

    if (m_clientTranslator)
        m_application.removeTranslator(m_clientTranslator.get());
    if (m_qtTranslator)
        m_application.removeTranslator(m_qtTranslator.get());
    m_qtTranslator = std::move(qtTranslator);
    m_clientTranslator = std::move(clientTranslator);
    m_effectiveLanguageKey = key;
    installedLanguageKey = key;
    return true;
}

Remote::Localization::Language Remote::Localization::effectiveLanguage() const
{
    return languageFromKey(m_effectiveLanguageKey);
}

QString Remote::Localization::effectiveLanguageKey() const
{
    return m_effectiveLanguageKey;
}

QString Remote::Localization::currentLanguageKey()
{
    return installedLanguageKey;
}

QStringList Remote::Localization::installedLanguageKeys()
{
    QStringList keys;
    for (const PackLocale &pack : packLocales())
    {
        QTranslator translator;
        if (loadPackCatalog(translator, u"qbitra_"_s + pack.key))
            keys.append(pack.key);
    }
    return keys;
}

QString Remote::Localization::savedLanguageKey(const QStringView key)
{
    if (const QString builtIn = builtInKey(key); !builtIn.isEmpty())
        return builtIn;
    if (const auto pack = parsePackLocale(key))
        return pack->key;
    return u"system"_s;
}

Remote::Localization::Language Remote::Localization::languageFromKey(const QStringView key)
{
    if (key == u"en")
        return Language::English;
    if (key == u"zh_CN")
        return Language::SimplifiedChinese;
    return Language::System;
}

QString Remote::Localization::languageKey(const Language language)
{
    switch (language)
    {
    case Language::English:
        return u"en"_s;
    case Language::SimplifiedChinese:
        return u"zh_CN"_s;
    case Language::System:
        return u"system"_s;
    }
    return u"system"_s;
}

Remote::Localization::Language Remote::Localization::resolveLanguage(const Language requested, const QLocale &systemLocale)
{
    if (requested != Language::System)
        return requested;
    if ((systemLocale.language() == QLocale::Chinese)
        && (systemLocale.script() == QLocale::SimplifiedHanScript))
    {
        return Language::SimplifiedChinese;
    }
    return Language::English;
}
