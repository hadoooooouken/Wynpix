#include "bridgetestfixture.h"

#include <QColor>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMetaProperty>
#include <QMimeData>
#include <QMouseEvent>
#include <QSet>
#include <QTest>
#include <QWheelEvent>

#include <algorithm>
#include <memory>
#include <utility>

#include "gui/quick/adapters/themesnapshotbuilder.h"
#include "settings_types.h"
#include "themestore.h"
#include "utils/filenamevalidation.h"

namespace {
using namespace Qt::StringLiterals;

// Shortcuts the fake dispatcher starts with.
const QMap<QString, QString> &initialShortcuts() {
  static const QMap<QString, QString> shortcuts = {
      {u"nextImage"_s, u"Right"_s},
      {u"prevImage"_s, u"Left"_s},
      {u"zoomIn"_s, u"Ctrl++"_s},
  };
  return shortcuts;
}

const QString kIconFontFamily = u"FluentSystemIcons-Custom"_s;
const QString kTestImagePath = u"C:/fixture/test.png"_s;
// Destinations of the copy / move overlay.
const QStringList kCopyTargets{u"C:/fixture/first"_s, u"C:/fixture/second"_s,
                               u"C:/fixture/third"_s};
constexpr QRgb kTestImageColor = 0xff3080c0;
// Thumbnail strip: preview size, hide delay, and the delivered thumbnails
// (4:3, one hue per item).
constexpr int kTestPreviewsSize = 80;
constexpr int kTestPanelHideDelayMs = 10;
constexpr int kTestThumbnailWidth = 64;
constexpr int kTestThumbnailHeight = 48;
// Size of the image the thumbnails are made from (larger than any cell).
constexpr QSize kTestSourceSize(1600, 1200);
constexpr int kHueSteps = 360;
constexpr int kHueStride = 37;
constexpr int kThumbnailSaturation = 200;
constexpr int kThumbnailValue = 200;

// The application's own dark and light schemes, built as the application
// builds them (the two have distinct backgrounds, so a switch changes
// ThemeTokens). The test application font stands in for the system font
// the text styles derive from.
ThemeSnapshot testTheme(bool dark) {
  return buildThemeSnapshot(
      ThemeStore::colorScheme(dark ? COLORS_DARK : COLORS_LIGHT),
      QGuiApplication::font(), kIconFontFamily);
}

UiSettingsSnapshot testSettings() {
  UiSettingsSnapshot settings;
  settings.viewer.smoothZoom = true;
  settings.viewer.fitMode = SettingsEnums::FitMode::Window;
  settings.viewer.zoomStep = 0.25;
  settings.viewer.imageScrolling = SettingsEnums::ImageScrolling::ByTrackpadAndWheel;
  settings.viewer.mouseScrollingSpeed = 1.0;
  settings.viewer.trackpadDetection = true;
  settings.panel.position = SettingsEnums::PanelPosition::Bottom;
  settings.overlays.zoomIndicatorMode = SettingsEnums::ZoomIndicatorMode::Enabled;
  settings.folderView.iconSize = FolderGridLayout::kMinimumIconSize;
  settings.folderView.placesPanelWidth = FolderViewController::kPlacesPanelMinimumWidth;
  settings.folderView.bookmarksExpanded = true;
  settings.folderView.treeExpanded = true;
  return settings;
}

// Disk usage the fake thumbnail cache reports until it is cleared.
constexpr qint64 kTestCacheBytes = 4096;

// Stored settings the settings window tests start from: valid values of
// every page, two Upscayl models.
SettingsValues testSettingsValues() {
  SettingsValues v;
  v.general.language = u"en_US"_s;
  v.general.autoResizeLimitStep = 18;
  v.general.sortingMode = SORT_NAME;
  v.general.slideshowIntervalMs = 3000;
  v.view.folderEndAction = FOLDER_END_GOTO_ADJACENT;
  v.view.panelEnabled = true;
  v.view.panelHideDelayMs = 600;
  v.view.thumbPanelStyle = TH_PANEL_EXTENDED;
  v.view.panelSizeStep = 20;
  v.view.panelPosition = PANEL_BOTTOM;
  v.view.imageFitMode = FIT_WINDOW;
  v.view.zoomIndicatorMode = INDICATOR_AUTO;
  v.view.focusPoint = FOCUS_CURSOR;
  v.view.expandLimit = 2;
  v.view.zoomStepPercent = 25;
  v.view.zoomLevels = u"0.5,1,2"_s;
  v.view.scalingFilter = QI_FILTER_MKS2021_GPU;
  v.view.casSharpeningPercent = 40;
  v.view.monitorProfileType = u"System"_s;
  v.view.hdrTargetWhiteLevel = 203;
  v.theme.themeMode = THEME_DARK;
  v.theme.accentColor = QColor(u"#3daee9"_s);
  v.theme.backgroundOpacityPercent = 100;
  v.theme.thumbnailOpacityPercent = 60;
  v.controls.mouseScrollingSpeedStep = 2;
  v.advanced.thumbnailerThreads = 4;
  v.advanced.thumbnailResolution = 256;
  v.advanced.thumbnailCacheMaxSizeMB = 512;
  v.advanced.jpegQuality = 95;
  v.advanced.modernQuality = 90;
  v.advanced.pngCompression = 3;
  v.advanced.memoryLimitMB = 1024;
  v.upscale.model = u"modelA"_s;
  v.upscale.limitPercent = 200;
  return v;
}

// The meta-object and address of page in values; nulls for no page.
std::pair<const QMetaObject *, void *> settingsPage(SettingsValues &values,
                                                    const QString &page) {
  if (page == u"general"_s)
    return {&GeneralSettings::staticMetaObject, &values.general};
  if (page == u"view"_s)
    return {&ViewSettings::staticMetaObject, &values.view};
  if (page == u"theme"_s)
    return {&ThemeSettings::staticMetaObject, &values.theme};
  if (page == u"controls"_s)
    return {&ControlsSettings::staticMetaObject, &values.controls};
  if (page == u"advanced"_s)
    return {&AdvancedSettings::staticMetaObject, &values.advanced};
  if (page == u"upscale"_s)
    return {&UpscaleSettings::staticMetaObject, &values.upscale};
  return {nullptr, nullptr};
}

QMetaProperty settingsField(const QMetaObject *page, const QString &field) {
  if (!page)
    return {};
  return page->property(page->indexOfProperty(field.toLatin1().constData()));
}
} // namespace

//------------------------------------------------------------------------------
FakeActionDispatcher::FakeActionDispatcher() : mShortcuts(initialShortcuts()) {}

QString FakeActionDispatcher::shortcutFor(const QString &action) const {
  return mShortcuts.value(action);
}

bool FakeActionDispatcher::invoke(const QString &action) {
  if (!mShortcuts.contains(action))
    return false;
  lastInvoked = action;
  return true;
}

bool FakeActionDispatcher::processEvent(QInputEvent &event) {
  lastModifiers = event.modifiers().toInt();
  if (event.type() == QEvent::KeyPress) {
    lastKey = static_cast<QKeyEvent &>(event).key();
    return true;
  }
  if (event.type() == QEvent::Wheel) {
    lastWheelAngleDelta = static_cast<QWheelEvent &>(event).angleDelta();
    return true;
  }
  if (event.type() == QEvent::MouseButtonPress ||
      event.type() == QEvent::MouseButtonRelease ||
      event.type() == QEvent::MouseButtonDblClick) {
    mouseEventTypes.append(static_cast<int>(event.type()));
    mouseButtons.append(static_cast<int>(static_cast<QMouseEvent &>(event).button()));
    return true;
  }
  return false;
}

QString FakeActionDispatcher::shortcutText(QInputEvent &event) const {
  if (event.type() == QEvent::Wheel) {
    const auto &wheelEvent = static_cast<const QWheelEvent &>(event);
    return wheelEvent.angleDelta().y() > 0 ? u"WheelUp"_s : u"WheelDown"_s;
  }
  if (event.type() == QEvent::MouseButtonPress || event.type() == QEvent::MouseButtonRelease) {
    // Presses of every button but the right one, releases of the right one.
    const auto &mouseEvent = static_cast<const QMouseEvent &>(event);
    const bool rightButton = mouseEvent.button() == Qt::RightButton;
    if ((event.type() == QEvent::MouseButtonPress) == rightButton)
      return {};
    return rightButton ? u"RMB"_s : u"LMB"_s;
  }
  if (event.type() == QEvent::MouseButtonDblClick) {
    const auto &mouseEvent = static_cast<const QMouseEvent &>(event);
    if (mouseEvent.button() == Qt::LeftButton)
      return u"LMB_DoubleClick"_s;
    return {};
  }
  if (event.type() != QEvent::KeyPress)
    return {};
  const auto &keyEvent = static_cast<const QKeyEvent &>(event);
  return QKeySequence(keyEvent.keyCombination()).toString();
}

QString FakeActionDispatcher::keyText(const QKeyEvent &event) const {
  return QKeySequence(event.key()).toString();
}

void FakeActionDispatcher::setShortcut(const QString &action,
                                       const QString &shortcut) {
  mShortcuts.insert(action, shortcut);
}

//------------------------------------------------------------------------------
BridgeTestFixture::BridgeTestFixture(QObject *parent)
    : QObject(parent), mSettings(testSettings()),
      mThemeBridge(testTheme(mDark)), mActionBridge(mDispatcher),
      mViewport(mSettings), mOverlays(mSettings),
      mThumbnailPanel(mThumbnails, mSettings), mContextMenu(mDispatcher),
      mCrop(mSettings), mFolderGrid(mFolderThumbnails, mSettings),
      mFolderView(mFolderGrid, mSettings, QDir::homePath()),
      mSettingsEditor(mSettingsValues, mShortcutScripts),
      mSettingsDialog(mSettingsEditor) {
  resetSettingsStores();
  mThumbnailPanel.setLabelFont(mThemeBridge.fonts().body);
  connectFolderView();
  connectDialogs();
  connect(&mThumbnails, &ThumbnailListModel::thumbnailsNeeded, this,
          [this](const QList<ThumbnailItemRequest> &requests) {
            ++mThumbnailRequestCount;
            mRequestedThumbnailCount += requests.count();
            mUnansweredThumbnails.append(requests);
          });
  connect(&mThumbnails, &ThumbnailListModel::activated, this,
          [this](int index) { mLastActivatedThumbnail = index; });
  connect(&mThumbnailPanel, &ThumbnailPanelController::pinRequested, this,
          [this](bool pinned) { mLastPinRequest = pinned ? 1 : 0; });
  connect(&mThumbnailPanel, &ThumbnailPanelController::previewSizeRequested, this,
          [this](int size) { mLastPreviewSizeRequest = size; });

  connect(&mWindowShell, &MainWindowShell::urlsDropped, this,
          [this](const QList<QUrl> &urls) { mLastDroppedUrls = urls; });

  CopyTargetsModel *targets = mOverlays.copyTargets();
  connect(&mOverlays, &OverlayCoordinator::copyTargetsNeeded, this,
          [targets]() { targets->setTargets(kCopyTargets); });
  connect(targets, &CopyTargetsModel::copyRequested, this,
          [this](const QString &dir) { mLastFileRequest = u"copy:"_s + dir; });
  connect(targets, &CopyTargetsModel::moveRequested, this,
          [this](const QString &dir) { mLastFileRequest = u"move:"_s + dir; });
  connect(mOverlays.renamePrompt(), &RenamePromptController::renameRequested,
          this, [this](const QString &, const QString &name) {
            mLastFileRequest = u"rename:"_s + name;
          });
  connect(&mOverlays, &OverlayCoordinator::saveRequested, this,
          [this]() { mLastFileRequest = u"save"_s; });
  connect(&mOverlays, &OverlayCoordinator::saveAsRequested, this,
          [this]() { mLastFileRequest = u"saveAs"_s; });
  connect(&mOverlays, &OverlayCoordinator::discardEditsRequested, this,
          [this]() { mLastFileRequest = u"discard"_s; });
  connect(mOverlays.messages(), &NotificationOverlayModel::actionTriggered,
          &mActionBridge, [this](const QString &actionId) {
            mActionBridge.invoke(actionId);
          });
  connect(mOverlays.colorAdjustmentsEditor(), &ColorAdjustmentsEditor::previewChanged,
          &mViewport, &ImageViewportController::setColorAdjustments);

  connect(&mContextMenu, &ContextMenuModel::scriptSettingsRequested, this,
          [this]() { ++mScriptSettingsRequests; });

  const auto syncCropImage = [this]() {
    mCrop.setImageSize(mViewport.imageSize());
    mCrop.setDevicePixelRatio(mViewport.devicePixelRatio());
    mCrop.setImageArea(mViewport.imageArea());
  };
  connect(&mViewport, &ImageViewportController::imageChanged, this, syncCropImage);
  connect(&mViewport, &ImageViewportController::imageGeometryChanged, this,
          syncCropImage);
  connect(&mCrop, &CropController::activeChanged, this, [this]() {
    const bool active = mCrop.isActive();
    mViewport.setExpandSmallImagesInFitMode(active);
    if (active)
      mViewport.fitWindow();
    mViewport.setInteractionEnabled(!active);
    mContextMenu.setInteractionEnabled(!active);
    mThumbnailPanel.setInteractionEnabled(!active);
  });
  const auto rectText = [](const QRect &rect) {
    return u"%1,%2,%3,%4"_s.arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height());
  };
  connect(&mCrop, &CropController::cropRequested, this,
          [this, rectText](const QRect &rect) { mLastCropRequest = u"crop:"_s + rectText(rect); });
  connect(&mCrop, &CropController::cropAndSaveRequested, this, [this, rectText](const QRect &rect) {
    mLastCropRequest = u"cropAndSave:"_s + rectText(rect);
  });
  connect(&mCrop, &CropController::defaultActionChosen, this,
          [this](SettingsEnums::CropAction action) {
            mLastCropRequest = u"default:"_s + QString::number(static_cast<int>(action));
          });
}

ThemeBridge &BridgeTestFixture::themeBridge() { return mThemeBridge; }

ActionBridge &BridgeTestFixture::actionBridge() { return mActionBridge; }

QString BridgeTestFixture::lastInvoked() const {
  return mDispatcher.lastInvoked;
}

int BridgeTestFixture::lastKey() const { return mDispatcher.lastKey; }

int BridgeTestFixture::lastModifiers() const {
  return mDispatcher.lastModifiers;
}

QPoint BridgeTestFixture::lastWheelAngleDelta() const {
  return mDispatcher.lastWheelAngleDelta;
}

QVariantList BridgeTestFixture::mouseEventTypes() const {
  return mDispatcher.mouseEventTypes;
}

QVariantList BridgeTestFixture::mouseButtons() const {
  return mDispatcher.mouseButtons;
}

ImageViewportController *BridgeTestFixture::viewportController() {
  return &mViewport;
}

MainWindowShell *BridgeTestFixture::windowShell() {
  return &mWindowShell;
}

QList<QUrl> BridgeTestFixture::lastDroppedUrls() const {
  return mLastDroppedUrls;
}

OverlayCoordinator *BridgeTestFixture::overlays() { return &mOverlays; }

QString BridgeTestFixture::lastFileRequest() const { return mLastFileRequest; }

ThumbnailPanelController *BridgeTestFixture::thumbnailPanel() {
  return &mThumbnailPanel;
}

int BridgeTestFixture::thumbnailRequestCount() const {
  return mThumbnailRequestCount;
}

int BridgeTestFixture::requestedThumbnailCount() const {
  return mRequestedThumbnailCount;
}

int BridgeTestFixture::lastActivatedThumbnail() const {
  return mLastActivatedThumbnail;
}

int BridgeTestFixture::lastPinRequest() const { return mLastPinRequest; }

int BridgeTestFixture::lastPreviewSizeRequest() const {
  return mLastPreviewSizeRequest;
}

int BridgeTestFixture::masonryWindowMargin() {
  return MasonryTilesModel::kWindowMargin;
}

void BridgeTestFixture::setFolderViewActive(bool active) {
  mFolderView.setActive(active);
  mWindowShell.setFolderViewActive(active);
  mOverlays.setFolderViewActive(active);
  mContextMenu.setFolderViewActive(active);
  mCrop.setFolderViewActive(active);
}

void BridgeTestFixture::setFullscreen(bool fullscreen) {
  mFolderView.setFullscreen(fullscreen);
  mWindowShell.setFullscreen(fullscreen);
  mOverlays.setFullscreen(fullscreen);
  mThumbnailPanel.setFullscreen(fullscreen);
}

void BridgeTestFixture::setConfiguredBackgroundOpacity(qreal opacity) {
  mWindowShell.setConfiguredBackgroundOpacity(opacity);
}

void BridgeTestFixture::setOpaqueFullscreenBackground(bool opaqueFullscreen) {
  mWindowShell.setOpaqueFullscreenBackground(opaqueFullscreen);
}

void BridgeTestFixture::setTranslucentWindow(bool translucent) {
  mWindowShell.setTranslucentWindow(translucent);
}

bool BridgeTestFixture::dropExternalFile(QQuickWindow *window, QPointF position,
                                         const QUrl &url) {
  return dropExternalUrls(window, position, {url});
}

bool BridgeTestFixture::dragEnterExternalUrls(QQuickWindow *window, QPointF position,
                                              const QList<QUrl> &urls, int modifiers) {
  if (!window) {
    qWarning() << "Fixture.dragEnterExternalUrls() needs a window";
    return false;
  }
  QMimeData mimeData;
  mimeData.setUrls(urls);
  constexpr Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction | Qt::LinkAction;
  QDragEnterEvent enter(position.toPoint(), actions, &mimeData, Qt::LeftButton,
                        Qt::KeyboardModifiers::fromInt(modifiers));
  QCoreApplication::sendEvent(window, &enter);
  return enter.isAccepted();
}

bool BridgeTestFixture::dragMoveExternalUrls(QQuickWindow *window, QPointF position,
                                             const QList<QUrl> &urls, int modifiers) {
  if (!window) {
    qWarning() << "Fixture.dragMoveExternalUrls() needs a window";
    return false;
  }
  QMimeData mimeData;
  mimeData.setUrls(urls);
  constexpr Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction | Qt::LinkAction;
  QDragMoveEvent move(position.toPoint(), actions, &mimeData, Qt::LeftButton,
                      Qt::KeyboardModifiers::fromInt(modifiers));
  QCoreApplication::sendEvent(window, &move);
  return move.isAccepted();
}

void BridgeTestFixture::dragLeaveExternal(QQuickWindow *window) {
  if (!window)
    return;
  QDragLeaveEvent leave;
  QCoreApplication::sendEvent(window, &leave);
}

bool BridgeTestFixture::dropExternalUrls(QQuickWindow *window, QPointF position,
                                         const QList<QUrl> &urls, int modifiers) {
  if (!window) {
    qWarning() << "BridgeTestFixture: dropExternalUrls() needs a window";
    return false;
  }
  QMimeData mimeData;
  mimeData.setUrls(urls);
  constexpr Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction | Qt::LinkAction;
  const auto mods = Qt::KeyboardModifiers::fromInt(modifiers);
  QDragEnterEvent enter(position.toPoint(), actions, &mimeData, Qt::LeftButton, mods);
  QCoreApplication::sendEvent(window, &enter);
  if (!enter.isAccepted())
    return false;
  QDropEvent drop(position, actions, &mimeData, Qt::LeftButton, mods);
  QCoreApplication::sendEvent(window, &drop);
  return drop.isAccepted();
}

//------------------------------------------------------------------------------
void BridgeTestFixture::switchTheme() {
  mDark = !mDark;
  mThemeBridge.apply(testTheme(mDark));
}

void BridgeTestFixture::applyThemeVariant(int schemeId, const QColor &customAccent) {
  ColorScheme scheme = ThemeStore::colorScheme(static_cast<ColorSchemes>(schemeId));
  if (customAccent.isValid())
    scheme.accent = customAccent;
  mDark = schemeId != COLORS_LIGHT;
  mThemeBridge.apply(buildThemeSnapshot(scheme, QGuiApplication::font(), kIconFontFamily));
}

void BridgeTestFixture::setShortcut(const QString &action,
                                    const QString &shortcut) {
  mDispatcher.setShortcut(action, shortcut);
  mContextMenu.refreshShortcuts();
}

void BridgeTestFixture::showTestImage(int width, int height) {
  QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
  image.fill(QColor::fromRgba(kTestImageColor));
  // Showing the same path again would keep the view (rotation handling).
  mViewport.closeImage();
  mViewport.showImage(std::make_shared<const QImage>(std::move(image)),
                      kTestImagePath);
  mOverlays.setDocumentDisplayed(true);
  mContextMenu.setImageDisplayed(true);
}

void BridgeTestFixture::closeTestImage() {
  mViewport.closeImage();
  mOverlays.setDocumentDisplayed(false);
  mContextMenu.setImageDisplayed(false);
}

ContextMenuModel *BridgeTestFixture::contextMenu() { return &mContextMenu; }

CropController *BridgeTestFixture::crop() { return &mCrop; }

QString BridgeTestFixture::lastCropRequest() const { return mLastCropRequest; }

int BridgeTestFixture::scriptSettingsRequests() const { return mScriptSettingsRequests; }

void BridgeTestFixture::showContextMenu(const QStringList &scripts, bool casFilter) {
  mContextMenu.setScripts(scripts);
  mContextMenu.setImageDisplayed(mViewport.hasImage());
  mContextMenu.setCasFilterActive(casFilter);
  mContextMenu.show();
}

void BridgeTestFixture::closeContextMenu() { mContextMenu.close(); }

void BridgeTestFixture::toggleCrop(QSize screenSize) {
  mCrop.setScreenSize(screenSize);
  mCrop.toggle();
}

void BridgeTestFixture::clearCropRequest() { mLastCropRequest.clear(); }

//------------------------------------------------------------------------------
void BridgeTestFixture::connectDialogs() {
  connect(mDialogs.confirmation(), &DialogSession::finished, this, [this]() {
    mLastDialogAnswer =
        u"confirm:%1"_s.arg(mDialogs.confirmation()->result().accepted ? 1 : 0);
  });
  connect(mDialogs.fileReplace(), &DialogSession::finished, this, [this]() {
    const FileReplaceDecision decision = mDialogs.fileReplace()->result();
    mLastDialogAnswer = u"replace:%1:%2:%3"_s
                            .arg(static_cast<int>(decision.action))
                            .arg(decision.applyToAll ? 1 : 0)
                            .arg(decision.customFileName);
  });
  connect(mDialogs.resize(), &DialogSession::finished, this, [this]() {
    const std::optional<ResizeRequest> request = mDialogs.resize()->result();
    mLastDialogAnswer =
        request ? u"resize:%1x%2:%3:%4:%5"_s.arg(request->size.width())
                      .arg(request->size.height())
                      .arg(static_cast<int>(request->filter))
                      .arg(request->useUpscayl ? 1 : 0)
                      .arg(request->upscaylModel)
                : u"resize:none"_s;
  });
  connect(mDialogs.batchConverter(), &DialogSession::finished, this, [this]() {
    mLastDialogAnswer =
        u"batch:%1"_s.arg(mDialogs.batchConverter()->result().conversionStarted ? 1 : 0);
  });
  connect(mDialogs.print(), &DialogSession::finished, this, [this]() {
    const std::optional<PrintPreferences> preferences = mDialogs.print()->preferencesToStore();
    mLastDialogAnswer = u"print:%1"_s.arg(preferences && preferences->pdfDefault ? 1 : 0);
  });
  connect(mDialogs.textInput(), &DialogSession::finished, this, [this]() {
    const TextInputResult result = mDialogs.textInput()->result();
    mLastDialogAnswer = u"text:%1:%2"_s.arg(result.accepted ? 1 : 0).arg(result.text);
  });
}

DialogCoordinator *BridgeTestFixture::dialogs() { return &mDialogs; }

//------------------------------------------------------------------------------
SettingsDialogController *BridgeTestFixture::settingsDialog() { return &mSettingsDialog; }

int BridgeTestFixture::settingsApplyCount() const { return mSettingsValues.applyCount; }

QString BridgeTestFixture::appliedShortcuts() const {
  QStringList entries;
  for (const ShortcutEntry &entry : mSettingsValues.appliedShortcuts)
    entries << entry.action + u'=' + entry.shortcut;
  return entries.join(u';');
}

QStringList BridgeTestFixture::storedScripts() const { return mShortcutScripts.scripts.keys(); }

int BridgeTestFixture::previewedThemeMode() const { return mSettingsValues.previewedThemeMode; }

int BridgeTestFixture::cacheClearCount() const { return mSettingsValues.cacheClearCount; }

bool BridgeTestFixture::isDark() const { return mDark; }

void BridgeTestFixture::openSettings(int page) {
  mSettingsDialog.show(static_cast<SettingsEditorModel::Page>(page));
}

void BridgeTestFixture::closeSettings() {
  mSettingsEditor.shortcutEditor()->reject();
  mSettingsEditor.scriptEditor()->reject();
  mSettingsDialog.dismiss();
}

QVariant BridgeTestFixture::storedSetting(const QString &page, const QString &field) const {
  SettingsValues values = mSettingsValues.stored;
  const auto [metaObject, gadget] = settingsPage(values, page);
  const QMetaProperty property = settingsField(metaObject, field);
  if (!property.isValid()) {
    qWarning() << "Fixture.storedSetting: no field" << field << "on page" << page;
    return {};
  }
  return property.readOnGadget(gadget);
}

void BridgeTestFixture::setStoredSetting(const QString &page, const QString &field,
                                         const QVariant &value) {
  const auto [metaObject, gadget] = settingsPage(mSettingsValues.stored, page);
  const QMetaProperty property = settingsField(metaObject, field);
  if (!property.isValid() || !property.writeOnGadget(gadget, value))
    qWarning() << "Fixture.setStoredSetting: cannot set" << field << "on page" << page;
}

void BridgeTestFixture::resetSettingsStores() {
  mSettingsValues = FakeSettingsValueStore();
  mSettingsValues.stored = testSettingsValues();
  mSettingsValues.environmentValues = {.upscaylModels = {u"modelA"_s, u"modelB"_s},
                                       .defaultUpscaylModel = u"modelA"_s,
                                       .defaultZoomLevels = u"0.25,0.5,1,2,4"_s};
  mSettingsValues.cacheBytes = kTestCacheBytes;
  mShortcutScripts = FakeShortcutScriptStore();
  mShortcutScripts.actions = {u"nextImage"_s, u"prevImage"_s, u"zoomIn"_s};
  mShortcutScripts.live = {{.action = u"nextImage"_s, .shortcut = u"Right"_s},
                           {.action = u"prevImage"_s, .shortcut = u"Left"_s}};
  mShortcutScripts.defaults = {{.action = u"zoomIn"_s, .shortcut = u"+"_s}};
  mShortcutScripts.scripts = {{u"gimp"_s, {.command = u"gimp %file%"_s, .blocking = false}}};
}

QString BridgeTestFixture::lastDialogAnswer() const { return mLastDialogAnswer; }

bool BridgeTestFixture::requestConfirmation(const QString &title, const QString &message) {
  return mDialogs.confirmation()->start({.title = title, .message = message});
}

bool BridgeTestFixture::requestFileReplace(const QString &source, const QString &destination,
                                           int mode, bool multiple) {
  const QString existingName = QFileInfo(destination).fileName();
  const auto existsFn = [existingName](const QString &candidate) {
    return !existingName.isEmpty() &&
           candidate.compare(existingName, Qt::CaseInsensitive) == 0;
  };
  const auto replaceMode = static_cast<FileReplaceMode>(mode);
  const TargetEntryKind entryKind =
      replaceMode == DIR_TO_FILE ? TargetEntryKind::Directory : TargetEntryKind::File;
  const QString suggested =
      replaceMode == DIR_TO_DIR
          ? QString()
          : uniqueFileNameWithCheck(QFileInfo(source).fileName(), existsFn, entryKind);
  return mDialogs.fileReplace()->start({.sourcePath = source,
                                        .targetPath = destination,
                                        .mode = replaceMode,
                                        .multiple = multiple,
                                        .suggestedFileName = suggested,
                                        .targetNameExists = existsFn});
}

bool BridgeTestFixture::requestResize(QSize originalSize, QSize desktopSize,
                                      const QStringList &upscaylModels, bool useUpscayl) {
  return mDialogs.resize()->start({.originalSize = originalSize,
                                   .desktopSize = desktopSize,
                                   .upscaylModels = upscaylModels,
                                   .useUpscayl = useUpscayl,
                                   .upscaylModel = {}});
}

bool BridgeTestFixture::requestText(const QString &title, const QString &label,
                                    const QString &initialText) {
  return mDialogs.textInput()->start(
      {.title = title, .label = label, .initialText = initialText});
}

bool BridgeTestFixture::requestBatchConversion(const QStringList &paths,
                                               const QStringList &upscaylModels,
                                               bool useUpscayl) {
  constexpr QSize kOriginalSize(1000, 500);
  constexpr int kQuality = 90;
  QList<BatchListEntry> files;
  for (const QString &path : paths)
    files.append({.path = path, .checked = true});
  return mDialogs.batchConverter()->start(
      {.files = files,
       .defaultOutputDirectory = {},
       .originalSize = kOriginalSize,
       .saveQualities = {.jpeg = kQuality, .png = 3, .modern = kQuality},
       .upscaylModels = upscaylModels,
       .useUpscayl = useUpscayl,
       .upscaylModel = {},
       .devicePixelRatio = 1.0},
      mBatchService);
}

int BridgeTestFixture::batchStartCount() const { return mBatchService.startCount; }

int BridgeTestFixture::batchCancelCount() const { return mBatchService.cancelCount; }

void BridgeTestFixture::reportBatchProgress(int index, int state, const QString &details) {
  mBatchService.reportProgress(index, static_cast<BatchItemState>(state), details);
}

void BridgeTestFixture::finishBatch(int succeeded, int failed, int total) {
  mBatchService.reportFinished(succeeded, failed, total);
}

void BridgeTestFixture::cancelBatch(int succeeded, int failed, int total) {
  mBatchService.reportCancelled(succeeded, failed, total);
}

bool BridgeTestFixture::requestPrint(const QStringList &printers) {
  constexpr QSize kImageSize(400, 200);
  QImage image(kImageSize, QImage::Format_RGB32);
  image.fill(Qt::red);
  return mDialogs.print()->start(
      {.image = std::make_shared<const QImage>(std::move(image)),
       .pdfOutputPath = {},
       .printers = printers,
       .defaultPrinter = printers.isEmpty() ? QString() : printers.first(),
       .preferences = {},
       .devicePixelRatio = 1.0});
}

void BridgeTestFixture::clearDialogAnswer() { mLastDialogAnswer.clear(); }

void BridgeTestFixture::abandonDialogs() {
  mDialogs.confirmation()->abandon();
  mDialogs.fileReplace()->abandon();
  mDialogs.resize()->abandon();
  mDialogs.savePath()->abandon();
  mDialogs.textInput()->abandon();
  mDialogs.batchConverter()->abandon();
  mDialogs.print()->abandon();
}

void BridgeTestFixture::sendKey(QQuickWindow *window, int key) {
  if (!window) {
    qWarning() << "Fixture.sendKey: no window";
    return;
  }
  QTest::keyClick(window, static_cast<Qt::Key>(key));
}

void BridgeTestFixture::sendText(QQuickWindow *window, const QString &text) {
  if (!window) {
    qWarning() << "Fixture.sendText: no window";
    return;
  }
  for (const QChar character : text)
    QTest::keyClick(window, character.toLatin1());
}

QString BridgeTestFixture::artifactPath(const QString &fileName) const {
  return QDir(QCoreApplication::applicationDirPath()).filePath(fileName);
}

void BridgeTestFixture::clearInputLog() {
  mDispatcher.lastInvoked.clear();
  mDispatcher.lastKey = 0;
  mDispatcher.lastModifiers = 0;
  mDispatcher.lastWheelAngleDelta = QPoint();
  mDispatcher.mouseEventTypes.clear();
  mDispatcher.mouseButtons.clear();
}

//------------------------------------------------------------------------------
void BridgeTestFixture::configureThumbnailPanel(bool pinned, int position,
                                                bool extended, int previewsSize) {
  mSettings.panel.enabled = true;
  mSettings.panel.pinned = pinned;
  mSettings.panel.position = static_cast<SettingsEnums::PanelPosition>(position);
  mSettings.panel.style = extended ? SettingsEnums::PanelStyle::Extended
                                   : SettingsEnums::PanelStyle::Simple;
  mSettings.panel.previewsSize = previewsSize >= 0 ? previewsSize : kTestPreviewsSize;
  mSettings.panel.hideDelayMs = kTestPanelHideDelayMs;
  mThumbnailPanel.applySettings(mSettings);
  mLastPinRequest = -1;
  mLastPreviewSizeRequest = -1;
}

void BridgeTestFixture::setPanelMasonry(bool enabled) {
  mSettings.panel.masonry = enabled;
  mThumbnailPanel.applySettings(mSettings);
}

void BridgeTestFixture::setPanelPreviewsSize(int size) {
  mSettings.panel.previewsSize = size;
  mThumbnailPanel.applySettings(mSettings);
}

void BridgeTestFixture::allowThumbnailPanelCreation() {
  mThumbnailPanel.allowCreation();
}

void BridgeTestFixture::setPanelWindowSize(int width, int height) {
  mThumbnailPanel.setWindowSize(QSizeF(width, height));
}

void BridgeTestFixture::populateThumbnails(int count) {
  mUnansweredThumbnails.clear();
  mThumbnailRequestCount = 0;
  mRequestedThumbnailCount = 0;
  mLastActivatedThumbnail = -1;
  mThumbnails.populate(count);
}

void BridgeTestFixture::selectThumbnail(int index) {
  mThumbnails.select(index);
  mThumbnails.focusOn(index);
}

int BridgeTestFixture::deliverRequestedThumbnails() {
  const QList<ThumbnailItemRequest> requests = std::exchange(mUnansweredThumbnails, {});
  for (const ThumbnailItemRequest &req : requests) {
    QImage image(kTestThumbnailWidth, kTestThumbnailHeight,
                 QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor::fromHsv((req.index * kHueStride) % kHueSteps, kThumbnailSaturation,
                                   kThumbnailValue));
    mThumbnails.setThumbnail(
        req.index,
        ThumbnailEntry{.handle = {.image = image, .sourceSize = kTestSourceSize},
                       .name = u"item %1"_s.arg(req.index),
                       .info = u"%1 x %2"_s.arg(kTestThumbnailWidth).arg(kTestThumbnailHeight),
                       .targetSize = req.targetSize});
  }
  return static_cast<int>(requests.count());
}

//------------------------------------------------------------------------------
// Folder view

// The requests go where QuickFolderViewActions sends them in the
// application; here they are recorded.
void BridgeTestFixture::connectFolderView() {
  mFolderGrid.setLabelFont(mThemeBridge.fonts().body);
  connect(&mFolderThumbnails, &ThumbnailListModel::thumbnailsNeeded, this,
          [this](const QList<ThumbnailItemRequest> &requests) {
            ++mFolderThumbnailRequestCount;
            mUnansweredFolderThumbnails.append(requests);
          });
  connect(&mFolderThumbnails, &ThumbnailListModel::thumbnailsCancelled, this,
          [this](const QList<ThumbnailItemRequest> &requests) {
            QSet<int> cancelled;
            cancelled.reserve(requests.count());
            for (const ThumbnailItemRequest &req : requests)
              cancelled.insert(req.index);
            mUnansweredFolderThumbnails.removeIf(
                [&cancelled](const ThumbnailItemRequest &req) {
                  return cancelled.contains(req.index);
                });
          });
  connect(&mFolderThumbnails, &ThumbnailListModel::activated, this,
          [this](int index) { mLastFolderRequest = u"activated:%1"_s.arg(index); });
  connect(&mFolderView, &FolderViewController::folderTreeRequested, this, [this]() {
    mFolderTree = std::make_unique<QFileSystemModel>();
    mFolderTree->setFilter(QDir::NoDotAndDotDot | QDir::AllDirs);
    mFolderTree->setRootPath(QString());
    mFolderView.setFolderTree(mFolderTree.get());
  });
  connect(&mFolderView, &FolderViewController::sortingSelected, this,
          [this](SettingsEnums::SortingMode mode) {
            mLastFolderRequest = u"sorting:%1"_s.arg(static_cast<int>(mode));
          });
  connect(&mFolderView, &FolderViewController::folderSortingSelected, this,
          [this](SettingsEnums::SortingMode mode) {
            mLastFolderRequest = u"folderSorting:%1"_s.arg(static_cast<int>(mode));
          });
  connect(&mFolderView, &FolderViewController::nameFilterSelected, this,
          [this](const QString &text) { mLastFolderRequest = u"nameFilter:"_s + text; });
  connect(&mFolderView, &FolderViewController::formatFilterSelected, this,
          [this](const QStringList &extensions) {
            mLastFolderRequest = u"formats:"_s + extensions.join(u',');
          });
  connect(&mFolderView, &FolderViewController::directorySelected, this,
          [this](const QString &path) { mLastFolderRequest = u"directory:"_s + path; });
  connect(&mFolderView, &FolderViewController::openDirectoryInNewTabRequested, this,
          [this](const QString &path, bool appendToEnd, int insertIndex) {
            mLastFolderRequest = u"openInNewTab:"_s + path;
            if (!mFolderTabManager)
              return;
            if (insertIndex >= 0) {
              mFolderTabManager->openPathInNewTabAt(path, insertIndex);
              return;
            }
            mFolderTabManager->openPathInNewTab(
                path, appendToEnd ? TabManager::TabInsertPosition::AtEnd
                                  : TabManager::TabInsertPosition::AfterActive);
          });
  connect(&mFolderGrid, &FolderGridController::contextMenuRequested, this,
          [this]() { mLastFolderRequest = u"contextMenu"_s; });
  connect(&mFolderGrid, &FolderGridController::batchConversionRequested, this,
          [this]() { mLastFolderRequest = u"batch"_s; });
  connect(&mFolderGrid, &FolderGridController::openSelectedRequested, this,
          [this]() { mLastFolderRequest = u"openSelected"_s; });
  connect(&mFolderGrid, &FolderGridController::openDirectoryInNewTabRequested, this,
          [this](int index) {
            mLastFolderRequest = u"openInNewTab:%1"_s.arg(index);
            if (mFolderTabManager && mTempTabDir) {
              const QString target = mTempTabDir->filePath(u"sub_%1"_s.arg(index));
              QDir().mkpath(target);
              mFolderTabManager->openPathInNewTab(target);
            }
          });
  connect(&mFolderGrid, &FolderGridController::urlsDropped, this,
          [this](const QList<QUrl> &, QObject *, int index, Qt::DropAction action) {
            mLastFolderRequest = u"drop:%1:%2"_s.arg(index).arg(static_cast<int>(action));
          });
  connect(&mFolderView, &FolderViewController::copyUrlsRequested, this,
          [this](const QList<QString> &paths, const QString &dest) {
            mLastFolderRequest = u"copyUrls:%1:%2"_s.arg(paths.size()).arg(dest);
          });
  connect(&mFolderView, &FolderViewController::moveUrlsRequested, this,
          [this](const QList<QString> &paths, const QString &dest) {
            mLastFolderRequest = u"moveUrls:%1:%2"_s.arg(paths.size()).arg(dest);
          });
}

FolderViewController *BridgeTestFixture::folderView() {
  return &mFolderView;
}

TabManager *BridgeTestFixture::folderTabManager() {
  return mFolderTabManager.get();
}

QString BridgeTestFixture::lastFolderRequest() const {
  return mLastFolderRequest;
}

int BridgeTestFixture::folderThumbnailRequestCount() const {
  return mFolderThumbnailRequestCount;
}

void BridgeTestFixture::populateFolder(int count, int dirCount, const QString &path) {
  mUnansweredFolderThumbnails.clear();
  mFolderThumbnailRequestCount = 0;
  mLastFolderRequest.clear();
  mFolderThumbnails.populate(count);
  mFolderThumbnails.setDirCount(dirCount);
  mFolderView.setDirectoryPath(path);
}

void BridgeTestFixture::setFolderVideoItems(const QList<int> &indices) {
  mFolderThumbnails.setVideoItems(indices);
}

void BridgeTestFixture::setFolderHasImages(bool hasImages) {
  mFolderView.setHasImages(hasImages);
}

void BridgeTestFixture::deliverFolderVideoUnavailable(int index) {
  const QSize target = mFolderThumbnails.requestConfig().targetSizeFor(
      index, mFolderThumbnails.dirCount());
  mFolderThumbnails.setThumbnailUnavailable(index, target);
}

int BridgeTestFixture::deliverFolderThumbnails() {
  return deliverFolderThumbnailsUpTo(static_cast<int>(mUnansweredFolderThumbnails.count()));
}

int BridgeTestFixture::deliverFolderThumbnailsUpTo(int maxCount) {
  if (maxCount <= 0 || mUnansweredFolderThumbnails.isEmpty())
    return 0;
  const int count = std::min(maxCount, static_cast<int>(mUnansweredFolderThumbnails.count()));
  const QList<ThumbnailItemRequest> requests = mUnansweredFolderThumbnails.mid(0, count);
  mUnansweredFolderThumbnails.remove(0, count);
  for (const ThumbnailItemRequest &req : requests) {
    QImage image(kTestThumbnailWidth, kTestThumbnailHeight, QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor::fromHsv((req.index * kHueStride) % kHueSteps, kThumbnailSaturation,
                               kThumbnailValue));
    mFolderThumbnails.setThumbnail(
        req.index,
        ThumbnailEntry{.handle = {.image = image, .sourceSize = kTestSourceSize},
                       .name = u"file %1"_s.arg(req.index),
                       .info = u"%1 x %2"_s.arg(kTestThumbnailWidth).arg(kTestThumbnailHeight),
                       .targetSize = req.targetSize});
  }
  return static_cast<int>(requests.count());
}

void BridgeTestFixture::clearFolderRequest() {
  mLastFolderRequest.clear();
}

void BridgeTestFixture::focusNameFilter() {
  mFolderView.focusNameFilter();
}

void BridgeTestFixture::selectLastFolderItem() {
  mFolderGrid.selectLast();
}

void BridgeTestFixture::selectFolderItem(int index) {
  mFolderThumbnails.select(index);
  mFolderThumbnails.focusOn(index);
}

void BridgeTestFixture::selectFolderItems(const QList<int> &indices) {
  mFolderThumbnails.select(indices);
}

void BridgeTestFixture::setFolderScrollOptions(bool smoothScroll, bool unloadThumbnails) {
  mSettings.viewer.smoothScroll = smoothScroll;
  mSettings.panel.unloadThumbnails = unloadThumbnails;
  mFolderView.applySettings(mSettings);
}

void BridgeTestFixture::setFolderExitButtonVisible(bool visible) {
  mSettings.folderView.standbyMode = visible;
  mFolderView.applySettings(mSettings);
}

void BridgeTestFixture::setFolderDropAction(int action) {
  mSettings.folderView.dropAction = static_cast<SettingsEnums::FolderDropAction>(action);
  mFolderView.applySettings(mSettings);
}

TabManager *BridgeTestFixture::resetFolderTabManager(bool hideWhenSingleTab) {
  mFolderView.setTabManager(nullptr);
  mTempTabDir = std::make_unique<QTemporaryDir>();
  const QString homePath = mTempTabDir->filePath(u"Home"_s);
  QDir().mkpath(homePath);
  mFolderTabManager = std::make_unique<TabManager>(homePath, hideWhenSingleTab, this);
  connect(mFolderTabManager.get(), &TabManager::tabLoadRequested, this,
          [this](quint64, const TabState &tab) {
            const QFileInfo info(tab.path);
            if (!info.exists() || !info.isDir()) {
              mFolderTabManager->setTabError(
                  tab.id, true,
                  tr("Could not load folder: %1").arg(nativeTabPath(tab.path)));
            } else {
              mFolderTabManager->setTabError(tab.id, false, {});
            }
          });
  mFolderTabManager->initializeWithPath(homePath);
  mFolderView.setTabManager(mFolderTabManager.get());
  emit folderTabManagerChanged();
  return mFolderTabManager.get();
}

void BridgeTestFixture::clearFolderTabManager() {
  mFolderView.setTabManager(nullptr);
  mFolderTabManager.reset();
  mTempTabDir.reset();
  emit folderTabManagerChanged();
}

QString BridgeTestFixture::createTempFolder(const QString &relativePath) {
  if (!mTempTabDir)
    mTempTabDir = std::make_unique<QTemporaryDir>();
  const QString fullPath = mTempTabDir->filePath(relativePath);
  QDir().mkpath(fullPath);
  return normalizeTabPath(fullPath);
}

QString BridgeTestFixture::createTempFile(const QString &relativePath) {
  if (!mTempTabDir)
    mTempTabDir = std::make_unique<QTemporaryDir>();
  const QString fullPath = mTempTabDir->filePath(relativePath);
  QDir().mkpath(QFileInfo(fullPath).absolutePath());
  QFile file(fullPath);
  if (file.open(QIODevice::WriteOnly))
    file.write("test");
  return normalizeTabPath(fullPath);
}

bool BridgeTestFixture::removeTempFolder(const QString &relativePath) {
  if (!mTempTabDir)
    return false;
  return QDir(mTempTabDir->filePath(relativePath)).removeRecursively();
}

void BridgeTestFixture::panelPointerMoved(QPointF position, int buttons) {
  mThumbnailPanel.pointerMoved(position, Qt::MouseButtons::fromInt(buttons));
}

//------------------------------------------------------------------------------
void BridgeTestFixture::toggleCopy() { mOverlays.toggleCopy(); }

void BridgeTestFixture::toggleMove() { mOverlays.toggleMove(); }

void BridgeTestFixture::toggleImageInfo() { mOverlays.toggleImageInfo(); }

void BridgeTestFixture::toggleRename(const QString &currentName) {
  mOverlays.toggleRename(currentName);
}

void BridgeTestFixture::toggleColorAdjustments() {
  mOverlays.toggleColorAdjustments();
}

void BridgeTestFixture::toggleCasSettings() { mOverlays.toggleCasSettings(); }

void BridgeTestFixture::setSaveConfirmVisible(bool visible) {
  mOverlays.setSaveConfirmVisible(visible);
}

void BridgeTestFixture::setInfoBarFullscreen(bool enabled) {
  mSettings.overlays.infoBarFullscreen = enabled;
  mOverlays.applySettings(mSettings);
}

void BridgeTestFixture::setInfoBarFileName(const QString &fileName) {
  ShellFileInfo info;
  if (!fileName.isEmpty()) {
    info.index = 0;
    info.fileCount = 1;
    info.fileName = fileName;
    info.imageSize = QSize(1920, 1080);
    info.fileSize = 1024 * 1024;
    info.format = u"png"_s;
    info.colorProfile = u"sRGB"_s;
  }
  mOverlays.setFileInfo(info);
}

void BridgeTestFixture::showMessage(const QString &text) {
  mOverlays.messages()->showMessage(text);
}

void BridgeTestFixture::showActionMessage(const QString &text,
                                          const QString &actionLabel,
                                          const QString &actionId) {
  mOverlays.messages()->showNotification(
      {text, NotificationKind::Success, std::nullopt, actionLabel, actionId});
}

void BridgeTestFixture::setMetadataEntries(int count) {
  MetadataEntries entries;
  for (int i = 0; i < count; ++i)
    entries.append({u"Name %1"_s.arg(i), u"Value %1"_s.arg(i)});
  mOverlays.setMetadata(entries);
}

void BridgeTestFixture::pointerMoved(QPointF position) {
  mOverlays.pointerMoved(position, true);
}

void BridgeTestFixture::closeOverlays() {
  for (OverlayState *state :
       {mOverlays.imageInfo(), mOverlays.saveConfirm(), mOverlays.copy(),
        mOverlays.rename(), mOverlays.colorAdjustments(), mOverlays.casSettings()})
    state->close();
  mOverlays.pageOverview()->closeOverview();
  mOverlays.messages()->hideNotifications();
  mLastFileRequest.clear();
}
