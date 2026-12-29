#pragma once

#include <QObject>
#include <QRectF>
#include <QtQml/qqmlregistration.h>

#include "gui/quick/ui/thumbnails/thumbnailstriplayout.h"

// What the layout of the folder grid depends on.
struct FolderGridLayoutInput {
    static constexpr int kDefaultLabelLines = 2;

    // Width of the grid area without the scroll bar, in logical pixels.
    int viewWidth = 0;
    // The folderViewIconSize setting (bounded to kMinimumIconSize -
    // kMaximumIconSize).
    int iconSize = 0;
    int itemCount = 0;
    // Line height of the label font (QFontMetrics::height()).
    int textHeight = 0;
    // Number of text lines reserved below the thumbnail (2 for name + info in
    // grid mode, 1 for name-only folder cells in masonry mode).
    int labelLines = kDefaultLabelLines;
    // Whether a full row is horizontally centred between the side margins
    // (enabled in grid mode, disabled for the left-aligned masonry folder strip).
    bool centre = true;
    // Whether the horizontal remainder of a full row is distributed across the
    // gaps between columns (enabled for the masonry folder strip when !centre).
    bool justify = false;
};

// Geometry of the folder grid, as FolderGridView::gridGeometry() and the
// labelled ThumbnailWidget (THUMB_NORMAL, padding 8) compute it, in logical
// pixels: the columns that fit between the side margins, centred when enabled
// and the directory fills a row (or justified across the gaps when justify is
// enabled), below a top margin. The cell is described like a
// cell of the thumbnail strip, so the strip's cell item draws it; the cell
// size is rounded to whole pixels.
struct FolderGridLayout {
    Q_GADGET
    QML_VALUE_TYPE(folderGridLayout)
    QML_UNCREATABLE("Provided by FolderGridController.layout")
    Q_PROPERTY(ThumbnailStripLayout cell MEMBER cell FINAL)
    Q_PROPERTY(int columns MEMBER columns FINAL)
    Q_PROPERTY(qreal left MEMBER left FINAL)
    Q_PROPERTY(int top MEMBER top FINAL)
    Q_PROPERTY(int cellWidth READ cellWidth FINAL)
    Q_PROPERTY(int cellHeight READ cellHeight FINAL)

public:
    static constexpr int kMinimumIconSize = 128;
    static constexpr int kMaximumIconSize = 1024;
    static constexpr int kDefaultIconSize = 256;
    // Ctrl + wheel changes the icon size by this step.
    static constexpr int kZoomStep = 16;
    static constexpr int kLeftMargin = 14;
    static constexpr int kRightMargin = 14;
    static constexpr int kTopMargin = 14;
    // Padding between the cell surface and the thumbnail area, and the cell
    // margins (ThumbnailWidget defaults).
    static constexpr int kPadding = 8;
    static constexpr int kCellMargin = 2;
    // Maximum extra space added to a single gap when justifying a row, as a
    // fraction of cellWidth (prevents wide gaps on narrow 2-3 column windows).
    static constexpr double kMaxJustifyGapRatio = 0.25;

    ThumbnailStripLayout cell;
    int columns = 1;
    // Position of the first column and of the first row.
    qreal left = kLeftMargin;
    int top = kTopMargin;
    // Total horizontal remainder distributed across the (columns - 1) gaps.
    int justifyExtra = 0;

    [[nodiscard]] int cellWidth() const { return cell.cellWidth; }
    [[nodiscard]] int cellHeight() const { return cell.cellHeight; }
    // Cell of the item at index, in content coordinates (the first row
    // starts at top).
    [[nodiscard]] QRectF itemRect(int index) const;

    friend bool operator==(const FolderGridLayout &, const FolderGridLayout &) = default;
};

[[nodiscard]] int boundedFolderIconSize(int size);
[[nodiscard]] FolderGridLayout folderGridLayoutFor(const FolderGridLayoutInput &input);
