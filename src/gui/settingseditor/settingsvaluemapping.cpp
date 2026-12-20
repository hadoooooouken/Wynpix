#include "settingsvaluemapping.h"

#include "components/settingseditor/settingsscales.h"
#include "settings.h"

// The dialog's ranges are the limits of Settings.
static_assert(SettingsScales::kMinThumbnailerThreads == Settings::MinThumbnailerThreads);
static_assert(SettingsScales::kMaxThumbnailerThreads == Settings::MaxThumbnailerThreads);
static_assert(SettingsScales::kMinPanelHideDelayMs == Settings::MinPanelHideDelayMs);
static_assert(SettingsScales::kMaxPanelHideDelayMs == Settings::MaxPanelHideDelayMs);
static_assert(SettingsScales::kPanelHideDelayStepMs == Settings::PanelHideDelayStepMs);
static_assert(SettingsScales::kMinThumbnailResolution == Settings::MinThumbnailResolution);
static_assert(SettingsScales::kMaxThumbnailResolution == Settings::MaxThumbnailResolution);
static_assert(SettingsScales::kThumbnailResolutionStep == Settings::ThumbnailResolutionStep);
static_assert(SettingsScales::kMinPanelSizePixels == Settings::MinPanelPreviewsSize);
static_assert(SettingsScales::kMaxPanelSizePixels == Settings::MaxPanelPreviewsSize);

namespace {
using namespace SettingsScales;

ColorScheme schemeWithAccent(const ColorScheme &scheme, const QColor &accent) {
    BaseColorScheme base;
    base.accent = accent;
    base.background = scheme.background;
    base.background_fullscreen = scheme.background_fullscreen;
    base.text = scheme.text;
    base.icons = scheme.icons;
    base.folder_icons = scheme.folder_icons;
    base.thumbnail_folder_icons = scheme.thumbnail_folder_icons;
    base.widget = scheme.widget;
    base.widget_border = scheme.widget_border;
    base.folderview = scheme.folderview;
    base.folderview_topbar = scheme.folderview_topbar;
    base.thumbpanel = scheme.thumbpanel;
    base.scrollbar = scheme.scrollbar;
    base.overlay = scheme.overlay;
    base.overlay_text = scheme.overlay_text;
    base.status_pending = scheme.status_pending;
    base.status_error = scheme.status_error;
    base.status_processing = scheme.status_processing;
    base.status_success = scheme.status_success;
    base.danger = scheme.danger;
    base.trash = scheme.trash;
    base.tid = scheme.tid;
    return ColorScheme(base);
}
} // namespace

//------------------------------------------------------------------------------
SettingsValueMapping::SettingsValueMapping(Settings &settings) : mSettings(settings) {}

SettingsValues SettingsValueMapping::load() const {
    Settings &s = mSettings;
    SettingsValues v;

    GeneralSettings &general = v.general;
    general.language = s.language();
    general.fullscreenMode = s.fullscreenMode();
    general.showTaskbarInFullscreen = s.showTaskbarInFullscreen();
    general.startInFolderView = s.defaultViewMode() == MODE_FOLDERVIEW;
    general.standbyMode = s.standbyMode();
    general.rememberLastFolder = s.rememberLastFolder();
    general.smoothScroll = s.enableSmoothScroll();
    general.autoResizeWindow = s.autoResizeWindow();
    general.autoResizeLimitStep = autoResizeLimitStep(s.autoResizeLimit());
    general.sortingMode = s.sortingMode();
    general.folderDropAction = s.folderDropAction();
    general.sortFolders = s.sortFolders();
    general.showHiddenFiles = s.showHiddenFiles();
    general.slideshowIntervalMs = s.slideshowInterval();
    general.loopSlideshow = s.loopSlideshow();
    general.hideTabBarWhenSingle = s.hideTabBarWhenSingle();
    general.openTabsInBackground = s.openTabsInBackground();

    ViewSettings &view = v.view;
    view.imageFitMode = s.imageFitMode();
    view.keepFitMode = s.keepFitMode();
    view.focusPoint = s.focusPointIn1to1Mode();
    view.transparencyGrid = s.transparencyGrid();
    view.expandImage = s.expandImage();
    view.expandLimit = s.expandLimit();
    view.smoothZoom = s.enableSmoothZoom();
    view.zoomIndicatorMode = s.zoomIndicatorMode();
    view.infoBarFullscreen = s.infoBarFullscreen();
    view.showAnimationControls = s.showAnimationControls();
    view.cursorAutohide = s.cursorAutohide();
    view.windowTitleExtendedInfo = s.windowTitleExtendedInfo();
    view.unlockMinZoom = s.unlockMinZoom();
    view.zoomStepPercent = zoomStepPercent(s.zoomStep());
    view.useFixedZoomLevels = s.useFixedZoomLevels();
    view.zoomLevels = s.zoomLevels();
    view.folderEndAction = s.folderEndAction();
    view.panelEnabled = s.panelEnabled();
    view.panelPinned = s.panelPinned();
    view.panelFullscreenOnly = s.panelFullscreenOnly();
    view.panelCenterSelection = s.panelCenterSelection();
    view.showSubfoldersInPanel = s.showSubfoldersInPanel();
    view.panelMasonry = s.panelMasonry();
    view.panelHideDelayMs = s.panelHideDelayMs();
    view.thumbPanelStyle = s.thumbPanelStyle();
    view.panelSizeStep = panelSizeStep(s.panelPreviewsSize());
    view.panelPosition = s.panelPosition();
    view.scalingFilter = s.scalingFilter();
    view.casSharpeningPercent = casPercent(s.casSharpening());
    view.casContrastPercent = casPercent(s.casContrast());
    view.colorManagementEnabled = s.colorManagementEnabled();
    view.monitorProfileType = s.monitorColorProfileType();
    view.monitorProfilePath = s.monitorColorProfilePath();
    view.hdrToneMappingEnabled = s.hdrToneMappingEnabled();
    view.hdrOperator = s.hdrToneMappingOperator();
    view.hdrTargetWhiteLevel = s.hdrTargetWhiteLevel();

    ThemeSettings &theme = v.theme;
    theme.themeMode = s.themeMode();
    theme.textRenderType = static_cast<int>(s.quickTextRenderType());
    theme.customAccent = s.hasCustomAccent();
    theme.accentColor = s.colorScheme().accent;
    theme.lastCustomAccent = s.lastCustomAccent();
    theme.backgroundOpacityPercent = opacityPercent(s.backgroundOpacity());
    theme.thumbnailOpacityPercent = opacityPercent(s.thumbnailOpacity());
    theme.useBlackBackground = s.useBlackBackground();
    theme.opaqueFullscreenBackground = s.opaqueFullscreenBackground();

    ControlsSettings &controls = v.controls;
    controls.clickableEdges = s.clickableEdges();
    controls.clickableEdgesVisible = s.clickableEdgesVisible();
    controls.imageScrolling = s.imageScrolling();
    controls.mouseScrollingSpeedStep = mouseScrollingSpeedStep(s.mouseScrollingSpeed());
    controls.trackpadDetection = s.trackpadDetection();

    AdvancedSettings &advanced = v.advanced;
    advanced.usePreloader = s.usePreloader();
    advanced.thumbnailerThreads = s.thumbnailerThreadCount();
    advanced.useThumbnailCache = s.useThumbnailCache();
    advanced.autoThumbnailResolution = s.autoThumbnailResolution();
    advanced.thumbnailResolution = s.thumbnailResolution();
    advanced.thumbnailCacheMaxSizeMB = s.thumbnailCacheMaxSizeMB();
    advanced.excludedCachePaths = s.excludedCachePaths();
    advanced.unloadThumbs = s.unloadThumbs();
    advanced.showSaveOverlay = s.showSaveOverlay();
    advanced.skipSaveOverlayForOrientationEdits =
        s.skipSaveOverlayForOrientationEdits();
    advanced.jpegQuality = s.JPEGSaveQuality();
    advanced.modernQuality = s.modernSaveQuality();
    advanced.pngCompression = s.pngSaveQuality();
    advanced.confirmTrash = s.confirmTrash();
    advanced.confirmDelete = s.confirmDelete();
    advanced.multiInstance = s.multiInstance();
    advanced.memoryLimitMB = s.memoryAllocationLimit();
    advanced.showVideoFiles = s.showVideoFiles();
    advanced.videoPlayerPath = s.videoPlayerPath();

    UpscaleSettings &upscale = v.upscale;
    upscale.useUpscayl = s.useUpscayl();
    upscale.model = s.upscaylModel();
    upscale.preloadUpscayl = s.preloadUpscayl();
    upscale.limitEnabled = s.upscaylLimitEnabled();
    upscale.limitPercent = s.upscaylLimitValue();
    return v;
}

void SettingsValueMapping::store(const SettingsValues &values) {
    storeGeneral(values.general);
    storeView(values.view);
    storeControls(values.controls);
    storeAdvanced(values.advanced);
    storeUpscale(values.upscale);
    storeTheme(values.theme);
}

void SettingsValueMapping::storeGeneral(const GeneralSettings &general) {
    Settings &s = mSettings;
    s.setLanguage(general.language);
    s.setFullscreenMode(general.fullscreenMode);
    s.setShowTaskbarInFullscreen(general.showTaskbarInFullscreen);
    s.setDefaultViewMode(general.startInFolderView ? MODE_FOLDERVIEW : MODE_DOCUMENT);
    s.setStandbyMode(general.standbyMode);
    s.setRememberLastFolder(general.rememberLastFolder);
    s.setEnableSmoothScroll(general.smoothScroll);
    s.setAutoResizeWindow(general.autoResizeWindow);
    s.setAutoResizeLimit(autoResizeLimitPercent(general.autoResizeLimitStep));
    s.setSortingMode(static_cast<SortingMode>(general.sortingMode));
    s.setFolderDropAction(static_cast<FolderDropAction>(general.folderDropAction));
    s.setSortFolders(general.sortFolders);
    s.setShowHiddenFiles(general.showHiddenFiles);
    s.setSlideshowInterval(general.slideshowIntervalMs);
    s.setLoopSlideshow(general.loopSlideshow);
    s.setHideTabBarWhenSingle(general.hideTabBarWhenSingle);
    s.setOpenTabsInBackground(general.openTabsInBackground);
}

void SettingsValueMapping::storeView(const ViewSettings &view) {
    Settings &s = mSettings;
    s.setImageFitMode(static_cast<ImageFitMode>(view.imageFitMode));
    s.setKeepFitMode(view.keepFitMode);
    s.setFocusPointIn1to1Mode(static_cast<ImageFocusPoint>(view.focusPoint));
    s.setTransparencyGrid(view.transparencyGrid);
    s.setExpandImage(view.expandImage);
    s.setExpandLimit(view.expandLimit);
    s.setEnableSmoothZoom(view.smoothZoom);
    s.setZoomIndicatorMode(static_cast<ZoomIndicatorMode>(view.zoomIndicatorMode));
    s.setInfoBarFullscreen(view.infoBarFullscreen);
    s.setShowAnimationControls(view.showAnimationControls);
    s.setCursorAutohide(view.cursorAutohide);
    s.setWindowTitleExtendedInfo(view.windowTitleExtendedInfo);
    s.setUnlockMinZoom(view.unlockMinZoom);
    s.setZoomStep(zoomStep(view.zoomStepPercent));
    s.setUseFixedZoomLevels(view.useFixedZoomLevels);
    s.setZoomLevels(view.zoomLevels);
    s.setFolderEndAction(static_cast<FolderEndAction>(view.folderEndAction));
    s.setPanelEnabled(view.panelEnabled);
    s.setPanelPinned(view.panelPinned);
    s.setPanelFullscreenOnly(view.panelFullscreenOnly);
    s.setPanelCenterSelection(view.panelCenterSelection);
    s.setShowSubfoldersInPanel(view.showSubfoldersInPanel);
    s.setPanelMasonry(view.panelMasonry);
    s.setPanelHideDelayMs(view.panelHideDelayMs);
    s.setThumbPanelStyle(static_cast<ThumbPanelStyle>(view.thumbPanelStyle));
    s.setPanelPreviewsSize(panelSizePixels(view.panelSizeStep));
    s.setPanelPosition(static_cast<PanelPosition>(view.panelPosition));
    s.setScalingFilter(static_cast<ScalingFilter>(view.scalingFilter));
    s.setCasSharpening(casValue(view.casSharpeningPercent));
    s.setCasContrast(casValue(view.casContrastPercent));
    s.setColorManagementEnabled(view.colorManagementEnabled);
    s.setMonitorColorProfileType(view.monitorProfileType);
    s.setMonitorColorProfilePath(view.monitorProfilePath);
    s.setHdrToneMappingEnabled(view.hdrToneMappingEnabled);
    s.setHdrToneMappingOperator(view.hdrOperator);
    s.setHdrTargetWhiteLevel(view.hdrTargetWhiteLevel);
}

void SettingsValueMapping::storeTheme(const ThemeSettings &theme) {
    Settings &s = mSettings;
    s.setBackgroundOpacity(opacity(theme.backgroundOpacityPercent));
    s.setThemeMode(static_cast<ThemeMode>(theme.themeMode));
    s.setQuickTextRenderType(static_cast<QuickTextRenderType>(theme.textRenderType));
    s.setThumbnailOpacity(opacity(theme.thumbnailOpacityPercent));
    s.setUseBlackBackground(theme.useBlackBackground);
    s.setOpaqueFullscreenBackground(theme.opaqueFullscreenBackground);
    s.setHasCustomAccent(theme.customAccent);
    if (theme.customAccent)
        s.setColorScheme(schemeWithAccent(s.colorScheme(), theme.accentColor));
    else
        s.clearCustomAccent();
    s.saveTheme();
}

void SettingsValueMapping::storeControls(const ControlsSettings &controls) {
    Settings &s = mSettings;
    s.setClickableEdges(controls.clickableEdges);
    s.setClickableEdgesVisible(controls.clickableEdgesVisible);
    s.setImageScrolling(static_cast<ImageScrolling>(controls.imageScrolling));
    s.setMouseScrollingSpeed(mouseScrollingSpeed(controls.mouseScrollingSpeedStep));
    s.setTrackpadDetection(controls.trackpadDetection);
}

void SettingsValueMapping::storeAdvanced(const AdvancedSettings &advanced) {
    Settings &s = mSettings;
    s.setUsePreloader(advanced.usePreloader);
    s.setThumbnailerThreadCount(advanced.thumbnailerThreads);
    s.setUseThumbnailCache(advanced.useThumbnailCache);
    s.setAutoThumbnailResolution(advanced.autoThumbnailResolution);
    // Changing the resolution invalidates the thumbnail cache, so an
    // unchanged one is not written again.
    if (s.thumbnailResolution() != advanced.thumbnailResolution)
        s.setThumbnailResolution(advanced.thumbnailResolution);
    s.setThumbnailCacheMaxSizeMB(advanced.thumbnailCacheMaxSizeMB);
    s.setExcludedCachePaths(advanced.excludedCachePaths);
    s.setUnloadThumbs(advanced.unloadThumbs);
    s.setShowSaveOverlay(advanced.showSaveOverlay);
  s.setSkipSaveOverlayForOrientationEdits(
      advanced.skipSaveOverlayForOrientationEdits);
    s.setJPEGSaveQuality(advanced.jpegQuality);
    s.setModernSaveQuality(advanced.modernQuality);
    s.setPngSaveQuality(advanced.pngCompression);
    s.setConfirmTrash(advanced.confirmTrash);
    s.setConfirmDelete(advanced.confirmDelete);
    s.setMultiInstance(advanced.multiInstance);
    s.setMemoryAllocationLimit(advanced.memoryLimitMB);
    s.setShowVideoFiles(advanced.showVideoFiles);
    s.setVideoPlayerPath(advanced.videoPlayerPath);
}

void SettingsValueMapping::storeUpscale(const UpscaleSettings &upscale) {
    Settings &s = mSettings;
    s.setUseUpscayl(upscale.useUpscayl);
    s.setUpscaylModel(upscale.model);
    s.setPreloadUpscayl(upscale.preloadUpscayl);
    s.setUpscaylLimitEnabled(upscale.limitEnabled);
    s.setUpscaylLimitValue(upscale.limitPercent);
}

void SettingsValueMapping::storeCustomAccent(const QColor &customAccent) {
    mSettings.setHasCustomAccent(true);
    mSettings.setColorScheme(schemeWithAccent(mSettings.colorScheme(), customAccent));
    mSettings.saveTheme();
}
