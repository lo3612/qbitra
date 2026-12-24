// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#pragma once

#include <memory>

#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QString>

namespace Remote
{
    struct DefaultThemeIcon
    {
        QByteArray bytes;
        QByteArray format;
        bool operator==(const DefaultThemeIcon &) const = default;
    };

    struct DefaultThemeSnapshot
    {
        QByteArray fingerprint;
        bool operator==(const DefaultThemeSnapshot &) const = default;
    };

    struct DefaultThemeDraft
    {
        QHash<QString, QColor> lightColors;
        QHash<QString, QColor> darkColors;
        QHash<QString, DefaultThemeIcon> lightIcons;
        QHash<QString, DefaultThemeIcon> darkIcons;
        DefaultThemeSnapshot baselineSnapshot;

        // The snapshot is concurrency metadata, not editable theme content.
        bool operator==(const DefaultThemeDraft &other) const;
    };

    class DefaultThemeTransaction final
    {
    public:
        ~DefaultThemeTransaction();
        DefaultThemeTransaction(const DefaultThemeTransaction &) = delete;
        DefaultThemeTransaction &operator=(const DefaultThemeTransaction &) = delete;
        bool commit(QString *error = nullptr);
        const DefaultThemeDraft &draft() const;
    private:
        friend class DefaultThemeStore;
        class Impl;
        explicit DefaultThemeTransaction(std::unique_ptr<Impl> impl);
        std::unique_ptr<Impl> m_impl;
    };

    class DefaultThemeStore final
    {
    public:
        explicit DefaultThemeStore(QString directory);
        bool load(DefaultThemeDraft *draft, QString *error = nullptr) const;
        std::unique_ptr<DefaultThemeTransaction> prepare(const DefaultThemeDraft &draft,
            const DefaultThemeSnapshot &baseline, QString *error = nullptr) const;
        bool recover(QString *error = nullptr) const;
        static bool readIcon(const QString &path, DefaultThemeIcon *icon, QString *error = nullptr);
        static bool validateIcon(const DefaultThemeIcon &icon, QString *error = nullptr);

        // One-shot, in-process test seam. Never configured through the environment.
        enum class Fault { None, StageWrite, JournalWrite, BackupRename, InstallRename, CommitMarker, Rollback, Cleanup };
        static void failNextForTesting(Fault fault);
    private:
        QString m_directory;
    };
}
