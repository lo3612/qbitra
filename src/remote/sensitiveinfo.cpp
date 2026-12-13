// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "sensitiveinfo.h"

#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>

using namespace Qt::Literals::StringLiterals;

namespace
{
    bool isCredentialKey(QString key)
    {
        key.remove(QRegularExpression(u"[^A-Za-z0-9]"_s));
        key = key.toLower();
        static const QSet<QString> keys {
            u"password"_s, u"passwd"_s, u"pwd"_s, u"pass"_s, u"apikey"_s, u"key"_s,
            u"token"_s, u"accesstoken"_s, u"refreshtoken"_s, u"auth"_s, u"authorization"_s,
            u"cookie"_s, u"setcookie"_s, u"secret"_s, u"session"_s, u"sessionid"_s, u"sid"_s
        };
        return keys.contains(key);
    }

    QString redactUrls(QString text)
    {
        static const QRegularExpression pattern(
            uR"RX(\bhttps?://[^\s<>"']+)RX"_s, QRegularExpression::CaseInsensitiveOption);
        struct Replacement
        {
            qsizetype position;
            qsizetype length;
            QString value;
        };
        QList<Replacement> replacements;
        auto match = pattern.globalMatch(text);
        while (match.hasNext())
        {
            const auto current = match.next();
            QString candidate = current.captured();
            QString suffix;
            while (!candidate.isEmpty() && QString(u".,;:"_s).contains(candidate.back()))
            {
                suffix.prepend(candidate.back());
                candidate.chop(1);
            }
            QString replacement = Remote::filteredEndpoint(QUrl(candidate));
            if (replacement.isEmpty())
                replacement = u"[redacted address]"_s;
            replacements.append({current.capturedStart(), current.capturedLength(), replacement + suffix});
        }
        for (auto it = replacements.crbegin(); it != replacements.crend(); ++it)
            text.replace(it->position, it->length, it->value);
        return text;
    }
}

QString Remote::filteredEndpoint(const QUrl &url)
{
    if (!url.isValid() || url.host().isEmpty()
        || ((url.scheme() != u"http") && (url.scheme() != u"https")))
    {
        return {};
    }
    QUrl clean = url.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveFragment);
    if (clean.hasQuery())
    {
        QUrlQuery safe;
        for (const auto &[key, value] : QUrlQuery(clean).queryItems(QUrl::FullyDecoded))
        {
            if (!isCredentialKey(key))
                safe.addQueryItem(key, value);
        }
        clean.setQuery(safe);
    }
    return clean.toDisplayString();
}

QString Remote::redactSensitiveInfo(const QString &text)
{
    QString result = redactUrls(text);
    static const QRegularExpression authorizationHeader(
        uR"RX(\b(proxy-authorization|authorization)\s*:\s*[^\r\n]*)RX"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression cookieHeader(
        uR"RX(\b(set-cookie|cookie)\s*:\s*[^\r\n]*)RX"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bearer(
        uR"RX(\b(Bearer|Basic)\s+[A-Za-z0-9._~+/=-]+)RX"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression credentialPair(
        uR"RX((["']?\b(?:password|passwd|pwd|pass|api[_-]?key|apikey|token|access[_-]?token|refresh[_-]?token|auth|authorization|cookie|set-cookie|secret|session(?:id)?|sid)\b["']?\s*[:=]\s*)("[^"]*"|'[^']*'|[^\s,;&}]+))RX"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression responseBody(
        uR"RX(\b(?:raw\s+)?response\s+body\s*[:=]\s*.*)RX"_s,
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    result.replace(authorizationHeader, u"\\1: [redacted]"_s);
    result.replace(cookieHeader, u"\\1: [redacted]"_s);
    result.replace(bearer, u"\\1 [redacted]"_s);
    result.replace(credentialPair, u"\\1[redacted]"_s);
    result.replace(responseBody, u"Response body: [redacted]"_s);
    if (result.contains(u"HTTP/") && result.contains(u"\r\n\r\n"))
    {
        const qsizetype body = result.indexOf(u"\r\n\r\n");
        result = result.left(body) + u"\nResponse body: [redacted]"_s;
    }
    return result;
}
