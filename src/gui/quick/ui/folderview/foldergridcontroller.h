#pragma once

#include <QColor>
#include <QFont>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <optional>

#include "gui/quick/bridges/uisettings.h"
#include "gui/quick/ui/folderview/foldergridlayout.h"
#include "gui/quick/ui/folderview/masonrylayout.h"
#include "gui/quick/ui/folderview/masonrytilesmodel.h"
#include "gui/quick/ui/thumbnails/thumbnaillistmodel.h"

// The thumbnail grid of the folder view (FolderGridView in the widget UI):
// lays the items of a ThumbnailListModel out in rows, configures the model
// (request size, crop, unloading, scrolling) and owns the grid's input
// rules, so that QML only draws and reports:
// - pointer: selection on press and activation by double click (the model's
//   rules), the rubber band over the background (Ctrl toggles against the
//   selection held at its start), the context menu on a right click that
//   was no scroll gesture, Ctrl + wheel zoom;
// - keyboard: Shift anchors a range; the keys themselves are action
//   shortcuts, which call the selection moves below (Up / Down keep the
//   column a short last row moved away from, Page Up / Down move four rows);
// - icon size: 128 - 512, the zoom slider on a log2 scale, reset to default
//   (256) on double-click, stored when the slider is released;
// - masonry: the folders keep the uniform cells in a strip, the images lie in
//   rows of equal height that follow their proportions (MasonryLayout). The
//   sizes of the images arrive while the directory loads, so the layout is
//   made again at most every kLayoutDelayMs, and the view keeps the row at
//   its top in place. Up / Down move to the tile of the next row nearest to
//   where the first move began;
// - drops: copy and move onto items or the background;
// - the number of selected images and whether files wait in the batch
//   converter, for the batch conversion button.
// Requests leave as signals; the Quick UI host connects them to the
// directory view, Settings and the actions. GUI thread only.
class FolderGridController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the Quick UI host")
    Q_PROPERTY(ThumbnailListModel *model READ model CONSTANT FINAL)
    Q_PROPERTY(FolderGridLayout layout READ layout NOTIFY layoutChanged FINAL)
    Q_PROPERTY(int iconSize READ iconSize NOTIFY iconSizeChanged FINAL)
    Q_PROPERTY(int zoomSliderValue READ zoomSliderValue NOTIFY iconSizeChanged FINAL)
    Q_PROPERTY(int zoomSliderMinimum READ zoomSliderMinimum CONSTANT FINAL)
    Q_PROPERTY(int zoomSliderMaximum READ zoomSliderMaximum CONSTANT FINAL)
    Q_PROPERTY(QRectF rubberBand READ rubberBand NOTIFY rubberBandChanged FINAL)
    Q_PROPERTY(int selectedImageCount READ selectedImageCount NOTIFY selectedImageCountChanged FINAL)
    Q_PROPERTY(bool singleFolderSelected READ singleFolderSelected NOTIFY singleFolderSelectedChanged FINAL)
    Q_PROPERTY(bool singleVideoSelected READ singleVideoSelected NOTIFY videoSelectionChanged FINAL)
    Q_PROPERTY(bool onlyVideosSelected READ onlyVideosSelected NOTIFY videoSelectionChanged FINAL)
    // The images are laid out in the masonry layout.
    Q_PROPERTY(bool masonryEnabled READ masonryEnabled NOTIFY masonryEnabledChanged FINAL)
    // True when the masonry layout is settled (either cached sizes were known
    // on entry, or the first batch has settled, or the grace period has elapsed).
    Q_PROPERTY(bool masonryReady READ masonryReady NOTIFY masonryReadyChanged FINAL)
    // Height of the content of the masonry layout; 0 for the uniform grid.
    Q_PROPERTY(qreal masonryContentHeight READ masonryContentHeight NOTIFY masonryLayoutChanged FINAL)
    // The items near the viewport with their tiles, for the masonry view.
    Q_PROPERTY(MasonryTilesModel *tiles READ tiles CONSTANT FINAL)
    // Files wait in the batch converter (hidden by its "Add more" button).
    Q_PROPERTY(bool batchListPending READ batchListPending NOTIFY batchListPendingChanged FINAL)
    Q_PROPERTY(bool canUndoTrash READ canUndoTrash NOTIFY trashUndoStateChanged FINAL)
    Q_PROPERTY(int undoTrashCount READ undoTrashCount NOTIFY trashUndoStateChanged FINAL)

public:
    // Distance beyond the visible rows in which thumbnails are loaded
    // (offscreenPreloadArea of the widget grid).
    static constexpr int kPreloadDistance = 2300;
    // Rows that Page Up / Page Down move.
    static constexpr int kPageRows = 4;
    // Zoom slider: hundredths of log2 of the icon size.
    static constexpr int kSliderScale = 100;
    // The masonry layout follows the arriving image sizes at most this often.
    static constexpr int kLayoutDelayMs = 120;
    // Faster layout delay for sizes arriving within the visible screen.
    static constexpr int kVisibleLayoutDelayMs = 25;
    // The maximum wait for the initial batch of image sizes before revealing the layout.
    static constexpr int kGracePeriodMs = 75;
    // Bounds for the number of initial visible image items to verify before considering the layout settled.
    static constexpr int kMinInitialCheckCount = 16;
    static constexpr int kMaxInitialCheckCount = 80;
    // A view moved by less than this after the layout changed stays put.
    static constexpr qreal kAnchorToleranceDevicePx = 0.5;

    // model must outlive the controller; settings: the initial UI settings.
    FolderGridController(ThumbnailListModel &model, const UiSettingsSnapshot &settings,
                         QObject *parent = nullptr);

    [[nodiscard]] ThumbnailListModel *model() const;
    [[nodiscard]] FolderGridLayout layout() const;
    [[nodiscard]] int iconSize() const;
    [[nodiscard]] int zoomSliderValue() const;
    [[nodiscard]] static int zoomSliderMinimum();
    [[nodiscard]] static int zoomSliderMaximum();
    // The rubber band in view coordinates; empty while none is dragged.
    [[nodiscard]] QRectF rubberBand() const;
    [[nodiscard]] int selectedImageCount() const;
    [[nodiscard]] bool singleFolderSelected() const;
    [[nodiscard]] bool singleVideoSelected() const;
    [[nodiscard]] bool onlyVideosSelected() const;
    [[nodiscard]] bool batchListPending() const;
    void setBatchListPending(bool pending);
    [[nodiscard]] bool canUndoTrash() const;
    [[nodiscard]] int undoTrashCount() const;
    void setTrashUndoState(bool canUndo, int batchSize);
    [[nodiscard]] bool masonryEnabled() const;
    [[nodiscard]] bool masonryReady() const;
    [[nodiscard]] qreal masonryContentHeight() const;
    [[nodiscard]] MasonryTilesModel *tiles();
    // Lays the images out in the masonry layout, or in the uniform grid.
    void setMasonryEnabled(bool enabled);
    // Applies per-tab visual settings without emitting persistence requests.
    void applyTabViewState(int iconSize, bool masonryEnabled);
    // Restores scroll position after a directory load (first by anchor item,
    // falling back to fallbackY when the anchor is unavailable).
    void restoreScrollPosition(int anchorIndex, qreal fallbackY);

    // --- configuration (Quick UI host) -----------------------------------
    void applySettings(const UiSettingsSnapshot &settings);
    void applyGlobalSettings(const UiSettingsSnapshot &settings);
    void setLabelFont(const QFont &font);
    // Thumbnails are requested at the icon size times this ratio.
    void setDevicePixelRatio(qreal ratio);

    // --- view (QML) ------------------------------------------------------
    // Width of the grid area without the scroll bar.
    Q_INVOKABLE void setViewWidth(qreal width);
    Q_INVOKABLE void setIconSize(int size);
    Q_INVOKABLE void resetIconSize();
    Q_INVOKABLE void setZoomSliderValue(int value);
    // The icon size is stored when the slider is released.
    Q_INVOKABLE void setZoomSliderPressed(bool pressed);
    // Pointer events of the view: index is the item under the pointer (-1
    // for none), button a Qt::MouseButton, buttons Qt::MouseButtons,
    // modifiers Qt::KeyboardModifiers, position in view coordinates.
    Q_INVOKABLE void press(int index, int button, int modifiers, QPointF position);
    // Updates selection before a pointer shortcut button runs (middle-click
    // selects an unselected item under the pointer while keeping existing
    // multi-selection and ignoring empty space; other shortcut buttons keep
    // the selection unchanged).
    Q_INVOKABLE void prepareShortcutPress(int index, int button);
    Q_INVOKABLE void move(QPointF position, int buttons, int modifiers);
    Q_INVOKABLE void release(int index, int button, QPointF position);
    Q_INVOKABLE void doubleClick(int index, int button);
    // The item of the masonry layout at the point x, contentY (content
    // coordinates), -1 for none.
    [[nodiscard]] Q_INVOKABLE int masonryItemAt(qreal x, qreal contentY) const;
    Q_INVOKABLE void wheel(QPoint angleDelta, QPoint pixelDelta, int modifiers);
    // A key press (Qt::Key, Qt::KeyboardModifiers); returns false when the
    // action shortcuts should handle it (every key but Shift).
    Q_INVOKABLE bool keyPressed(int key, int modifiers);
    Q_INVOKABLE void keyReleased(int key);
    // The grid lost the keyboard focus or was hidden.
    Q_INVOKABLE void focusLost();
    // Drag and drop over the grid: index is the item under the pointer,
    // action a Qt::DropAction.
    [[nodiscard]] Q_INVOKABLE static bool acceptsDropAction(int action);
    [[nodiscard]] Q_INVOKABLE bool canDropAt(QObject *source, int index) const;
    Q_INVOKABLE void dragMoved(int index);
    Q_INVOKABLE void dragLeft();
    Q_INVOKABLE bool requestDrop(const QList<QUrl> &urls, QObject *source, int index,
                                 QPointF position);
    Q_INVOKABLE void completePendingDrop(int action);
    Q_INVOKABLE void cancelPendingDrop();
    // Context menu rows.
    Q_INVOKABLE void openSelected();
    Q_INVOKABLE void requestBatchConversion();
    Q_INVOKABLE void requestAddToBatch();
    [[nodiscard]] Q_INVOKABLE bool isDirectoryItem(int index) const;
    Q_INVOKABLE void openDirectoryInNewTab(int index);
    Q_INVOKABLE void openSelectedFolderInNewTab();
    // Black or white, whichever reads on background (unselected labels).
    [[nodiscard]] Q_INVOKABLE static QColor labelTextColor(const QColor &background);

    // Selects every item; the current item stays current.
    void selectAll();
    // The folder view actions: activate the current item, move the selection
    // (extended from the range anchor while Shift is held).
    void activateCurrent();
    void selectAbove();
    void selectBelow();
    void selectNext();
    void selectPrevious();
    void pageUp();
    void pageDown();
    void selectFirst();
    void selectLast();

signals:
    void layoutChanged();
    void iconSizeChanged();
    void rubberBandChanged();
    void selectedImageCountChanged();
    void singleFolderSelectedChanged();
    void videoSelectionChanged();
    void batchListPendingChanged();
    void trashUndoStateChanged();
    void masonryEnabledChanged();
    void masonryReadyChanged();
    // The masonry layout was made again (or dropped).
    void masonryLayoutChanged();
    // The icon size changed by the user; to be stored.
    void iconSizeCommitted(int size);
    // A right click that was no gesture, at position (view coordinates).
    void contextMenuRequested(QPointF position);
    void draggedOver(int index);
    void urlsDropped(const QList<QUrl> &urls, QObject *source, int index, Qt::DropAction action);
    void dropMenuRequested(QPointF position);
    void dropMenuClosed();
    void openSelectedRequested();
    void openDirectoryInNewTabRequested(int index);
    void batchConversionRequested();
    void batchAddRequested();

private:
    [[nodiscard]] bool checkRange(int index) const;
    [[nodiscard]] int effectiveDropTarget(int index) const;
    [[nodiscard]] int current() const;
    [[nodiscard]] int itemAbove(int index) const;
    [[nodiscard]] int itemBelow(int index) const;
    [[nodiscard]] int columnOf(int index) const;
    [[nodiscard]] bool sameRow(int one, int two) const;

    void selectOrExtend(int index);
    // Masonry: moves the selection rows up (negative) or down.
    void moveByRows(int rows);
    // Forgets the column (uniform grid) or the position (masonry) Up / Down
    // keep across rows.
    void resetColumnMemory();
    // The items whose cell content touches the rubber band.
    [[nodiscard]] QList<int> rubberBandHits(const QRectF &content) const;

    void updateRubberBand(QPointF position, Qt::KeyboardModifiers modifiers);
    void endRubberBand();

    void updateLayout();
    // Makes the masonry layout from the current sizes and hands it on.
    void rebuildMasonry();
    void scheduleLayout();
    void scheduleFastLayout();
    void configureModel();
    void updateSelectedImageCount();
    void updateVideoSelection();

    void onModelReset();
    void onSourceSizesChanged();
    void onGraceTimeout();
    void setMasonryReady(bool ready);
    void resetMasonryReadiness();
    void tryApplyPendingScrollRestore();
    [[nodiscard]] int initialCheckCount() const;
    [[nodiscard]] bool initialSizesKnown() const;

    ThumbnailListModel &mModel;
    FolderViewSettings mFolderView;
    PanelSettings mPanel;
    ViewerSettings mViewer;
    FolderGridLayout mLayout;
    // Set while the masonry layout is on; null for the uniform grid.
    std::shared_ptr<const MasonryLayout> mMasonryLayout;
    MasonryTilesModel mTiles;
    QTimer mLayoutTimer;
    QTimer mGraceTimer;
    bool mMasonry = false;
    bool mMasonryReady = true;
    bool mInitialBatchPending = false;
    // Horizontal position the first Up / Down of a series began at in the
    // masonry layout, -1 for none.
    qreal mNavigationX = -1.0;
    QFont mLabelFont;
    qreal mDevicePixelRatio = 1.0;
    int mViewWidth = 0;
    int mIconSize = FolderGridLayout::kMinimumIconSize;
    bool mSliderPressed = false;
    // Column of the item before Down moved into a shorter last row.
    int mShiftedColumn = -1;
    int mSelectedImageCount = 0;
    bool mSingleVideoSelected = false;
    bool mOnlyVideosSelected = false;
    bool mBatchListPending = false;
    bool mCanUndoTrash = false;
    int mUndoTrashCount = 0;
    // Item under the pointer of the drag in progress, -1 for none.
    int mDragTarget = -1;

    struct PendingDrop {
        QList<QUrl> urls;
        QPointer<QObject> source;
        bool hadSource = false;
        int index = -1;
    };

    struct PendingScrollRestore {
        int anchorIndex = -1;
        qreal fallbackY = 0.0;
    };

    bool mRubberBandActive = false;
    // Start of the rubber band in content coordinates.
    QPointF mRubberBandOrigin;
    QRectF mRubberBand;
    QList<int> mRubberBandStartSelection;
    std::optional<PendingDrop> mPendingDrop;
    std::optional<PendingScrollRestore> mPendingScrollRestore;
};
