// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>

#include <QString>
#include <QTextDocument>
#include <QUrl>

namespace Remote
{
    struct DocumentReadResult
    {
        QString text;
        QString error;
    };

    using DocumentReader = std::function<DocumentReadResult(const QString &resourcePath)>;
    using LinkOpener = std::function<bool(const QUrl &url)>;

    DocumentReadResult readLegalDocument(const QString &resourcePath);

    // 只在文件系统和系统 URL 处理器边界注入依赖；空函数使用生产默认值。
    struct LegalContentAccess
    {
        DocumentReader documentReader;
        LinkOpener linkOpener;
    };

    // 文档自身不能借助富文本资源读取文件或发起网络请求。
    class LegalDocument final : public QTextDocument
    {
    public:
        explicit LegalDocument(QObject *parent = nullptr);

    protected:
        QVariant loadResource(int type, const QUrl &name) override;
    };

    // 空字符串表示链接不在法律文档白名单内。
    QString legalDocumentPath(const QUrl &base, const QUrl &url);
}
