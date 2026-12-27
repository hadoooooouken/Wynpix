#pragma once

#include <QColor>
#include <QFont>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "components/settingseditor/settingsscales.h"
#include "gui/quick/bridges/uisettings.h"
#include "gui/quick/ui/thumbnails/stripmasonrycontroller.h"
#include "gui/quick/ui/thumbnails/thumbnaillistmodel.h"
#include "gui/quick/ui/thumbnails/thumbnailstriplayout.h"

// The thumbnail panel of the document view (MainPanel.qml) with the rules of
// the widget DocumentWidget, MainPanel and SlidePanel:
// - the panel exists while the panel setting is on; its content is created
//   once creation is allowed (after the first document was shown), so it
//   adds nothing to the first frame;
// - a pinned panel is part of the layout (docked) and shown while the window
//   is at least kMinimumWindowWidth x kMinimumWindowHeight;
// - an unpinned panel floats over the viewer: it slides in when the pointer
//   enters its area with no button pressed (in fullscreen only, with that
//   setting), and slides out panelHideDelayMs after the pointer left the
//   area grown by kHoverMarginPx - at least kWindowExitMinimumHideDelayMs
//   after the pointer left the window or the window was deactivated. A
//   press in the area (a drag of the image) keeps it hidden until the
//   pointer leaves the area. Entering the folder view hides it at once;
// - the exit button is shown in fullscreen for a panel at the top or right;
//   on both panels QML shows the fullscreen minimize, restore and close row,
//   and for a top panel adds a full-width header row of topPanelHeight above
//   the strip (file info, drag-out area, window controls), included in
//   panelExtent and panelRect();
// - the pin button publishes the new pinned state to store; the strip mode
//   button does the same for the masonry mode, in which the thumbnails keep
//   the proportions of their images (StripMasonryController) and show no
//   labels. The preview size +/- buttons step the preview size within the
//   settings slider range and publish it to store. The layout of the tiles
//   and the anchoring of the view are the business of StripMasonryController;
//   this controller only turns the mode on and gives the model what the mode
//   changes: the rows, the target boxes.
// It also derives the strip layout from the settings and the label font, and
// configures the thumbnail model with it (request size in device pixels,
// crop, unloading, scrolling). While the panel slides, the model requests no
// thumbnails; while it is hidden but could be shown (enabled, the window
// large enough, pinned or allowed to show in this window mode), the hidden
// strip prefetches what it shows first, so it slides in filled.
//
// Owned by the Quick UI host. GUI thread only.
class ThumbnailPanelController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the Quick UI host")
    Q_PROPERTY(ThumbnailListModel *model READ model CONSTANT FINAL)
    Q_PROPERTY(bool enabled READ isEnabled NOTIFY enabledChanged FINAL)
    Q_PROPERTY(bool creationAllowed READ isCreationAllowed NOTIFY creationAllowedChanged FINAL)
    Q_PROPERTY(bool shown READ isShown NOTIFY shownChanged FINAL)
    Q_PROPERTY(bool animated READ isAnimated NOTIFY shownChanged FINAL)
    Q_PROPERTY(bool pinned READ isPinned NOTIFY pinnedChanged FINAL)
    Q_PROPERTY(bool docked READ isDocked NOTIFY dockedChanged FINAL)
    Q_PROPERTY(SettingsEnums::PanelPosition position READ position NOTIFY positionChanged FINAL)
    Q_PROPERTY(ThumbnailStripLayout layout READ layout NOTIFY layoutChanged FINAL)
    Q_PROPERTY(StripMasonryController *masonry READ masonry CONSTANT FINAL)
    Q_PROPERTY(bool exitButtonVisible READ isExitButtonVisible NOTIFY exitButtonVisibleChanged FINAL)
    Q_PROPERTY(bool topHeaderVisible READ isTopHeaderVisible NOTIFY topHeaderChanged FINAL)
    Q_PROPERTY(int topHeaderHeight READ topHeaderHeight NOTIFY topHeaderChanged FINAL)
    Q_PROPERTY(int panelExtent READ panelExtent NOTIFY panelExtentChanged FINAL)
    Q_PROPERTY(int previewSize READ previewSize NOTIFY previewSizeChanged FINAL)
    Q_PROPERTY(bool canIncreasePreviewSize READ canIncreasePreviewSize NOTIFY previewSizeChanged FINAL)
    Q_PROPERTY(bool canDecreasePreviewSize READ canDecreasePreviewSize NOTIFY previewSizeChanged FINAL)
    Q_PROPERTY(int slideDistance READ slideDistance CONSTANT FINAL)
    Q_PROPERTY(int animationInDuration READ animationInDuration CONSTANT FINAL)
    Q_PROPERTY(int animationOutDuration READ animationOutDuration CONSTANT FINAL)

public:
    static constexpr int kMinimumWindowWidth = 800;
    static constexpr int kMinimumWindowHeight = 500;
    static constexpr int kHoverMarginPx = 8;
    // Grace period after the pointer left the window (an incidental dip
    // onto the taskbar), independent of a shorter hide delay setting.
    static constexpr int kWindowExitMinimumHideDelayMs = 600;
    // The slide: distance and duration of the show and hide animation.
    static constexpr int kSlideDistancePx = 40;
    static constexpr int kAnimationInDurationMs = 250;
    static constexpr int kAnimationOutDurationMs = 200;
    // Preview size step per +/- button click: 3 steps of the settings slider.
    static constexpr int kPreviewSizeSliderSteps = 3;
    static constexpr int kPreviewSizeStepPx =
        kPreviewSizeSliderSteps * SettingsScales::kPanelSizePixelsPerStep;
    static_assert(kPreviewSizeStepPx >= SettingsScales::kPanelSizePixelsPerStep,
                  "Preview size step must cover at least one slider step");
    // model must outlive the controller; settings: the initial UI settings.
    ThumbnailPanelController(ThumbnailListModel &model, const UiSettingsSnapshot &settings,
                             QObject *parent = nullptr);

    [[nodiscard]] ThumbnailListModel *model();
    [[nodiscard]] bool isEnabled() const;
    [[nodiscard]] bool isCreationAllowed() const;
    [[nodiscard]] bool isShown() const;
    // The last change of shown slides (otherwise it is immediate).
    [[nodiscard]] bool isAnimated() const;
    [[nodiscard]] bool isPinned() const;
    [[nodiscard]] bool isDocked() const;
    [[nodiscard]] SettingsEnums::PanelPosition position() const;
    [[nodiscard]] ThumbnailStripLayout layout() const;
    [[nodiscard]] StripMasonryController *masonry();
    [[nodiscard]] bool isExitButtonVisible() const;
    [[nodiscard]] bool isTopHeaderVisible() const;
    [[nodiscard]] int topHeaderHeight() const;
    [[nodiscard]] int panelExtent() const;
    [[nodiscard]] int previewSize() const;
    [[nodiscard]] bool canIncreasePreviewSize() const;
    [[nodiscard]] bool canDecreasePreviewSize() const;
    [[nodiscard]] int slideDistance() const;
    [[nodiscard]] int animationInDuration() const;
    [[nodiscard]] int animationOutDuration() const;
    // Area of the shown panel in window coordinates (the trigger area).
    [[nodiscard]] QRectF panelRect() const;

    // --- application state -----------------------------------------------
    void applySettings(const UiSettingsSnapshot &settings);
    // Font of the cell labels (the application font).
    void setLabelFont(const QFont &font);
    // Device pixel ratio the thumbnails are requested for.
    void setDevicePixelRatio(qreal ratio);
    // The panel content may be created from now on.
    void allowCreation();
    void setFullscreen(bool fullscreen);
    void setFolderViewActive(bool active);
    void setWindowSize(QSizeF size);
    // The pointer moved to position (window coordinates) with buttons held.
    void pointerMoved(QPointF position, Qt::MouseButtons buttons);
    // The pointer left the window, or the window was deactivated.
    void pointerLeftWindow();
    // Hides an unpinned panel at once.
    void hideNow();
    // Pointer moves bring the floating panel only while the viewer takes
    // input; turning it off (crop mode) hides an unpinned panel at once.
    void setInteractionEnabled(bool enabled);

    // --- QML -------------------------------------------------------------
    Q_INVOKABLE void togglePinned();
    // Switches the strip between the uniform and the masonry mode.
    Q_INVOKABLE void toggleMasonry();
    // Steps the preview size up or down within the settings range.
    Q_INVOKABLE void increasePreviewSize();
    Q_INVOKABLE void decreasePreviewSize();
    // The show or hide slide runs.
    Q_INVOKABLE void setAnimationRunning(bool running);
    Q_INVOKABLE void requestMinimize();
    Q_INVOKABLE void requestRestoreWindowed();
    Q_INVOKABLE void requestWindowClose();
    // Black or white, whichever reads on background (unselected labels).
    Q_INVOKABLE QColor labelTextColor(const QColor &background) const;

signals:
    void enabledChanged();
    void creationAllowedChanged();
    void shownChanged();
    void pinnedChanged();
    void dockedChanged();
    void layoutChanged();
    // The panel moved to another side of the window; the layout may stay the
    // same (left and right panels have identical geometry).
    void positionChanged();
    void exitButtonVisibleChanged();
    void topHeaderChanged();
    void panelExtentChanged();
    void previewSizeChanged();
    // The pin button changed the pinned state; to be stored.
    void pinRequested(bool pinned);
    // The strip mode button changed the masonry mode; to be stored.
    void masonryRequested(bool enabled);
    // The preview size buttons changed the preview size; to be stored.
    void previewSizeRequested(int size);
    void minimizeRequested();
    void restoreWindowedRequested();
    void closeWindowRequested();

private:
    enum class HideSource { None, PointerExit, WindowExit };

    [[nodiscard]] bool isSizeAllowed() const;
    [[nodiscard]] bool hoverShowAllowed() const;
    [[nodiscard]] bool showPossible() const;
    void updateModelPrefetch();
    void setShown(bool shown, bool animated);
    void setPinned(bool pinned);
    void updatePinnedVisibility();
    void updateDocked();
    void updateExitButton();
    void updateTopHeaderAndExtent();
    void updateLayout();
    void configureModel();
    void stepPreviewSize(int delta);
    // The model follows the new layout of the masonry strip, then the view is
    // put back where it was.
    void onMasonryLayoutChanged(const StripScrollAnchor &anchor);
    void scheduleHide(HideSource source);
    void cancelHide();
    void onHideTimeout();

    ThumbnailListModel &mModel;
    StripMasonryController mMasonry;
    PanelSettings mPanel;
    ViewerSettings mViewer;
    QFont mLabelFont;
    qreal mDevicePixelRatio = 1.0;
    ThumbnailStripLayout mLayout;
    QSizeF mWindowSize;
    QTimer mHideTimer;
    HideSource mHideSource = HideSource::None;
    bool mCreationAllowed = false;
    bool mShown = false;
    bool mAnimated = false;
    bool mPinned = false;
    bool mDocked = false;
    bool mFullscreen = false;
    bool mFolderViewActive = false;
    bool mInteractionEnabled = true;
    bool mExitButtonVisible = false;
    bool mTopHeaderVisible = false;
    int mTopHeaderHeight = 0;
    int mPanelExtent = 0;
    // A press started in the trigger area: no hover show until it is left.
    bool mAvoidShow = false;
    QPointF mPointerPosition;
    bool mPointerInWindow = false;
};
