// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "torrentoptionlabels.h"

#include <QCoreApplication>

using namespace Qt::Literals::StringLiterals;

QString Remote::contentLayoutText(const QStringView key)
{
    if (key == u"Original")
        return QCoreApplication::translate("AddNewTorrentDialog", "Original");
    if (key == u"Subfolder")
        return QCoreApplication::translate("AddNewTorrentDialog", "Create subfolder");
    if (key == u"NoSubfolder")
        return QCoreApplication::translate("AddNewTorrentDialog", "Don't create subfolder");
    return key.toString();
}

QString Remote::stopConditionText(const QStringView key)
{
    if (key == u"None")
        return QCoreApplication::translate("AddNewTorrentDialog", "None");
    if (key == u"MetadataReceived")
        return QCoreApplication::translate("AddNewTorrentDialog", "Metadata received");
    if (key == u"FilesChecked")
        return QCoreApplication::translate("AddNewTorrentDialog", "Files checked");
    return key.toString();
}
