#include "bridgesnapshots.h"

#include <QFontDatabase>

#include "gui/quick/adapters/themesnapshotbuilder.h"
#include "settings.h"
#include "utils/colormanager.h"
#include "utils/iconfontmanager.h"

//------------------------------------------------------------------------------
UiSettingsSnapshot BridgeSnapshots::readUiSettings(Settings &settings) {
  namespace Enums = SettingsEnums;
  return {
      .viewer =
          {
              .fitMode = static_cast<Enums::FitMode>(settings.imageFitMode()),
              .keepFitMode = settings.keepFitMode(),
              .expandImage = settings.expandImage(),
              .expandLimit = settings.expandLimit(),
              .scalingFilter =
                  static_cast<Enums::ScalingFilter>(settings.scalingFilter()),
              .casSharpening = settings.casSharpening(),
              .casContrast = settings.casContrast(),
              .useUpscayl = settings.useUpscayl(),
              .smoothZoom = settings.enableSmoothZoom(),
              .smoothScroll = settings.enableSmoothScroll(),
              .zoomStep = settings.zoomStep(),
              .useFixedZoomLevels = settings.useFixedZoomLevels(),
              .zoomLevels = settings.zoomLevels(),
              .unlockMinZoom = settings.unlockMinZoom(),
              .focusPointIn1to1Mode =
                  static_cast<Enums::FocusPoint>(settings.focusPointIn1to1Mode()),
              .imageScrolling =
                  static_cast<Enums::ImageScrolling>(settings.imageScrolling()),
              .mouseScrollingSpeed = settings.mouseScrollingSpeed(),
              .trackpadDetection = settings.trackpadDetection(),
              .transparencyGrid = settings.transparencyGrid(),
              .backgroundOpacity = settings.backgroundOpacity(),
              .cursorAutohide = settings.cursorAutohide(),
              .clickableEdges = settings.clickableEdges(),
              .clickableEdgesVisible = settings.clickableEdgesVisible(),
          },
      .panel =
          {
              .enabled = settings.panelEnabled(),
              .position = static_cast<Enums::PanelPosition>(settings.panelPosition()),
              .style = static_cast<Enums::PanelStyle>(settings.thumbPanelStyle()),
              .fullscreenOnly = settings.panelFullscreenOnly(),
              .pinned = settings.panelPinned(),
              .hideDelayMs = settings.panelHideDelayMs(),
              .previewsSize = settings.panelPreviewsSize(),
              .centerSelection = settings.panelCenterSelection(),
              .unloadThumbnails = settings.unloadThumbs(),
              .thumbnailResolution = settings.thumbnailResolution(),
              .autoThumbnailResolution = settings.autoThumbnailResolution(),
              .masonry = settings.panelMasonry(),
          },
      .folderView =
          {
              .iconSize = settings.folderViewIconSize(),
              .sortingMode = static_cast<Enums::SortingMode>(settings.sortingMode()),
              .folderSortingMode =
                  static_cast<Enums::SortingMode>(settings.folderIconSortingMode()),
              .dropAction =
                  static_cast<Enums::FolderDropAction>(settings.folderDropAction()),
              .formatFilter = settings.formatFilter(),
              .bookmarks = settings.bookmarks(),
              .placesPanel = settings.placesPanel(),
              .placesPanelWidth = settings.placesPanelWidth(),
              .bookmarksExpanded = settings.placesPanelBookmarksExpanded(),
              .treeExpanded = settings.placesPanelTreeExpanded(),
              .masonry = settings.folderViewMasonry(),
              .standbyMode = settings.standbyMode(),
              .hideTabBarWhenSingle = settings.hideTabBarWhenSingle(),
              .openTabsInBackground = settings.openTabsInBackground(),
              .showVideoFiles = settings.showVideoFiles(),
              .snapWheelToRows = settings.folderViewSnapWheelToRows(),
          },
      .overlays =
          {
              .infoBarFullscreen = settings.infoBarFullscreen(),
              .zoomIndicatorMode =
                  static_cast<Enums::ZoomIndicatorMode>(settings.zoomIndicatorMode()),
              .showSaveOverlay = settings.showSaveOverlay(),
              .showAnimationControls = settings.showAnimationControls(),
              .defaultCropAction =
                  static_cast<Enums::CropAction>(settings.defaultCropAction()),
          },
      .displayColor =
          {
              .toneMapping = settings.hdrToneMappingEnabled(),
              .toneMapOperator = settings.hdrToneMappingOperator(),
              .hdrWhiteLevel = settings.hdrTargetWhiteLevel(),
              .colorManagement = settings.colorManagementEnabled(),
              .target = settings.colorManagementEnabled()
                            ? ColorManager::getTargetColorSpace()
                            : QColorSpace(),
          },
  };
}

//------------------------------------------------------------------------------
// The text styles derive from the system font, not the application font:
// QuickUiHost replaces the application font with the body style.
ThemeSnapshot BridgeSnapshots::readTheme(Settings &settings) {
  return buildThemeSnapshot(settings.colorScheme(),
                            QFontDatabase::systemFont(QFontDatabase::GeneralFont),
                            IconFontManager::family());
}
