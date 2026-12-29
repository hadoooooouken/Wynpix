#pragma once

enum SortingMode {
  SORT_NAME,
  SORT_NAME_DESC,
  SORT_SIZE,
  SORT_SIZE_DESC,
  SORT_TIME,
  SORT_TIME_DESC
};

enum FolderDropAction { DROP_ASK, DROP_COPY, DROP_MOVE };

enum ImageFitMode {
  FIT_WINDOW,
  FIT_WIDTH,
  FIT_ORIGINAL,
  FIT_HEIGHT,
  FIT_FREE
};

enum PanelPosition { PANEL_TOP, PANEL_BOTTOM, PANEL_LEFT, PANEL_RIGHT };

enum ScalingFilter {
  QI_FILTER_NEAREST,
  QI_FILTER_BILINEAR,
  QI_FILTER_SMART,
  QI_FILTER_CAS,
  QI_FILTER_SMART_GPU,
  QI_FILTER_MKS2021,
  // Magic Kernel Sharp 2021 computed by the Qt Quick GPU renderer. Appended
  // so that the values stored in existing configuration files keep their
  // meaning.
  QI_FILTER_MKS2021_GPU,
  // Magic Kernel Sharp 2021/26 (combined MK -> Sharp 2021 upscale kernel).
  // Appended so that stored configuration values keep their meaning.
  QI_FILTER_MKS2021_26,
  QI_FILTER_MKS2021_26_GPU
};

enum ZoomIndicatorMode {
  INDICATOR_DISABLED,
  INDICATOR_ENABLED,
  INDICATOR_AUTO
};

enum DefaultCropAction { ACTION_CROP, ACTION_CROP_SAVE };

enum ImageFocusPoint { FOCUS_TOP, FOCUS_CENTER, FOCUS_CURSOR };

enum ImageScrolling {
  SCROLL_NONE,
  SCROLL_BY_TRACKPAD,
  SCROLL_BY_TRACKPAD_AND_WHEEL
};

enum ViewMode { MODE_DOCUMENT, MODE_FOLDERVIEW };

enum FolderEndAction {
  FOLDER_END_NO_ACTION,
  FOLDER_END_LOOP,
  FOLDER_END_GOTO_ADJACENT
};

enum ThumbPanelStyle { TH_PANEL_SIMPLE, TH_PANEL_EXTENDED };

enum ThemeMode { THEME_AUTO, THEME_DARK, THEME_LIGHT, THEME_BLACK };

// Graphics API of the Qt Quick UI; applied before its window is
// created.
enum class QuickGraphicsApi { Direct3D11, Direct3D12, Vulkan };

// Text rendering technique of the Qt Quick UI; applied before its window is
// created.
enum QuickTextRenderType {
  TEXT_RENDER_QT,
  TEXT_RENDER_NATIVE,
  TEXT_RENDER_CURVE
};
inline constexpr QuickTextRenderType kDefaultTextRenderType = TEXT_RENDER_QT;
