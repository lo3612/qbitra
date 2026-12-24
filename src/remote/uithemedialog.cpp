// SPDX-FileCopyrightText: Copyright (C) 2026 lo3612
// SPDX-License-Identifier: GPL-3.0-or-later
// Based on qBittorrent's UIThemeDialog; the retained OpenSSL exception applies.

#include "uithemedialog.h"

#include <algorithm>

#include <QAction>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QTabWidget>
#include <QVBoxLayout>

#include "gui/uithemecommon.h"
#include "uitememanager.h"

using namespace Qt::Literals::StringLiterals;

namespace
{
    QAction *addResetAction(QPushButton *preview, const QString &text)
    {
        auto *reset = new QAction(text, preview);
        preview->addAction(reset);
        preview->setContextMenuPolicy(Qt::ActionsContextMenu);
        new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F10), preview, preview, [preview]
        {
            QMenu::exec(preview->actions(), preview->mapToGlobal(preview->rect().center()), nullptr, preview);
        }, Qt::WidgetShortcut);
        return reset;
    }
}

class Remote::UIThemeDialog::ColorCell final : public QPushButton
{
public:
    ColorCell(const QColor &current, const QColor &defaults, QWidget *parent)
        : QPushButton(parent)
        , m_current {current}
        , m_defaults {defaults}
        , m_reset {addResetAction(this, Remote::UIThemeDialog::tr("Reset"))}
    {
        setIconSize({16, 16});
        connect(this, &QPushButton::clicked, this, &ColorCell::chooseColor);
        connect(m_reset, &QAction::triggered, this, [this]
        {
            m_current = m_defaults;
            applyColor();
        });
        applyColor();
    }

    QColor currentColor() const
    {
        return m_current;
    }

    bool hasOverride() const
    {
        return m_current != m_defaults;
    }

private:
    void chooseColor()
    {
        const QColor previous = m_current;
        QColorDialog dialog(previous, this);
        dialog.setWindowTitle(Remote::UIThemeDialog::tr("Choose UI theme color"));
        dialog.setOption(QColorDialog::ShowAlphaChannel);
        connect(&dialog, &QColorDialog::currentColorChanged, this, [this](const QColor &color)
        {
            m_current = color;
            applyColor();
        });
        const QColor selected = (dialog.exec() == QDialog::Accepted) ? dialog.selectedColor() : QColor();
        m_current = selected.isValid() ? selected : previous;
        applyColor();
    }

    void applyColor()
    {
        if (m_current.isValid())
        {
            const bool transparent = m_current.alpha() < 255;
            const qreal dpr = devicePixelRatioF();
            QPixmap swatch(qRound(16 * dpr), qRound(16 * dpr));
            swatch.setDevicePixelRatio(dpr);
            swatch.fill(palette().color(QPalette::Mid));
            QPainter painter(&swatch);
            if (transparent)
            {
                painter.fillRect(1, 1, 14, 14, Qt::white);
                painter.fillRect(1, 1, 7, 7, Qt::lightGray);
                painter.fillRect(8, 8, 7, 7, Qt::lightGray);
            }
            painter.fillRect(1, 1, 14, 14, m_current);
            painter.end();
            setIcon(QIcon(swatch));
            setText(m_current.name(transparent ? QColor::HexArgb : QColor::HexRgb));
        }
        else
        {
            setIcon({});
            setText(Remote::UIThemeDialog::tr("Inherit from Qt"));
        }
        setAccessibleDescription(text());
        m_reset->setEnabled(hasOverride());
    }

    QColor m_current;
    QColor m_defaults;
    QAction *m_reset;
};

class Remote::UIThemeDialog::IconCell final : public QPushButton
{
public:
    IconCell(DefaultThemeIcon currentIcon, QString defaultsPath, const QColor &previewBackground, QWidget *parent)
        : QPushButton(parent)
        , m_currentIcon {std::move(currentIcon)}
        , m_currentPath {m_currentIcon.bytes.isEmpty() ? defaultsPath : QString()}
        , m_defaultsPath {std::move(defaultsPath)}
        , m_previewBackground {previewBackground}
        , m_reset {addResetAction(this, Remote::UIThemeDialog::tr("Reset"))}
    {
        setIconSize({32, 32});
        connect(this, &QPushButton::clicked, this, &IconCell::browse);
        connect(m_reset, &QAction::triggered, this, [this]
        {
            m_currentPath = m_defaultsPath;
            applyIcon();
        });
        applyIcon();
    }

    bool hasOverride() const
    {
        return m_currentPath != m_defaultsPath;
    }

    bool freeze(DefaultThemeIcon *icon, QString *error) const
    {
        if (m_currentPath.isEmpty())
        {
            *icon = m_currentIcon;
            return DefaultThemeStore::validateIcon(*icon, error);
        }
        return DefaultThemeStore::readIcon(m_currentPath, icon, error);
    }

private:
    void browse()
    {
        const QString path = QFileDialog::getOpenFileName(this, Remote::UIThemeDialog::tr("Select UI theme icon"),
            QDir::homePath(), Remote::UIThemeDialog::tr("Supported image files (*.svg *.png)"));
        if (!path.isEmpty())
        {
            m_currentPath = path;
            applyIcon();
        }
    }

    void applyIcon()
    {
        const qreal dpr = devicePixelRatioF();
        QIcon current(m_currentPath);
        if (m_currentPath.isEmpty() && !m_currentIcon.bytes.isEmpty())
        {
            QPixmap image;
            image.loadFromData(m_currentIcon.bytes, m_currentIcon.format.constData());
            current = QIcon(image);
        }
        const QPixmap glyph = current.pixmap({24, 24}, dpr);
        if (glyph.isNull())
        {
            setIcon({});
            setText(Remote::UIThemeDialog::tr("Browse…"));
        }
        else
        {
            QPixmap preview(qRound(32 * dpr), qRound(32 * dpr));
            preview.setDevicePixelRatio(dpr);
            preview.fill(m_previewBackground);
            QPainter painter(&preview);
            const QSizeF size = glyph.deviceIndependentSize();
            painter.drawPixmap(QPointF((32 - size.width()) / 2, (32 - size.height()) / 2), glyph);
            painter.end();
            setIcon(QIcon(preview));
            setText({});
        }
        setToolTip(m_currentPath);
        setAccessibleDescription(m_currentPath);
        m_reset->setEnabled(m_currentPath != m_defaultsPath);
    }

    DefaultThemeIcon m_currentIcon;
    QString m_currentPath;
    QString m_defaultsPath;
    QColor m_previewBackground;
    QAction *m_reset;
};

namespace
{
    Remote::DefaultThemeDraft initialDraft()
    {
        Remote::DefaultThemeDraft result;
        Remote::UIThemeManager::instance()->loadDefaultThemeDraft(&result);
        return result;
    }
}

Remote::UIThemeDialog::UIThemeDialog(QSettings *settings, QWidget *parent)
    : UIThemeDialog(initialDraft(), parent)
{
    resize(settings ? settings->value(u"GUI/UIThemeDialog/Size"_s, QSize(720, 520)).toSize() : QSize(720, 520));
    if (m_draft.baselineSnapshot.fingerprint.isEmpty())
        m_loadError = tr("Could not load the default theme. Close this dialog and repair its storage before editing.");
}

Remote::UIThemeDialog::UIThemeDialog(const DefaultThemeDraft &draft, QWidget *parent)
    : QDialog(parent)
    , m_draft {draft}
{
    setWindowTitle(tr("UI Theme Configuration"));
    resize(720, 520);

    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    layout->addWidget(tabs, 1);

    const QString lightMode = tr("Light Mode");
    const QString darkMode = tr("Dark Mode");
    const auto makeTable = [tabs, &lightMode, &darkMode](const QString &title, const QString &filterText, const QString &idHeader)
    {
        auto *page = new QWidget(tabs);
        auto *pageLayout = new QVBoxLayout(page);
        auto *filter = new QLineEdit(page);
        filter->setPlaceholderText(filterText);
        filter->setAccessibleName(filterText);
        filter->setClearButtonEnabled(true);
        pageLayout->addWidget(filter);

        auto *scroll = new QScrollArea(page);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        auto *container = new QWidget(scroll);
        auto *containerLayout = new QVBoxLayout(container);
        auto *grid = new QGridLayout;
        containerLayout->addLayout(grid);
        grid->setColumnStretch(0, 1);
        const QStringList headers {idHeader, lightMode, darkMode};
        for (int column = 0; column < headers.size(); ++column)
        {
            auto *header = new QLabel(headers.at(column), container);
            QFont font = header->font();
            font.setBold(true);
            header->setFont(font);
            if (column > 0)
                header->setAlignment(Qt::AlignCenter);
            grid->addWidget(header, 0, column);
        }

        auto *empty = new QLabel(tr("No matches found."), container);
        empty->setAlignment(Qt::AlignCenter);
        empty->hide();
        containerLayout->addWidget(empty);
        containerLayout->addStretch();
        scroll->setWidget(container);
        pageLayout->addWidget(scroll, 1);
        tabs->addTab(page, title);

        connect(filter, &QLineEdit::textChanged, page, [grid, scroll, empty](const QString &text)
        {
            const QString query = text.trimmed();
            bool hasMatches = false;
            for (int row = 1; row < grid->rowCount(); ++row)
            {
                auto *id = static_cast<QLabel *>(grid->itemAtPosition(row, 0)->widget());
                const bool matches = id->text().contains(query, Qt::CaseInsensitive);
                id->setVisible(matches);
                grid->itemAtPosition(row, 1)->widget()->setVisible(matches);
                grid->itemAtPosition(row, 2)->widget()->setVisible(matches);
                hasMatches |= matches;
            }
            empty->setVisible(!hasMatches);
            scroll->ensureVisible(0, 0);
        });

        // The filter updates as the user types, so Enter must not save the dialog from this field.
        auto *enter = new QShortcut(filter);
        enter->setKeys(QList<QKeySequence> {QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
        enter->setContext(Qt::WidgetShortcut);
        return grid;
    };

    const auto addRow = [&lightMode, &darkMode](QGridLayout *grid, const int row, const QString &id,
        QPushButton *light, QPushButton *dark)
    {
        auto *label = new QLabel(id, grid->parentWidget());
        label->setTextFormat(Qt::PlainText);
        grid->addWidget(label, row, 0);
        //: The theme item ID (%1) and its color mode (%2), for screen readers.
        const QString previewName = tr("%1 (%2)");
        light->setAccessibleName(previewName.arg(id, lightMode));
        dark->setAccessibleName(previewName.arg(id, darkMode));
        grid->addWidget(light, row, 1);
        grid->addWidget(dark, row, 2);
    };

    const auto manager = UIThemeManager::instance();
    auto *colorsGrid = makeTable(tr("Colors"), tr("Filter colors by ID"), tr("Color ID"));
    auto colorDefaults = defaultUIThemeColors();
    colorDefaults.insert(defaultPaletteColors());
    auto colorIds = colorDefaults.keys();
    std::sort(colorIds.begin(), colorIds.end());
    for (int row = 0; row < colorIds.size(); ++row)
    {
        const QString &id = colorIds.at(row);
        const UIThemeColor defaults = colorDefaults.value(id);
        auto *light = new ColorCell(draft.lightColors.value(id, defaults.light),
            defaults.light, colorsGrid->parentWidget());
        auto *dark = new ColorCell(draft.darkColors.value(id, defaults.dark),
            defaults.dark, colorsGrid->parentWidget());
        m_lightColors.insert(id, light);
        m_darkColors.insert(id, dark);
        addRow(colorsGrid, row + 1, id, light, dark);
    }

    auto *iconsGrid = makeTable(tr("Icons"), tr("Filter icons by ID"), tr("Icon ID"));
    const QSet<QString> iconSet = defaultUIThemeIcons();
    QStringList iconIds(iconSet.begin(), iconSet.end());
    std::sort(iconIds.begin(), iconIds.end());
    for (int row = 0; row < iconIds.size(); ++row)
    {
        const QString &id = iconIds.at(row);
        auto *light = new IconCell(draft.lightIcons.value(id),
            manager->builtinThemeIconPath(id, ThemeColorMode::Light), Qt::white, iconsGrid->parentWidget());
        auto *dark = new IconCell(draft.darkIcons.value(id),
            manager->builtinThemeIconPath(id, ThemeColorMode::Dark), QColor(25, 25, 25), iconsGrid->parentWidget());
        m_lightIcons.insert(id, light);
        m_darkIcons.insert(id, dark);
        addRow(iconsGrid, row + 1, id, light, dark);
    }

    auto *resetHint = new QLabel(tr("To reset a preview, right-click it or press Shift+F10 while it has focus."), this);
    resetHint->setWordWrap(true);
    layout->addWidget(resetHint);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &UIThemeDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

Remote::UIThemeDialog::~UIThemeDialog() = default;

const Remote::DefaultThemeDraft &Remote::UIThemeDialog::draft() const
{
    return m_draft;
}

void Remote::UIThemeDialog::accept()
{
    QHash<QString, QColor> lightColors;
    QHash<QString, QColor> darkColors;
    const auto collectColors = [](const QHash<QString, ColorCell *> &cells, QHash<QString, QColor> &result)
    {
        for (auto it = cells.cbegin(); it != cells.cend(); ++it)
        {
            if (it.value()->hasOverride())
                result.insert(it.key(), it.value()->currentColor());
        }
    };
    collectColors(m_lightColors, lightColors);
    collectColors(m_darkColors, darkColors);

    DefaultThemeDraft candidate;
    candidate.baselineSnapshot = m_draft.baselineSnapshot;
    candidate.lightColors = std::move(lightColors);
    candidate.darkColors = std::move(darkColors);
    QString error = m_loadError;
    const auto collectIcons = [&error](const QHash<QString, IconCell *> &cells,
        QHash<QString, DefaultThemeIcon> &result)
    {
        for (auto it = cells.cbegin(); it != cells.cend(); ++it)
        {
            if (!it.value()->hasOverride())
                continue;
            DefaultThemeIcon icon;
            if (!it.value()->freeze(&icon, &error))
                return false;
            result.insert(it.key(), std::move(icon));
        }
        return true;
    };
    if (!error.isEmpty() || !collectIcons(m_lightIcons, candidate.lightIcons)
        || !collectIcons(m_darkIcons, candidate.darkIcons))
    {
        QMessageBox::warning(this, tr("UI Theme Configuration"), error);
        return;
    }
    m_draft = std::move(candidate);
    QDialog::accept();
}
