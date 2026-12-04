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
class QTranslator;

namespace Remote
{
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

        // Failure preserves the installed language. Number/date formatting is unaffected.
        bool install(Language requested, const QLocale &systemLocale = QLocale::system());
        bool installSavedLanguage(QStringView key, const QLocale &systemLocale = QLocale::system());
        // Use the key accessor to identify installed packs outside the legacy enum.
        Language effectiveLanguage() const;
        QString effectiveLanguageKey() const;

        static QStringList installedLanguageKeys();
        static QString savedLanguageKey(QStringView key);
        static Language languageFromKey(QStringView key);
        static QString languageKey(Language language);
        static Language resolveLanguage(Language requested, const QLocale &systemLocale);

    private:
        bool installLanguageKey(const QString &key);

        QCoreApplication &m_application;
        std::unique_ptr<QTranslator> m_qtTranslator;
        std::unique_ptr<QTranslator> m_clientTranslator;
        QString m_effectiveLanguageKey = QStringLiteral("en");
    };
}
