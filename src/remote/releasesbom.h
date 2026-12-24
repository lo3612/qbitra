// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace Remote
{
    struct ReleaseComponent
    {
        QString id;
        QString rawName;
        QString name;
        QString groupKey;
        QString group;
        QString description;
        QString licenseConcluded;
        QString licenseDeclared;
        QString version;
        QString copyright;
        QString downloadLocation;
        QString sourceInfo;
        QStringList documents;
        bool mapped = false;
    };

    struct ReleaseLicense
    {
        QString id;
        bool mapped = false;
        QString explanation;
        QString documentPath;
        bool hasExtractedText = false;
        QString extractedText;
    };

    class ReleaseSbom final
    {
    public:
        explicit ReleaseSbom(const QByteArray &json);
        static ReleaseSbom embedded();
        QJsonArray packages() const;
        QJsonObject document() const;
        QString releaseLicenseSummary() const;

        QList<ReleaseComponent> components() const;
        ReleaseComponent component(const QString &id) const;
        bool containsComponent(const QString &id) const;
        QList<ReleaseLicense> licenses() const;
        ReleaseLicense license(const QString &id) const;
        bool containsLicense(const QString &id) const;

    private:
        void buildPresentation();
        QJsonObject m_document;
        QList<ReleaseComponent> m_components;
        QHash<QString, ReleaseComponent> m_componentById;
        QList<ReleaseLicense> m_licenses;
        QHash<QString, ReleaseLicense> m_licenseById;
    };
}
