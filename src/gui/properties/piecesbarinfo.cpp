// SPDX-FileCopyrightText: Copyright (C) 2006 Christophe Dumez
// SPDX-FileCopyrightText: Copyright (C) 2024-2025 Vladimir Golovnev <glassez@yandex.ru>
// SPDX-FileCopyrightText: Copyright (C) 2016 Eugene Shalygin
// SPDX-License-Identifier: GPL-3.0-or-later
// Upstream authorship retained from src/gui/properties/piecesbar.cpp:
// Copyright (C) 2024-2025  Vladimir Golovnev <glassez@yandex.ru>
// Copyright (C) 2016  Eugene Shalygin
// Copyright (C) 2006  Christophe Dumez
// The retained qBittorrent OpenSSL linking exception applies; see COPYING.

#include "piecesbarinfo.h"

#include <algorithm>
#include <limits>
#include <utility>

bool PiecesBarInfo::isValid() const
{
    return (m_totalSize > 0) && (m_pieceLength > 0) && (m_pieceCount > 0);
}

bool PiecesBarInfo::hasFiles() const
{
    return !m_files.isEmpty();
}

qint64 PiecesBarInfo::totalSize() const
{
    return m_totalSize;
}

qint64 PiecesBarInfo::pieceLength() const
{
    return m_pieceLength;
}

int PiecesBarInfo::pieceCount() const
{
    return m_pieceCount;
}

qint64 PiecesBarInfo::pieceSize(const int pieceIndex) const
{
    if (!isValid() || (pieceIndex < 0) || (pieceIndex >= m_pieceCount))
        return 0;
    if (pieceIndex + 1 < m_pieceCount)
        return m_pieceLength;
    return std::max<qint64>(1, m_totalSize - (m_pieceLength * (m_pieceCount - 1)));
}

const QList<PiecesBarInfo::File> &PiecesBarInfo::files() const
{
    return m_files;
}

QList<int> PiecesBarInfo::fileIndicesForPiece(const int pieceIndex) const
{
    QList<int> indexes;
    if ((pieceIndex < 0) || (pieceIndex >= m_pieceCount))
        return indexes;
    for (int index = 0; index < static_cast<int>(m_files.size()); ++index)
    {
        const PieceRange &range = m_files.at(index).pieces;
        if ((range.first <= pieceIndex) && (pieceIndex <= range.last))
            indexes.append(index);
    }
    return indexes;
}

PiecesBarInfo::PieceRange PiecesBarInfo::filePieceRange(const int fileIndex) const
{
    if ((fileIndex < 0) || (fileIndex >= static_cast<int>(m_files.size())))
        return {};
    return m_files.at(fileIndex).pieces;
}

void PiecesBarInfo::clear()
{
    *this = {};
}

void PiecesBarInfo::setGeometry(const qint64 totalSize, const qint64 pieceLength, const int pieceCount)
{
    m_totalSize = 0;
    m_pieceLength = 0;
    m_pieceCount = 0;
    if ((totalSize <= 0) || (pieceLength <= 0))
        return;
    const qint64 expectedCount = (totalSize / pieceLength) + ((totalSize % pieceLength) != 0);
    if ((expectedCount > std::numeric_limits<int>::max())
        || ((pieceCount > 0) && (pieceCount != expectedCount)))
    {
        return;
    }
    m_totalSize = totalSize;
    m_pieceLength = pieceLength;
    m_pieceCount = static_cast<int>(expectedCount);
}

void PiecesBarInfo::setFiles(QList<File> files)
{
    if (m_pieceCount > 0)
    {
        for (File &file : files)
        {
            if (file.pieces.last < file.pieces.first)
                continue;
            file.pieces.first = std::clamp(file.pieces.first, 0, m_pieceCount - 1);
            file.pieces.last = std::clamp(file.pieces.last, file.pieces.first, m_pieceCount - 1);
        }
    }
    m_files = std::move(files);
}
