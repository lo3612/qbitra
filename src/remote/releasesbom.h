// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QJsonArray>
#include <QJsonObject>

namespace Remote
{
    class ReleaseSbom final
    {
    public:
        explicit ReleaseSbom(const QByteArray &json);
        static ReleaseSbom embedded();
        QJsonArray packages() const;
        QJsonObject document() const;
        QString releaseLicenseSummary() const;

    private:
        QJsonObject m_document;
    };
}
