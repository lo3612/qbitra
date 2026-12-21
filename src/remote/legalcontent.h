// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>

#include <QString>
#include <QTextDocument>
#include <QUrl>

class QLabel;
class QPushButton;
class QTextBrowser;
class QWidget;

namespace Remote
{
    struct DocumentReadResult
    {
        QString text;
        QString error;
    };

    enum class DocumentCopyMode
    {
        Link,
        ResourcePath
    };

    using DocumentReader = std::function<DocumentReadResult(const QString &resourcePath)>;
    using LinkOpener = std::function<bool(const QUrl &url)>;

    DocumentReadResult readLegalDocument(const QString &resourcePath);
    QString documentUnavailableMessage(const QString &resourcePath, const QString &reason);
    QString documentCopyActionText(DocumentCopyMode mode);

    struct LegalDocumentDisplay
    {
        bool available = false;
        QString resourcePath;
        QString message;
    };

    // 读取并按扩展名渲染内嵌法律文档；baseUrl 始终指向目标资源。
    LegalDocumentDisplay displayLegalDocument(QTextBrowser *browser, const QString &path,
        const DocumentReader &reader);

    // 统一管理“文档不可用/链接失败”文案与可复制路径或链接按钮。
    class LegalDocumentFeedback final
    {
    public:
        LegalDocumentFeedback() = default;
        void attach(QLabel *label, QPushButton *button, QWidget *container = nullptr);
        void show(const QString &message, DocumentCopyMode mode);
        void hide();
        bool isVisible() const;

    private:
        QLabel *m_label = nullptr;
        QPushButton *m_button = nullptr;
        QWidget *m_container = nullptr;
    };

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
