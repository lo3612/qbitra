// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>

#include <QLocale>
#include <QStringList>
#include <QStringView>

class QCoreApplication;
class QObject;
class QTranslator;

namespace Remote
{
    // Number/date formatting follows the OS locale unless the user selects the
    // current UI language as the formatting locale. Widgets are kept in sync so
    // input controls use the same locale as the formatted text.
    QLocale numberDateLocale();
    void setNumberDateFormatMode(QStringView mode);
    void setNumberDateInterfaceLanguage(QStringView languageKey);

    // Own this object for the application lifetime, after QCoreApplication is created.
    // Install before constructing windows; a saved language change applies on restart.
    class Localization final
    {
        Q_DISABLE_COPY_MOVE(Localization)

    public:
        enum class Language
        {
            System,
            English,
            SimplifiedChinese
        };

        explicit Localization(QCoreApplication &application);
        ~Localization();

        // Failure preserves the installed language and number/date format mode.
        bool install(Language requested, const QLocale &systemLocale = QLocale::system());
        bool installSavedLanguage(QStringView key, const QLocale &systemLocale = QLocale::system());
        // Use the key accessor to identify installed packs outside the legacy enum.
        Language effectiveLanguage() const;
        QString effectiveLanguageKey() const;
        // Key of the catalog installed in this process. Unlike the saved setting,
        // this never reports a language selection that still requires a restart.
        static QString currentLanguageKey();

        static QStringList installedLanguageKeys();
        static QString savedLanguageKey(QStringView key);
        static Language languageFromKey(QStringView key);
        static QString languageKey(Language language);
        static Language resolveLanguage(Language requested, const QLocale &systemLocale);

    private:
        bool installLanguageKey(const QString &key);

        QCoreApplication &m_application;
        std::unique_ptr<QObject> m_localeFilter;
        std::unique_ptr<QTranslator> m_qtTranslator;
        std::unique_ptr<QTranslator> m_clientTranslator;
        QString m_effectiveLanguageKey = QStringLiteral("en");
    };
}
