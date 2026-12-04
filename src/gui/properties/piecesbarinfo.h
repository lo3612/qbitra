// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez
// SPDX-FileCopyrightText: Copyright (C) 2024 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: Copyright (C) 2016 Eugene Shalygin
// SPDX-License-Identifier: GPL-3.0-or-later
// Upstream authorship retained from src/gui/properties/piecesbar.h:
// Copyright (C) 2024  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2016  Eugene Shalygin
// Copyright (C) 2006  Christophe Dumez
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.
// Engine-independent piece metadata for the retained PiecesBar widgets.

#pragma once

#include <QList>
#include <QString>

// Describes WebAPI piece geometry and file layout without depending on a
// BitTorrent engine type.
class PiecesBarInfo final
{
public:
    struct PieceRange
    {
        int first = 0;
        int last = -1;
    };

    struct File
    {
        QString path;
        qint64 size = 0;
        // Human-readable size as formatted by the caller's own unit helper.
        QString sizeText;
        PieceRange pieces;
    };

    bool isValid() const;
    bool hasFiles() const;
    qint64 totalSize() const;
    qint64 pieceLength() const;
    int pieceCount() const;
    // Length of the piece at the given index; the last piece can be shorter.
    qint64 pieceSize(int pieceIndex) const;
    const QList<File> &files() const;
    // Returns no index when the geometry is unknown or the index is out of range.
    QList<int> fileIndicesForPiece(int pieceIndex) const;
    PieceRange filePieceRange(int fileIndex) const;

    void clear();
    // A non-positive piece count is derived from totalSize and pieceLength.
    // Inconsistent geometry or a derived count exceeding int is invalid.
    void setGeometry(qint64 totalSize, qint64 pieceLength, int pieceCount);
    void setFiles(QList<File> files);

private:
    qint64 m_totalSize = 0;
    qint64 m_pieceLength = 0;
    int m_pieceCount = 0;
    QList<File> m_files;
};
