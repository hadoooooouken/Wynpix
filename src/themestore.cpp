#include "themestore.h"

namespace {
// Shared dark-mode palette values reused by both Dark and Black (OLED).
BaseColorScheme darkBaseScheme(const QPalette &palette) {
  BaseColorScheme base = {-1};
  base.background = QColor(0xff1f1f1f);
  base.background_fullscreen = QColor(0xff1a1a1a);
  base.text = QColor(0xffd2d2d2);
  base.icons = QColor(0xffe8e8e8);
  base.folder_icons = QColor(0xffe8e8e8);
  base.thumbnail_folder_icons = QColor(0xffa4a4a4);
  base.widget = QColor(0xff181818);
  base.widget_border = QColor(0xff2b2b2b);
  base.accent = palette.highlight().color();
  base.folderview = QColor(0xff1f1f1f);
  base.folderview_topbar = QColor(0xff181818);
  base.thumbpanel = QColor(0xff1f1f1f);
  base.scrollbar = QColor(0xff4d4d4d);
  base.overlay_text = QColor(0xffd2d2d2);
  base.overlay = QColor(0xff1a1a1a);
  base.status_pending = QColor(0xffffaa00);
  base.status_error = QColor(0xffff3333);
  base.status_processing = QColor(0xff33aaff);
  base.status_success = QColor(0xff33cc33);
  base.danger = QColor(0xfffb5555);
  base.trash = QColor(0xffffb900);
  return base;
}

constexpr QRgb kOledBlack = 0xff000000;
constexpr QRgb kBlackThumbnailFolderIcon = 0xff4d4d4d;
} // namespace

ColorScheme ThemeStore::colorScheme(ColorSchemes name) {
  BaseColorScheme base = {-1};
  QPalette p;
  switch (name) {
  case COLORS_LIGHT: // v2, works with w10 titlebars
    base.accent = p.highlight().color();
    base.background = QColor(0xff1a1a1a);
    base.background_fullscreen = QColor(0xff1a1a1a);
    base.folderview = QColor(0xfff2f2f2);
    base.folderview_topbar = QColor(0xffffffff);
    base.thumbpanel = QColor(0xfff2f2f2);
    base.text = QColor(0xff303030);
    base.icons = QColor(0xff1a1a1a);
    base.folder_icons = QColor(0xff1a1a1a);
    base.thumbnail_folder_icons = QColor(0xff656768);
    base.overlay = QColor(0xff1a1a1a);
    base.overlay_text = QColor(0xffd2d2d2);
    base.scrollbar = QColor(0xffaaaaaa);
    base.widget = QColor(0xffffffff);
    base.widget_border = QColor(0xffc3c3c3);
    base.status_pending = QColor(0xffcc7a00); // Amber/orange suitable for light theme
    base.status_error = QColor(0xffd32f2f);   // Red suitable for light theme
    base.status_processing = QColor(0xff0066cc); // Blue suitable for light theme
    base.status_success = QColor(0xff2e7d32);    // Green suitable for light theme
    base.danger = QColor(0xffd32f2f);
    base.trash  = QColor(0xffdc6f00);
    base.tid = static_cast<int>(name);
    break;
  case COLORS_DARK:
    base = darkBaseScheme(p);
    base.tid = static_cast<int>(name);
    break;
  case COLORS_BLACK: {
    base = darkBaseScheme(p);
    const QColor pureBlack(kOledBlack);
    base.background = pureBlack;
    base.background_fullscreen = pureBlack;
    base.widget = pureBlack;
    base.folderview = pureBlack;
    base.folderview_topbar = pureBlack;
    base.thumbpanel = pureBlack;
    base.overlay = pureBlack;
    base.thumbnail_folder_icons = QColor(kBlackThumbnailFolderIcon);
    base.tid = static_cast<int>(name);
    break;
  }
  }
  return ColorScheme(base);
}

//---------------------------------------------------------------------

ColorScheme::ColorScheme() { tid = -1; }

ColorScheme::ColorScheme(BaseColorScheme base) { setBaseColors(base); }

void ColorScheme::setBaseColors(BaseColorScheme base) {
  background = base.background;
  background_fullscreen = base.background_fullscreen;
  text = base.text;
  icons = base.icons;
  folder_icons = base.folder_icons;
  thumbnail_folder_icons = base.thumbnail_folder_icons;
  widget = base.widget;
  widget_border = base.widget_border;
  accent = base.accent;
  folderview = base.folderview;
  folderview_topbar = base.folderview_topbar;
  thumbpanel = base.thumbpanel;
  overlay = base.overlay;
  overlay_text = base.overlay_text;
  scrollbar = base.scrollbar;
  status_pending = base.status_pending;
  status_error = base.status_error;
  status_processing = base.status_processing;
  status_success = base.status_success;
  danger = base.danger;
  trash = base.trash;
  tid = base.tid;
  createColorVariants();
}

namespace {
// HSV-value deltas applied on top of `folderview` for raised surfaces.
// Near-black surfaces (HSV V <= 8, e.g. #000000) need a larger step than
// Dark (#1f1f1f, V = 31) to overcome near-zero sRGB perceptual compression
// while keeping hc2 visibly stronger.
constexpr int kNearBlackFolderViewThreshold = 8;
constexpr int kFolderViewRaisedDeltaDark = 12;
constexpr int kFolderViewRaisedStrongDeltaDark = 28;
constexpr int kFolderViewRaisedDeltaBlack = 26;
constexpr int kFolderViewRaisedStrongDeltaBlack = 42;
// HSV-value deltas applied on top of `widget` to compute combo_field*.
// Larger than the regular button delta (21/42) so plain QComboBox panels
// stay visibly distinct from OS-tinted native dialog backgrounds
// (SettingsDialog, PrintDialog, etc.), which sit on their own, lighter
// baseline than `widget` and are not reachable from ColorScheme.
constexpr int kComboFieldDeltaDark = 46;
constexpr int kComboFieldHoverDeltaDark = 54;
constexpr int kComboFieldPressedDeltaDark = 38;
constexpr int kComboFieldBorderDeltaDark = 62;
} // namespace

void ColorScheme::createColorVariants() {
  if (widget.valueF() <= 0.45f) { // dark theme
    const bool isNearBlack =
        (folderview.value() <= kNearBlackFolderViewThreshold);
    const int folderRaisedDelta =
        isNearBlack ? kFolderViewRaisedDeltaBlack : kFolderViewRaisedDeltaDark;
    const int folderRaisedStrongDelta =
        isNearBlack ? kFolderViewRaisedStrongDeltaBlack
                    : kFolderViewRaisedStrongDeltaDark;
    folderview_hc.setHsv(folderview.hue(), folderview.saturation(),
                         qMin(folderview.value() + folderRaisedDelta, 255));
    folderview_hc2.setHsv(
        folderview.hue(), folderview.saturation(),
        qMin(folderview.value() + folderRaisedStrongDelta, 255));
    thumbpanel_hc = (qGray(thumbpanel.rgb()) > 128) ? QColor(0, 0, 0)
                                                    : QColor(255, 255, 255);
    thumbpanel_hc2.setHsv(thumbpanel.hue(), thumbpanel.saturation(),
                          qMin(thumbpanel.value() + 18, 255));
    thumbpanel_hc.setAlpha(thumbpanel.alpha());
    thumbpanel_hc2.setAlpha(thumbpanel.alpha());
    scrollbar_hover = scrollbar.lighter(120);
    // text
    text_hc = QColor(text.lighter(110));
    text_hc2 = (qGray(folderview.rgb()) > 128) ? QColor(0, 0, 0)
                                               : QColor(255, 255, 255);
    thumbpanel_text = (qGray(thumbpanel.rgb()) > 128) ? QColor(0, 0, 0)
                                                      : QColor(255, 255, 255);
    text_lc = QColor(text.darker(115));
    // dedicated, stronger-contrast panel for plain QComboBox instances
    // (see field comment in themestore.h)
    combo_field.setHsv(widget.hue(), widget.saturation(),
                       qMin(widget.value() + kComboFieldDeltaDark, 255));
    combo_field_hover.setHsv(
        widget.hue(), widget.saturation(),
        qMin(widget.value() + kComboFieldHoverDeltaDark, 255));
    combo_field_pressed.setHsv(
        widget.hue(), widget.saturation(),
        qMin(widget.value() + kComboFieldPressedDeltaDark, 255));
    combo_field_border.setHsv(
        widget.hue(), widget.saturation(),
        qMin(widget.value() + kComboFieldBorderDeltaDark, 255));
  } else { // light theme
    folderview_hc.setHsv(folderview.hue(), folderview.saturation(),
                         qMax(folderview.value() - 25, 0));
    folderview_hc2.setHsv(folderview.hue(), folderview.saturation(),
                          qMax(folderview.value() - 60, 0));
    thumbpanel_hc = (qGray(thumbpanel.rgb()) > 128) ? QColor(0, 0, 0)
                                                    : QColor(255, 255, 255);
    thumbpanel_hc2.setHsv(thumbpanel.hue(), thumbpanel.saturation(),
                          qMax(thumbpanel.value() - 40, 0));
    thumbpanel_hc.setAlpha(thumbpanel.alpha());
    thumbpanel_hc2.setAlpha(thumbpanel.alpha());
    scrollbar_hover = scrollbar.darker(120);
    // text
    text_hc = QColor(text.darker(104));
    text_hc2 = (qGray(folderview.rgb()) > 128) ? QColor(0, 0, 0)
                                               : QColor(255, 255, 255);
    thumbpanel_text = (qGray(thumbpanel.rgb()) > 128) ? QColor(0, 0, 0)
                                                      : QColor(255, 255, 255);
    text_lc = QColor(text.lighter(130));
    // the regular button colours from the widget background and the widget
    // border already contrast well against OS-tinted native dialog
    // backgrounds, so the light combo box panel uses them as-is
    combo_field.setHsv(widget.hue(), widget.saturation(),
                       qMax(widget.value() - 42, 0));
    combo_field_hover = QColor(combo_field.darker(106));
    combo_field_pressed = QColor(combo_field.darker(118));
    combo_field_border = widget_border;
  }
}
