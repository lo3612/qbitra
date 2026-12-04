// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "requestbuilder.h"

using namespace Qt::Literals::StringLiterals;

std::optional<QNetworkRequest> Remote::buildRequest(const QUrl &baseUrl, const QString &endpoint)
{
    if (!baseUrl.isValid() || baseUrl.host().isEmpty()
        || ((baseUrl.scheme() != u"http") && (baseUrl.scheme() != u"https"))
        || !baseUrl.userInfo().isEmpty() || baseUrl.hasQuery() || baseUrl.hasFragment())
    {
        return std::nullopt;
    }
    if (!endpoint.startsWith(u'/') || endpoint.startsWith(u"//") || endpoint.contains(u'?') || endpoint.contains(u'#'))
        return std::nullopt;

    QUrl url = baseUrl;
    QString prefix = url.path();
    if (!prefix.endsWith(u'/'))
        prefix += u'/';
    url.setPath(prefix + endpoint.sliced(1));

    QUrl origin = baseUrl;
    origin.setPath({});
    QNetworkRequest request {url};
    request.setRawHeader("Origin", origin.toEncoded());
    request.setRawHeader("Referer", baseUrl.toEncoded());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    return request;
}
