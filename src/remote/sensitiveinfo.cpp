// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "sensitiveinfo.h"

#include <algorithm>
#include <ranges>

#include <QList>
#include <QRegularExpression>
#include <QSet>
#include <QStringView>
#include <QUrl>
#include <QUrlQuery>

using namespace Qt::Literals::StringLiterals;

namespace
{
    QString normalizedKey(QStringView key)
    {
        QString normalized;
        normalized.reserve(key.size());
        for (const QChar character : key)
        {
            if (character.isLetterOrNumber())
                normalized.append(character.toLower());
        }
        return normalized;
    }

    bool isCredentialKey(QStringView rawKey)
    {
        const QString key = normalizedKey(rawKey);
        if (key.isEmpty())
            return false;
        static const QSet<QString> exact {
            u"pwd"_s, u"pass"_s, u"password"_s, u"passwd"_s, u"passphrase"_s,
            u"key"_s, u"apikey"_s, u"auth"_s, u"authorization"_s, u"sid"_s,
            u"session"_s, u"sessionid"_s, u"token"_s, u"secret"_s, u"cookie"_s
        };
        if (exact.contains(key))
            return true;
        // Credential-looking compound keys: client_secret, api_key,
        // access_token, set-cookie, csrf_token, session_id, auth_token...
        static const QStringList suffixes {
            u"password"_s, u"passwd"_s, u"passphrase"_s, u"secret"_s, u"token"_s,
            u"apikey"_s, u"cookie"_s, u"session"_s, u"sessionid"_s, u"credential"_s,
            u"credentials"_s, u"auth"_s
        };
        if (std::ranges::any_of(suffixes, [&key](const QString &suffix)
        {
            return key.endsWith(suffix) && (key.size() > suffix.size());
        }))
        {
            return true;
        }
        // Only key-qualified names such as api_key, client_key or secret_key
        // are credentials; a bare word ending in "key" is not.
        static const QStringList keyPrefixes {
            u"api"_s, u"client"_s, u"access"_s, u"secret"_s, u"private"_s,
            u"auth"_s, u"app"_s, u"session"_s
        };
        return key.endsWith(u"key"_s) && std::ranges::any_of(keyPrefixes,
            [&key](const QString &prefix) { return key.startsWith(prefix); });
    }

    // Removes an HTTP response body entirely, whether the separator is CRLF or LF.
    QString withoutResponseBody(QString text)
    {
        // Accept a status line anywhere in the text (the error may be a
        // sentence followed by the raw response).
        qsizetype status = text.indexOf(u"HTTP/"_s, 0, Qt::CaseInsensitive);
        while (status > 0 && text.at(status - 1) != u'\n')
            status = text.indexOf(u"HTTP/"_s, status + 5, Qt::CaseInsensitive);
        if (status < 0)
            return text;
        const qsizetype crlf = text.indexOf(u"\r\n\r\n"_s, status);
        const qsizetype lf = text.indexOf(u"\n\n"_s, status);
        qsizetype separator = -1;
        if ((crlf >= 0) && ((lf < 0) || (crlf <= lf)))
            separator = crlf;
        else if (lf >= 0)
            separator = lf;
        if (separator < 0)
            return text;
        // Keep the status line and headers, drop everything after the blank line.
        const QString head = text.left(separator);
        const qsizetype bodyOffset = separator + ((separator == crlf) ? 4 : 2);
        if (text.mid(bodyOffset).trimmed().isEmpty())
            return head;
        return head + u"\nResponse body: [redacted]"_s;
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

    // Replaces the value that follows a credential key, honouring quoted
    // strings so escaped quotes inside JSON cannot end the value early.
    QString redactCredentialValues(const QString &text)
    {
        struct Span
        {
            qsizetype start;
            qsizetype end;
        };
        QList<Span> spans;
        const QStringView view(text);
        qsizetype index = 0;
        while (index < view.size())
        {
            const QChar character = view.at(index);
            QStringView key;
            qsizetype afterKey = index;
            if ((character == u'"') || (character == u'\''))
            {
                // A quoted token is a key only when the whole quoted string is
                // a bare identifier. Otherwise scan inside it: an error
                // message or JSON string may contain "password=..." itself.
                qsizetype close = index + 1;
                while ((close < view.size()) && (view.at(close) != character))
                    close += (view.at(close) == u'\\') ? 2 : 1;
                if (close >= view.size())
                {
                    ++index;
                    continue;
                }
                const QStringView candidate = view.sliced(index + 1, close - index - 1);
                const bool identifier = !candidate.isEmpty()
                    && std::ranges::all_of(candidate, [](QChar value)
                    {
                        return value.isLetterOrNumber() || (value == u'_') || (value == u'-');
                    });
                if (!identifier)
                {
                    ++index;
                    continue;
                }
                key = candidate;
                afterKey = close + 1;
            }
            else
            {
                while ((afterKey < view.size()) && (view.at(afterKey).isLetterOrNumber()
                    || (view.at(afterKey) == u'_') || (view.at(afterKey) == u'-')))
                {
                    ++afterKey;
                }
                key = view.sliced(index, afterKey - index);
            }
            if (key.isEmpty() || !isCredentialKey(key))
            {
                index = (afterKey > index) ? afterKey : index + 1;
                continue;
            }
            qsizetype cursor = afterKey;
            while ((cursor < view.size()) && view.at(cursor).isSpace())
                ++cursor;
            if ((cursor >= view.size()) || ((view.at(cursor) != u':') && (view.at(cursor) != u'=')))
            {
                index = afterKey;
                continue;
            }
            // Skip the ':' or '=' and any following whitespace.
            ++cursor;
            while ((cursor < view.size()) && view.at(cursor).isSpace())
                ++cursor;
            if (cursor >= view.size())
                break;
            qsizetype valueEnd = cursor;
            const QChar first = view.at(cursor);
            // An already-redacted value must survive a second pass unchanged.
            if (view.sliced(cursor).startsWith(u"[redacted]"_s))
            {
                index = cursor + 10;
                continue;
            }
            if ((first == u'"') || (first == u'\''))
            {
                valueEnd = cursor + 1;
                while ((valueEnd < view.size()) && (view.at(valueEnd) != first))
                    valueEnd += (view.at(valueEnd) == u'\\') ? 2 : 1;
                valueEnd = (std::min)(valueEnd + 1, view.size());
            }
            else
            {
                while ((valueEnd < view.size())
                    && !view.at(valueEnd).isSpace()
                    && !QString(u",;&}]\"'"_s).contains(view.at(valueEnd)))
                {
                    ++valueEnd;
                }
            }
            spans.append({cursor, valueEnd});
            index = valueEnd;
        }
        QString result = text;
        for (auto it = spans.crbegin(); it != spans.crend(); ++it)
            result.replace(it->start, it->end - it->start, u"[redacted]"_s);
        return result;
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
    if (text.isEmpty())
        return text;
    // Remove raw response bodies first: nothing below needs to inspect them.
    QString result = withoutResponseBody(text);
    static const QRegularExpression responseBodyLabel(
        uR"RX(\b(?:raw\s+)?response\s+body\s*[:=]\s*[\s\S]*)RX"_s,
        QRegularExpression::CaseInsensitiveOption);
    result.replace(responseBodyLabel, u"Response body: [redacted]"_s);
    result = redactUrls(std::move(result));
    static const QRegularExpression authorizationHeader(
        uR"RX(\b(proxy-authorization|authorization)\s*:\s*[^\r\n]*)RX"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression cookieHeader(
        uR"RX(\b(set-cookie|cookie)\s*:\s*[^\r\n]*)RX"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bearer(
        uR"RX(\b(Bearer|Basic)\s+[A-Za-z0-9._~+/=-]+)RX"_s,
        QRegularExpression::CaseInsensitiveOption);
    result.replace(authorizationHeader, u"\\1: [redacted]"_s);
    result.replace(cookieHeader, u"\\1: [redacted]"_s);
    result.replace(bearer, u"\\1 [redacted]"_s);
    return redactCredentialValues(result);
}
