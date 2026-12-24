// SPDX-FileCopyrightText: 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QSet>
#include <QTest>

namespace Test
{
    inline bool tabTo(const QDialog &dialog, const QWidget *target)
    {
        // Offscreen modal prompts can leave no application-wide focus when they close.
        QSet<QWidget *> visited;
        while (auto *focus = dialog.focusWidget())
        {
            if (focus->window() != &dialog || visited.contains(focus))
                break;
            if (focus == target)
                return true;
            visited.insert(focus);
            QTest::keyClick(focus, Qt::Key_Tab);
        }
        return false;
    }
}
