#pragma once

#include <QObject>
#include <QPointF>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include "components/shellinfo/fileinfotext.h"
#include "gui/ports/shellport.h"
#include "gui/quick/bridges/uisettings.h"
#include "settings_types.h"

// The window chrome shown only in the fullscreen viewer, never in folder view
// (FullscreenInfoOverlay.qml and ControlsOverlay.qml), with the rules of the
// widget UI:
// - the info bar (position, file name, details) is active in fullscreen
//   while the infoBarFullscreen setting is on; it shows when it becomes
//   active, when the file changes and when the pointer touches the top edge
//   of the window, stays visible while the pointer remains there, and fades
//   out after kHideTimeoutMs once the pointer leaves;
// - the window controls (minimize, restore, close) are active in fullscreen
//   when the thumbnail panel is off or at the bottom or left; they show when
//   they become active, when the file changes and when the pointer touches
//   the top edge of the window, stay visible while the pointer remains there
//   or over the controls, and fade out after kHideTimeoutMs once released.
//
// Owned by OverlayCoordinator. GUI thread only.
class FullscreenChromeController final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by OverlayCoordinator")
    Q_PROPERTY(bool infoBarActive READ isInfoBarActive NOTIFY infoBarActiveChanged FINAL)
    Q_PROPERTY(bool infoBarShown READ isInfoBarShown NOTIFY infoBarShownChanged FINAL)
    Q_PROPERTY(bool controlsActive READ areControlsActive NOTIFY controlsActiveChanged FINAL)
    Q_PROPERTY(bool controlsShown READ areControlsShown NOTIFY controlsShownChanged FINAL)
    Q_PROPERTY(QString positionText READ positionText NOTIFY infoTextChanged FINAL)
    Q_PROPERTY(QString nameText READ nameText NOTIFY infoTextChanged FINAL)
    Q_PROPERTY(QString detailsText READ detailsText NOTIFY infoTextChanged FINAL)
    Q_PROPERTY(qreal topEdgeTriggerPx READ topEdgeTriggerPx CONSTANT FINAL)

public:
    // Time without top-edge pointer activity after which the chrome fades out.
    static constexpr int kHideTimeoutMs = 2000;
    // Height of the top edge trigger strip in window logical pixels, matching
    // Main.qml's topEdgeDragHeight.
    static constexpr qreal kTopEdgeTriggerPx = 6.0;

    explicit FullscreenChromeController(QObject *parent = nullptr);

    [[nodiscard]] bool isInfoBarActive() const;
    [[nodiscard]] bool isInfoBarShown() const;
    [[nodiscard]] bool areControlsActive() const;
    [[nodiscard]] bool areControlsShown() const;
    [[nodiscard]] QString positionText() const;
    [[nodiscard]] QString nameText() const;
    [[nodiscard]] QString detailsText() const;
    [[nodiscard]] qreal topEdgeTriggerPx() const;

    void setFullscreen(bool fullscreen);
    void applySettings(const UiSettingsSnapshot &settings);
    // A new current file: updates the texts and shows the active info bar
    // and controls.
    void setFileInfo(const ShellFileInfo &info);
    void setViewMode(ViewMode mode);
    // Hides the floating info bar while a top thumbnail panel (which hosts
    // its own header info bar) is visible, so it does not reappear when the
    // panel slides out.
    void setTopPanelShown(bool shown);
    // Turns the info bar setting over (fullscreen only) and publishes it.
    void toggleInfoBar();
    // The pointer moved in the active window (window logical coordinates).
    void pointerMoved(QPointF position);
    // The pointer left the window or the window lost focus.
    void pointerLeft();

    // The pointer is over the controls.
    Q_INVOKABLE void setControlsHovered(bool hovered);
    Q_INVOKABLE void requestMinimize();
    Q_INVOKABLE void requestRestoreWindowed();
    Q_INVOKABLE void requestWindowClose();

signals:
    void infoBarActiveChanged();
    void infoBarShownChanged();
    void controlsActiveChanged();
    void controlsShownChanged();
    void infoTextChanged();
    // The info bar setting changed through toggleInfoBar(); to be stored.
    void infoBarSettingToggled(bool enabled);
    void minimizeRequested();
    void restoreWindowedRequested();
    void closeWindowRequested();

private:
    void updateActive();
    void updateTexts();
    void showInfoBar();
    void showControls();
    void releaseTopEdge();
    void setInfoBarShown(bool shown);
    void setControlsShown(bool shown);
    void onInfoBarTimeout();
    void onControlsTimeout();

    QTimer mInfoBarTimer;
    QTimer mControlsTimer;
    bool mFullscreen = false;
    bool mInfoBarEnabled = false;
    bool mControlsAllowed = false;
    bool mInfoBarActive = false;
    bool mControlsActive = false;
    bool mInfoBarShown = false;
    bool mControlsShown = false;
    bool mControlsHovered = false;
    bool mPointerAtTopEdge = false;
    bool mTopPanelShown = false;
    ShellFileInfo mInfo;
    ViewMode mViewMode = MODE_DOCUMENT;
    FullscreenInfoText mText;
};
