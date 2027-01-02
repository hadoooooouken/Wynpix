#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include "components/copytargets/copytargetlist.h"
#include "components/shellinfo/fileinfotext.h"
#include "gui/quick/ui/overlays/overlaycoordinator.h"
#include "testsuites.h"

namespace {
using namespace Qt::StringLiterals;

constexpr qint64 kFileSize = 3 * 1024 * 1024;
constexpr int kFileSizePrecision = 1;
// Display time short enough to wait for.
constexpr int kShortMessageMs = 20;
// Waits for a timer of the fullscreen chrome.
constexpr int kChromeWaitMs = 2 * FullscreenChromeController::kHideTimeoutMs;
constexpr float kTolerance = 0.0001f;

ShellFileInfo documentInfo() {
  ShellFileInfo info;
  info.index = 2;
  info.fileCount = 10;
  info.fileName = u"photo.png"_s;
  info.imageSize = QSize(1920, 1080);
  info.fileSize = kFileSize;
  info.format = u"png"_s;
  info.colorProfile = u"sRGB"_s;
  return info;
}

UiSettingsSnapshot settingsWith(bool infoBarFullscreen, bool panelEnabled,
                                SettingsEnums::PanelPosition position) {
  UiSettingsSnapshot settings;
  settings.overlays.infoBarFullscreen = infoBarFullscreen;
  settings.panel.enabled = panelEnabled;
  settings.panel.position = position;
  settings.viewer.casSharpening = CasParameters::kDefaultSharpening;
  settings.viewer.casContrast = CasParameters::kDefaultContrast;
  return settings;
}

UiSettingsSnapshot defaultSettings() {
  return settingsWith(false, false, SettingsEnums::PanelPosition::Top);
}

bool fuzzyEqual(float a, float b) {
  return std::abs(a - b) < kTolerance;
}
} // namespace

class OverlayTests : public QObject {
  Q_OBJECT

private slots:
  //--- fullscreen info texts ------------------------------------------------
  void infoBarShowsPositionNameAndDetails() {
    const FullscreenInfoText text = fullscreenInfoFor(documentInfo(), MODE_DOCUMENT, QLocale::c());
    QCOMPARE(text.position, u"[ 3/10 ]"_s);
    QCOMPARE(text.name, u"photo.png"_s);
    QCOMPARE(text.details, u"1920 x 1080 (16:9)  sRGB  PNG  "_s +
                               QLocale::c().formattedDataSize(kFileSize, kFileSizePrecision));
  }

  void infoBarMarksEditsAndSkipsMissingDetails() {
    ShellFileInfo info = documentInfo();
    info.edited = true;
    info.colorProfile.clear();
    info.fileSize = 0;
    const FullscreenInfoText text = fullscreenInfoFor(info, MODE_DOCUMENT, QLocale::c());
    QCOMPARE(text.name, u"photo.png  *"_s);
    QCOMPARE(text.details, u"1920 x 1080 (16:9)  PNG"_s);
  }

  void infoBarWithoutAFile() {
    const FullscreenInfoText none = fullscreenInfoFor({}, MODE_DOCUMENT, QLocale::c());
    QCOMPARE(none.name, u"No file opened."_s);
    QVERIFY(none.position.isEmpty());
    const FullscreenInfoText folder =
        fullscreenInfoFor(documentInfo(), MODE_FOLDERVIEW, QLocale::c());
    QCOMPARE(folder, none);
  }

  //--- copy targets -----------------------------------------------------------
  void savedTargetsAreKept() {
    const QStringList saved{u"C:/a"_s, u"C:/b"_s};
    QCOMPARE(copyTargetsFrom(saved, u"C:/home"_s), saved);
  }

  void unsetTargetsListTheHomeFolders() {
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QDir dir(home.path());
    for (const QString &name : {u"b"_s, u"A"_s, u".hidden"_s, u"Links"_s})
      QVERIFY(dir.mkdir(name));
    QFile file(dir.filePath(u"file.txt"_s));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();

    const QStringList expected{home.path(), home.path() + u"/A"_s, home.path() + u"/b"_s};
    QCOMPARE(copyTargetsFrom({}, home.path()), expected);
    QCOMPARE(copyTargetsFrom({u"@placeholder"_s}, home.path()), expected);
    QCOMPARE(copyTargetsFrom({QString()}, home.path()), expected);
  }

  void homeFoldersAreLimited() {
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QDir dir(home.path());
    constexpr int kFolders = kMaxCopyTargets + 3;
    for (int i = 0; i < kFolders; ++i)
      QVERIFY(dir.mkdir(u"folder%1"_s.arg(i, 2, 10, u'0')));
    QCOMPARE(copyTargetsFrom({}, home.path()).size(), kMaxCopyTargets);
  }

  void savableTargetsDropEmptyAndRepeated() {
    QCOMPARE(savableCopyTargets({u"C:/a"_s, QString(), u"C:/b"_s, u"C:/a"_s}),
             (QStringList{u"C:/a"_s, u"C:/b"_s}));
  }

  //--- notifications ----------------------------------------------------------
  void notificationDefaultsByKind() {
    const NotificationPresentation error =
        notificationPresentationFor({u"failed"_s, NotificationKind::Error, std::nullopt});
    QCOMPARE(error.icon, FluentIcon::ErrorCircle20);
    QVERIFY(error.durationMs > notificationPresentationFor({u"x"_s}).durationMs);
    const NotificationPresentation end =
        notificationPresentationFor({QString(), NotificationKind::DirectoryEnd, std::nullopt});
    QCOMPARE(end.text, u"End of directory"_s);
    QCOMPARE(end.icon, FluentIcon::ArrowNext20);
    QCOMPARE(notificationPresentationFor({u"x"_s, NotificationKind::Info, kShortMessageMs})
                 .durationMs,
             kShortMessageMs);
  }

  void notificationHidesAfterItsDisplayTime() {
    NotificationOverlayModel model;
    QVERIFY(!model.isCreated());
    model.showMessage(u"hello"_s, kShortMessageMs);
    QVERIFY(model.isCreated());
    QVERIFY(model.isVisible());
    QCOMPARE(model.text(), u"hello"_s);
    QTRY_VERIFY(!model.isVisible());

    model.showSuccess(u"done"_s);
    QCOMPARE(model.icon(), FluentIcon::CheckmarkCircle20);
    model.hideNotifications();
    QVERIFY(!model.isVisible());
  }

  void notificationActionTriggersAndHides() {
    NotificationOverlayModel model;
    QSignalSpy actionSpy(&model, &NotificationOverlayModel::actionTriggered);

    model.showNotification({u"Moved to trash"_s, NotificationKind::Success,
                            std::nullopt, u"Undo"_s, u"undoTrash"_s});
    QVERIFY(model.isVisible());
    QVERIFY(model.hasAction());
    QCOMPARE(model.actionLabel(), u"Undo"_s);

    model.triggerAction();
    QVERIFY(!model.isVisible());
    QCOMPARE(actionSpy.count(), 1);
    QCOMPARE(actionSpy.takeFirst().at(0).toString(), u"undoTrash"_s);

    // A regular notification clears any previous action.
    model.showSuccess(u"Restored"_s);
    QVERIFY(!model.hasAction());
    QVERIFY(model.actionLabel().isEmpty());
  }

  //--- sliders ----------------------------------------------------------------
  void sliderValueTexts() {
    QCOMPARE(sliderValueText(120, SliderValueFormat::Percent), u"120%"_s);
    QCOMPARE(sliderValueText(-30, SliderValueFormat::Degrees), u"-30\u00B0"_s);
    QCOMPARE(sliderValueText(150, SliderValueFormat::SignedHundredths), u"+1.50"_s);
    QCOMPARE(sliderValueText(-25, SliderValueFormat::SignedHundredths), u"-0.25"_s);
    QCOMPARE(sliderValueText(5, SliderValueFormat::Hundredths), u"0.05"_s);
    QCOMPARE(sliderValueText(-7, SliderValueFormat::Integer), u"-7"_s);
  }

  void colorAdjustmentsPreviewEdits() {
    ColorAdjustmentsEditor editor;
    QCOMPARE(editor.rowCount(), int(ColorAdjustmentsEditor::RowCount));
    QCOMPARE(editor.adjustments(), ColorAdjustments{});
    QSignalSpy preview(&editor, &ColorAdjustmentsEditor::previewChanged);

    editor.setValue(ColorAdjustmentsEditor::Exposure, 150);
    QCOMPARE(preview.size(), 1);
    QVERIFY(fuzzyEqual(preview.last().at(0).value<ColorAdjustments>().exposure, 1.5f));
    QCOMPARE(editor.data(editor.index(ColorAdjustmentsEditor::Exposure),
                         AdjustmentSliderModel::ValueTextRole)
                 .toString(),
             u"+1.50"_s);

    editor.setValue(ColorAdjustmentsEditor::Hue, 999);
    QCOMPARE(editor.adjustments().hue, 180.0f);
    editor.setValue(ColorAdjustmentsEditor::Hue, 180);
    QCOMPARE(preview.size(), 2);

    editor.resetValue(ColorAdjustmentsEditor::Hue);
    QCOMPARE(editor.adjustments().hue, ColorAdjustments::kNeutralHue);

    editor.setValue(ColorAdjustmentsEditor::SmartEnhance, 80);
    QVERIFY(fuzzyEqual(editor.adjustments().smartEnhance, 0.8f));
    editor.resetValue(ColorAdjustmentsEditor::SmartEnhance);
    QCOMPARE(editor.adjustments().smartEnhance, ColorAdjustments::kNeutralSmartEnhance);
  }

  void colorAdjustmentsVibrancePreviewsAndResets() {
    ColorAdjustmentsEditor editor;
    QVERIFY(int(ColorAdjustmentsEditor::Vibrance) + 1 == int(ColorAdjustmentsEditor::Saturation));
    editor.setValue(ColorAdjustmentsEditor::Vibrance, 60);
    QVERIFY(fuzzyEqual(editor.adjustments().vibrance, 0.6f));
    editor.setValue(ColorAdjustmentsEditor::Vibrance, 999);
    QCOMPARE(editor.adjustments().vibrance, 1.0f);
    editor.resetValue(ColorAdjustmentsEditor::Vibrance);
    QCOMPARE(editor.adjustments().vibrance, ColorAdjustments::kNeutralVibrance);
  }

  void colorAdjustmentsCompareShowsTheOriginal() {
    ColorAdjustmentsEditor editor;
    editor.setValue(ColorAdjustmentsEditor::Saturation, 150);
    QSignalSpy preview(&editor, &ColorAdjustmentsEditor::previewChanged);
    editor.setComparing(true);
    QCOMPARE(preview.last().at(0).value<ColorAdjustments>(), ColorAdjustments{});
    editor.setValue(ColorAdjustmentsEditor::Saturation, 160);
    QCOMPARE(preview.size(), 1);
    editor.setComparing(false);
    QVERIFY(fuzzyEqual(preview.last().at(0).value<ColorAdjustments>().saturation, 1.6f));
  }

  void colorAdjustmentsApplyResets() {
    ColorAdjustmentsEditor editor;
    editor.setValue(ColorAdjustmentsEditor::Contrast, 120);
    QSignalSpy applied(&editor, &ColorAdjustmentsEditor::applyRequested);
    QSignalSpy preview(&editor, &ColorAdjustmentsEditor::previewChanged);
    editor.apply();
    QCOMPARE(applied.size(), 1);
    QVERIFY(fuzzyEqual(applied.last().at(0).value<ColorAdjustments>().contrast, 1.2f));
    QCOMPARE(preview.last().at(0).value<ColorAdjustments>(), ColorAdjustments{});
    QCOMPARE(editor.adjustments(), ColorAdjustments{});
  }

  void colorAdjustmentsCopyShowsNotification() {
    OverlayCoordinator overlays(defaultSettings());
    overlays.colorAdjustmentsEditor()->setValue(ColorAdjustmentsEditor::Exposure, 100);
    overlays.colorAdjustmentsEditor()->copy();
    QVERIFY(overlays.messages()->isVisible());
    QCOMPARE(overlays.messages()->text(), u"Copied for batch converter"_s);
  }

  void colorAdjustmentsCopyIgnoresNeutralAdjustments() {
    OverlayCoordinator overlays(defaultSettings());
    QSignalSpy copied(overlays.colorAdjustmentsEditor(),
                      &ColorAdjustmentsEditor::colorAdjustmentsCopied);
    overlays.colorAdjustmentsEditor()->copy();
    QVERIFY(!overlays.messages()->isVisible());
    QCOMPARE(copied.size(), 0);
  }

  void colorAdjustmentsHasAdjustmentsTracksState() {
    ColorAdjustmentsEditor editor;
    QVERIFY(!editor.hasAdjustments());
    QSignalSpy spy(&editor, &ColorAdjustmentsEditor::hasAdjustmentsChanged);
    editor.setValue(ColorAdjustmentsEditor::Exposure, 100);
    QVERIFY(editor.hasAdjustments());
    QCOMPARE(spy.size(), 1);
    editor.resetAll();
    QVERIFY(!editor.hasAdjustments());
    QCOMPARE(spy.size(), 2);
  }

  void colorAdjustmentsCopyEmitsCopied() {
    ColorAdjustmentsEditor editor;
    editor.setValue(ColorAdjustmentsEditor::Exposure, 100);
    QSignalSpy copied(&editor, &ColorAdjustmentsEditor::colorAdjustmentsCopied);
    editor.copy();
    QCOMPARE(copied.size(), 1);
    QVERIFY(fuzzyEqual(copied.at(0).at(0).value<ColorAdjustments>().exposure, 1.0f));
  }

  void casEditorLoadsAndPublishes() {
    CasSettingsEditor editor;
    QSignalSpy edited(&editor, &CasSettingsEditor::parametersEdited);
    editor.load({.sharpening = 0.5f, .contrast = 0.2f});
    QCOMPARE(edited.size(), 0);
    QCOMPARE(editor.data(editor.index(CasSettingsEditor::Sharpening),
                         AdjustmentSliderModel::ValueTextRole)
                 .toString(),
             u"0.50"_s);
    editor.setValue(CasSettingsEditor::Contrast, 40);
    QCOMPARE(edited.size(), 1);
    QVERIFY(fuzzyEqual(edited.last().at(0).value<CasParameters>().contrast, 0.4f));
    editor.resetAll();
    QCOMPARE(edited.last().at(0).value<CasParameters>(), CasParameters{});
  }

  //--- copy targets model -----------------------------------------------------
  void copyTargetsActivateByRowAndShortcut() {
    CopyTargetsModel model;
    QStringList many;
    for (int i = 0; i < kMaxCopyTargets + 2; ++i)
      many << u"C:/target/%1"_s.arg(i);
    model.setTargets(many);
    QVERIFY(model.isLoaded());
    QCOMPARE(model.rowCount(), kMaxCopyTargets);
    QCOMPARE(model.data(model.index(1), CopyTargetsModel::DisplayNameRole).toString(), u"1"_s);
    QCOMPARE(model.data(model.index(1), CopyTargetsModel::ShortcutRole).toString(), u"2"_s);

    QSignalSpy copied(&model, &CopyTargetsModel::copyRequested);
    QSignalSpy moved(&model, &CopyTargetsModel::moveRequested);
    model.activate(0);
    QCOMPARE(copied.last().at(0).toString(), u"C:/target/0"_s);
    model.setMode(CopyTargetsModel::Mode::Move);
    QVERIFY(model.activateShortcut(u"3"_s));
    QCOMPARE(moved.last().at(0).toString(), u"C:/target/2"_s);
    QVERIFY(!model.activateShortcut(u"0"_s));
    QVERIFY(!model.activateShortcut(u"Q"_s));
  }

  void copyTargetEditsArePublished() {
    CopyTargetsModel model;
    model.setTargets({u"C:/a"_s, u"C:/b"_s});
    QSignalSpy edited(&model, &CopyTargetsModel::targetsEdited);
    model.setDirectory(1, QUrl::fromLocalFile(u"C:/a"_s));
    QCOMPARE(model.targets(), (QStringList{u"C:/a"_s, u"C:/a"_s}));
    QCOMPARE(edited.last().at(0).toStringList(), QStringList{u"C:/a"_s});
    // A '#' in the folder name stays part of the path, both ways.
    const QString hashFolder = u"D:/C# projects"_s;
    model.setDirectory(0, QUrl::fromLocalFile(hashFolder));
    QCOMPARE(model.targets().constFirst(), hashFolder);
    QCOMPARE(model.data(model.index(0), CopyTargetsModel::DirectoryUrlRole).toUrl().toLocalFile(), hashFolder);
    model.setDirectory(0, QUrl(u"https://example.com/folder"_s));
    QCOMPARE(model.targets().constFirst(), hashFolder);
  }

  //--- rename prompt ----------------------------------------------------------
  void renameSelectsTheBaseName() {
    RenamePromptController prompt;
    prompt.setName(u"a.b.jpg"_s);
    QCOMPARE(prompt.selectionEnd(), 3);
    prompt.setName(u"README"_s);
    QCOMPARE(prompt.selectionEnd(), 6);
  }

  void renameAcceptsOnlyANonEmptyName() {
    RenamePromptController prompt;
    QSignalSpy renamed(&prompt, &RenamePromptController::renameRequested);
    QSignalSpy closed(&prompt, &RenamePromptController::closeRequested);
    prompt.setTargetPath(u"C:/photos/old.png"_s);
    QVERIFY(!prompt.accept(QString()));
    QCOMPARE(closed.size(), 0);
    QVERIFY(prompt.accept(u"new.png"_s));
    QCOMPARE(renamed.last().at(0).toString(), u"C:/photos/old.png"_s);
    QCOMPARE(renamed.last().at(1).toString(), u"new.png"_s);
    QCOMPARE(prompt.targetPath(), QString());
    QCOMPARE(closed.size(), 1);
    prompt.cancel();
    QCOMPARE(closed.size(), 2);
    QCOMPARE(renamed.size(), 1);
  }

  void renamePassThroughShortcuts() {
    RenamePromptController prompt;
    prompt.setPassThroughShortcuts({u"Esc"_s, u"F2"_s});
    QVERIFY(prompt.passesThrough(u"F2"_s));
    QVERIFY(!prompt.passesThrough(u"A"_s));
    QVERIFY(!prompt.passesThrough(QString()));
  }

  //--- fullscreen chrome ------------------------------------------------------
  void chromeIsInactiveWindowed() {
    FullscreenChromeController chrome;
    chrome.applySettings(settingsWith(true, false, SettingsEnums::PanelPosition::Top));
    QVERIFY(!chrome.isInfoBarActive());
    QVERIFY(!chrome.areControlsActive());
    chrome.toggleInfoBar();
    QVERIFY(!chrome.isInfoBarActive());
  }

  void infoBarShowsAndHidesInFullscreen() {
    FullscreenChromeController chrome;
    chrome.applySettings(settingsWith(true, false, SettingsEnums::PanelPosition::Top));
    chrome.setFullscreen(true);
    QVERIFY(chrome.isInfoBarActive());
    QVERIFY(chrome.isInfoBarShown());
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.isInfoBarShown(), kChromeWaitMs);
    chrome.pointerMoved(QPointF(10, FullscreenChromeController::kTopEdgeTriggerPx + 1));
    QVERIFY(!chrome.isInfoBarShown());
    chrome.pointerMoved(QPointF(10, 0));
    QVERIFY(chrome.isInfoBarShown());
    chrome.setFileInfo(documentInfo());
    QCOMPARE(chrome.nameText(), u"photo.png"_s);

    QSignalSpy toggled(&chrome, &FullscreenChromeController::infoBarSettingToggled);
    chrome.toggleInfoBar();
    QCOMPARE(toggled.last().at(0).toBool(), false);
    QVERIFY(!chrome.isInfoBarActive());
    QVERIFY(!chrome.isInfoBarShown());
  }

  void controlsAvoidATopOrRightPanel() {
    FullscreenChromeController chrome;
    chrome.setFullscreen(true);
    chrome.applySettings(settingsWith(false, true, SettingsEnums::PanelPosition::Top));
    QVERIFY(!chrome.areControlsActive());
    chrome.applySettings(settingsWith(false, true, SettingsEnums::PanelPosition::Right));
    QVERIFY(!chrome.areControlsActive());
    chrome.applySettings(settingsWith(false, true, SettingsEnums::PanelPosition::Left));
    QVERIFY(chrome.areControlsActive());
    chrome.applySettings(settingsWith(false, false, SettingsEnums::PanelPosition::Top));
    QVERIFY(chrome.areControlsActive());
  }

  void hoveredControlsStay() {
    FullscreenChromeController chrome;
    chrome.applySettings(defaultSettings());
    chrome.setFullscreen(true);
    QVERIFY(chrome.areControlsShown());
    chrome.setControlsHovered(true);
    QTest::qWait(FullscreenChromeController::kHideTimeoutMs + kShortMessageMs);
    QVERIFY(chrome.areControlsShown());
    chrome.setControlsHovered(false);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);
  }

  void controlsShowOnFileChange() {
    FullscreenChromeController chrome;
    chrome.applySettings(defaultSettings());
    chrome.setFullscreen(true);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);
    chrome.setFileInfo(documentInfo());
    QVERIFY(chrome.areControlsShown());
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);
  }

  void chromeIsInactiveInFolderView() {
    FullscreenChromeController chrome;
    chrome.applySettings(settingsWith(true, false, SettingsEnums::PanelPosition::Top));
    chrome.setFullscreen(true);
    QVERIFY(chrome.isInfoBarActive());
    QVERIFY(chrome.areControlsActive());
    chrome.setViewMode(MODE_FOLDERVIEW);
    QVERIFY(!chrome.isInfoBarActive());
    QVERIFY(!chrome.isInfoBarShown());
    QVERIFY(!chrome.areControlsActive());
    QVERIFY(!chrome.areControlsShown());
    chrome.setViewMode(MODE_DOCUMENT);
    QVERIFY(chrome.isInfoBarActive());
    QVERIFY(chrome.areControlsActive());
  }

  void windowControlsEmitIntentsOnlyInFullscreen() {
    FullscreenChromeController chrome;
    chrome.applySettings(defaultSettings());
    QSignalSpy minimizeSpy(&chrome, &FullscreenChromeController::minimizeRequested);
    QSignalSpy restoreSpy(&chrome, &FullscreenChromeController::restoreWindowedRequested);
    QSignalSpy closeSpy(&chrome, &FullscreenChromeController::closeWindowRequested);

    chrome.requestMinimize();
    chrome.requestRestoreWindowed();
    chrome.requestWindowClose();
    QCOMPARE(minimizeSpy.count(), 0);
    QCOMPARE(restoreSpy.count(), 0);
    QCOMPARE(closeSpy.count(), 0);

    chrome.setFullscreen(true);
    chrome.setControlsHovered(true);
    chrome.requestMinimize();
    chrome.requestRestoreWindowed();
    chrome.requestWindowClose();
    QCOMPARE(minimizeSpy.count(), 1);
    QCOMPARE(restoreSpy.count(), 1);
    QCOMPARE(closeSpy.count(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);

    // Requesting close alone also clears hover state so controls can fade.
    chrome.pointerMoved(QPointF(10, FullscreenChromeController::kTopEdgeTriggerPx + 1));
    QVERIFY(!chrome.areControlsShown());
    chrome.pointerMoved(QPointF(10, 0));
    QVERIFY(chrome.areControlsShown());
    chrome.setControlsHovered(true);
    chrome.requestWindowClose();
    QCOMPARE(closeSpy.count(), 2);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);
  }

  void chromeRevealsOnlyAtTopEdge() {
    FullscreenChromeController chrome;
    chrome.applySettings(settingsWith(true, false, SettingsEnums::PanelPosition::Bottom));
    chrome.setFullscreen(true);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.isInfoBarShown(), kChromeWaitMs);
    QVERIFY(!chrome.areControlsShown());

    chrome.pointerMoved(QPointF(100, -1));
    QVERIFY(!chrome.isInfoBarShown());
    QVERIFY(!chrome.areControlsShown());

    chrome.pointerMoved(QPointF(100, FullscreenChromeController::kTopEdgeTriggerPx + 1));
    QVERIFY(!chrome.isInfoBarShown());
    QVERIFY(!chrome.areControlsShown());

    chrome.pointerMoved(QPointF(100, FullscreenChromeController::kTopEdgeTriggerPx));
    QVERIFY(chrome.isInfoBarShown());
    QVERIFY(chrome.areControlsShown());
  }

  void pointerAtTopEdgeWindowedDoesNotStickOnFullscreen() {
    FullscreenChromeController chrome;
    chrome.applySettings(settingsWith(true, false, SettingsEnums::PanelPosition::Bottom));
    chrome.pointerMoved(QPointF(100, 0));
    chrome.setFullscreen(true);
    QVERIFY(chrome.isInfoBarShown());
    QVERIFY(chrome.areControlsShown());
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.isInfoBarShown(), kChromeWaitMs);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);
  }

  void chromeHoldsWhilePointerAtTopEdge() {
    FullscreenChromeController chrome;
    chrome.applySettings(settingsWith(true, false, SettingsEnums::PanelPosition::Bottom));
    chrome.setFullscreen(true);

    // Stationary pointer in 0..kTopEdgeTriggerPx keeps both visible past timeout.
    chrome.pointerMoved(QPointF(100, 0));
    QVERIFY(chrome.isInfoBarShown());
    QVERIFY(chrome.areControlsShown());
    QTest::qWait(FullscreenChromeController::kHideTimeoutMs + kShortMessageMs);
    QVERIFY(chrome.isInfoBarShown());
    QVERIFY(chrome.areControlsShown());

    // File info updates and settings updates do not restart the hide timer while held.
    chrome.setFileInfo(documentInfo());
    chrome.applySettings(settingsWith(true, false, SettingsEnums::PanelPosition::Left));
    chrome.setControlsHovered(true);
    chrome.setControlsHovered(false);
    QTest::qWait(FullscreenChromeController::kHideTimeoutMs + kShortMessageMs);
    QVERIFY(chrome.isInfoBarShown());
    QVERIFY(chrome.areControlsShown());

    // Moving below the top edge starts the hide timer for both.
    chrome.pointerMoved(QPointF(100, FullscreenChromeController::kTopEdgeTriggerPx + 1));
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.isInfoBarShown(), kChromeWaitMs);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);

    // Moving from the top edge onto the controls hides only the info bar.
    chrome.pointerMoved(QPointF(100, FullscreenChromeController::kTopEdgeTriggerPx));
    QVERIFY(chrome.isInfoBarShown());
    QVERIFY(chrome.areControlsShown());
    chrome.setControlsHovered(true);
    chrome.pointerMoved(QPointF(100, FullscreenChromeController::kTopEdgeTriggerPx + 1));
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.isInfoBarShown(), kChromeWaitMs);
    QVERIFY(chrome.areControlsShown());
    chrome.setControlsHovered(false);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);
  }

  void chromeReleasesTopEdgeOnPointerLeftAndDeactivation() {
    FullscreenChromeController chrome;
    chrome.applySettings(settingsWith(true, false, SettingsEnums::PanelPosition::Bottom));
    chrome.setFullscreen(true);

    chrome.pointerMoved(QPointF(100, 0));
    QTest::qWait(FullscreenChromeController::kHideTimeoutMs + kShortMessageMs);
    QVERIFY(chrome.isInfoBarShown());
    QVERIFY(chrome.areControlsShown());

    chrome.pointerLeft();
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.isInfoBarShown(), kChromeWaitMs);
    QTRY_VERIFY_WITH_TIMEOUT(!chrome.areControlsShown(), kChromeWaitMs);

    OverlayCoordinator overlays(settingsWith(true, false, SettingsEnums::PanelPosition::Bottom));
    overlays.setFullscreen(true);
    FullscreenChromeController *coordinatorChrome = overlays.fullscreenChrome();

    overlays.pointerMoved(QPointF(100, 0), true);
    QVERIFY(coordinatorChrome->isInfoBarShown());
    QVERIFY(coordinatorChrome->areControlsShown());
    overlays.pointerLeft();
    QTRY_VERIFY_WITH_TIMEOUT(!coordinatorChrome->isInfoBarShown(), kChromeWaitMs);
    QTRY_VERIFY_WITH_TIMEOUT(!coordinatorChrome->areControlsShown(), kChromeWaitMs);

    overlays.pointerMoved(QPointF(100, 0), true);
    QVERIFY(coordinatorChrome->isInfoBarShown());
    QVERIFY(coordinatorChrome->areControlsShown());
    overlays.pointerMoved(QPointF(100, 0), false);
    QTRY_VERIFY_WITH_TIMEOUT(!coordinatorChrome->isInfoBarShown(), kChromeWaitMs);
    QTRY_VERIFY_WITH_TIMEOUT(!coordinatorChrome->areControlsShown(), kChromeWaitMs);
  }

  void infoBarDoesNotReappearAfterTopPanelHides() {
    FullscreenChromeController chrome;
    chrome.applySettings(settingsWith(true, true, SettingsEnums::PanelPosition::Top));
    chrome.setFullscreen(true);
    QVERIFY(chrome.isInfoBarActive());
    QVERIFY(chrome.isInfoBarShown());

    // Opening the top panel clears any pending standalone info bar.
    chrome.setTopPanelShown(true);
    QVERIFY(chrome.isInfoBarActive());
    QVERIFY(!chrome.isInfoBarShown());

    // Top-edge moves and file changes while the top panel is shown do not queue it back.
    chrome.pointerMoved(QPointF(100, 0));
    chrome.setFileInfo(documentInfo());
    QVERIFY(!chrome.isInfoBarShown());

    // Closing the top panel does not make the standalone info bar reappear.
    chrome.pointerMoved(QPointF(100, FullscreenChromeController::kTopEdgeTriggerPx + 1));
    chrome.setTopPanelShown(false);
    QVERIFY(!chrome.isInfoBarShown());

    // Normal display resumes once the top panel is hidden.
    chrome.setFileInfo(documentInfo());
    QVERIFY(chrome.isInfoBarShown());
  }

  //--- coordinator ------------------------------------------------------------
  void folderViewClosesDocumentOverlays() {
    OverlayCoordinator overlays(defaultSettings());
    overlays.setDocumentDisplayed(true);
    overlays.toggleImageInfo();
    overlays.toggleCopy();
    overlays.toggleColorAdjustments();
    overlays.toggleCasSettings();
    overlays.toggleRename(u"photo.png"_s);
    QVERIFY(overlays.isKeyboardOverlayOpen());

    overlays.setFolderViewActive(true);
    for (OverlayState *state : {overlays.imageInfo(), overlays.copy(), overlays.rename(),
                                overlays.colorAdjustments(), overlays.casSettings()})
      QVERIFY(!state->isOpen());
    QVERIFY(!overlays.isKeyboardOverlayOpen());

    overlays.toggleImageInfo();
    overlays.toggleCopy();
    overlays.toggleColorAdjustments();
    QVERIFY(!overlays.imageInfo()->isOpen());
    QVERIFY(!overlays.copy()->isOpen());
    QVERIFY(!overlays.colorAdjustments()->isOpen());

    overlays.setFolderViewActive(false);
    QVERIFY(overlays.imageInfo()->isOpen());
  }

  void renameInFolderViewHasABackdrop() {
    OverlayCoordinator overlays(defaultSettings());
    overlays.setFolderViewActive(true);
    overlays.toggleRename(u"a.png"_s);
    QVERIFY(overlays.rename()->isOpen());
    QVERIFY(overlays.renamePrompt()->backdrop());
    QCOMPARE(overlays.renamePrompt()->name(), u"a.png"_s);
    overlays.renamePrompt()->cancel();
    QVERIFY(!overlays.rename()->isOpen());
  }

  void copyNeedsADisplayedImageAndSwitchesMode() {
    OverlayCoordinator overlays(defaultSettings());
    QSignalSpy needed(&overlays, &OverlayCoordinator::copyTargetsNeeded);
    overlays.toggleCopy();
    QVERIFY(!overlays.copy()->isOpen());
    QVERIFY(!overlays.copy()->isCreated());

    overlays.setDocumentDisplayed(true);
    connect(&overlays, &OverlayCoordinator::copyTargetsNeeded, &overlays,
            [&overlays]() { overlays.copyTargets()->setTargets({u"C:/a"_s}); });
    overlays.toggleCopy();
    QVERIFY(overlays.copy()->isOpen());
    overlays.toggleMove();
    QVERIFY(overlays.copy()->isOpen());
    QCOMPARE(overlays.copyTargets()->mode(), CopyTargetsModel::Mode::Move);
    overlays.toggleMove();
    QVERIFY(!overlays.copy()->isOpen());
    QVERIFY(overlays.copy()->isCreated());
    QCOMPARE(needed.size(), 1);
  }

  void saveConfirmFollowsItsSettingAndThePanel() {
    UiSettingsSnapshot settings = settingsWith(false, true, SettingsEnums::PanelPosition::Bottom);
    OverlayCoordinator overlays(settings);
    overlays.setSaveConfirmVisible(true);
    QVERIFY(!overlays.saveConfirm()->isOpen());
    QVERIFY(overlays.isSaveConfirmAtTop());
    QVERIFY(overlays.isCopyAtTop());

    settings.overlays.showSaveOverlay = true;
    settings.panel.position = SettingsEnums::PanelPosition::Top;
    overlays.applySettings(settings);
    QVERIFY(!overlays.isSaveConfirmAtTop());
    QVERIFY(!overlays.isCopyAtTop());
    overlays.setSaveConfirmVisible(true);
    QVERIFY(overlays.saveConfirm()->isOpen());
    overlays.setSaveConfirmVisible(false);
    QVERIFY(!overlays.saveConfirm()->isOpen());
  }

  void adjustmentOverlaysOpenAtThePointer() {
    OverlayCoordinator overlays(defaultSettings());
    overlays.pointerMoved(QPointF(40, 60), false);
    overlays.toggleColorAdjustments();
    QCOMPARE(overlays.colorAdjustments()->anchor(), QPointF(40, 60));
    overlays.pointerMoved(QPointF(70, 80), false);
    overlays.toggleCasSettings();
    QCOMPARE(overlays.casSettings()->anchor(), QPointF(70, 80));
  }

  void casEditsSurviveAnUnchangedSnapshot() {
    UiSettingsSnapshot settings = defaultSettings();
    OverlayCoordinator overlays(settings);
    QSignalSpy edited(&overlays, &OverlayCoordinator::casParametersEdited);
    overlays.toggleCasSettings();
    overlays.casSettingsEditor()->setValue(CasSettingsEditor::Sharpening, 30);
    QCOMPARE(edited.size(), 1);
    overlays.toggleCasSettings();

    overlays.applySettings(settings);
    overlays.toggleCasSettings();
    QVERIFY(fuzzyEqual(overlays.casSettingsEditor()->parameters().sharpening, 0.3f));
    overlays.toggleCasSettings();

    settings.viewer.casSharpening = 0.7;
    overlays.applySettings(settings);
    overlays.toggleCasSettings();
    QVERIFY(fuzzyEqual(overlays.casSettingsEditor()->parameters().sharpening, 0.7f));
  }

  void fileInfoReachesRenameAndChrome() {
    OverlayCoordinator overlays(defaultSettings());
    overlays.setFileInfo(documentInfo());
    QCOMPARE(overlays.renamePrompt()->name(), u"photo.png"_s);
    QCOMPARE(overlays.fullscreenChrome()->positionText(), u"[ 3/10 ]"_s);
    overlays.setFolderViewActive(true);
    QCOMPARE(overlays.fullscreenChrome()->nameText(), u"No file opened."_s);
  }

  void metadataReachesTheImageInfo() {
    OverlayCoordinator overlays(defaultSettings());
    QVERIFY(overlays.imageInfoModel()->isEmpty());
    const QString longValue(ImageInfoModel::kStackedValueThreshold + 1, u'x');
    overlays.setMetadata({{u"Model"_s, u"X100"_s}, {u"Prompt"_s, longValue}});
    ImageInfoModel *model = overlays.imageInfoModel();
    QCOMPARE(model->rowCount(), 2);
    QCOMPARE(model->data(model->index(0), ImageInfoModel::NameRole).toString(), u"Model"_s);
    QVERIFY(!model->data(model->index(0), ImageInfoModel::StackedRole).toBool());
    QVERIFY(model->data(model->index(1), ImageInfoModel::StackedRole).toBool());
  }

  void pageNavigationTracksPagesAndDispatchesRequests() {
    OverlayCoordinator overlays(defaultSettings());
    PageNavigationController *nav = overlays.pageNavigation();
    QVERIFY(!nav->isVisible());

    ShellFileInfo multiPage = documentInfo();
    multiPage.pageIndex = 2;
    multiPage.pageCount = 5;
    overlays.setFileInfo(multiPage);

    QVERIFY(nav->isVisible());
    QCOMPARE(nav->pageIndex(), 2);
    QCOMPARE(nav->pageCount(), 5);
    QVERIFY(nav->hasPrevious());
    QVERIFY(nav->hasNext());

    QSignalSpy pageSpy(nav, &PageNavigationController::pageRequested);

    nav->prevPage();
    QCOMPARE(pageSpy.size(), 1);
    QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 1);

    nav->nextPage();
    QCOMPARE(pageSpy.size(), 1);
    QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 3);

    nav->firstPage();
    QCOMPARE(pageSpy.size(), 1);
    QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 0);

    nav->lastPage();
    QCOMPARE(pageSpy.size(), 1);
    QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 4);

    nav->seekToPage(3);
    QCOMPARE(pageSpy.size(), 1);
    QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 3);

    // Seeking to current page index does not dispatch redundant request
    nav->seekToPage(2);
    QCOMPARE(pageSpy.size(), 0);

    // Boundary checks on first page (page 0)
    multiPage.pageIndex = 0;
    overlays.setFileInfo(multiPage);
    QVERIFY(!nav->hasPrevious());
    QVERIFY(nav->hasNext());
    nav->prevPage();
    QCOMPARE(pageSpy.size(), 0);
    nav->firstPage();
    QCOMPARE(pageSpy.size(), 0);

    // Boundary checks on last page (page 4)
    multiPage.pageIndex = 4;
    overlays.setFileInfo(multiPage);
    QVERIFY(nav->hasPrevious());
    QVERIFY(!nav->hasNext());
    nav->nextPage();
    QCOMPARE(pageSpy.size(), 0);
    nav->lastPage();
    QCOMPARE(pageSpy.size(), 0);

    // Clamping of seekToPage
    nav->seekToPage(-10);
    QCOMPARE(pageSpy.size(), 1);
    QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 0);

    multiPage.pageIndex = 0;
    overlays.setFileInfo(multiPage);
    nav->seekToPage(999);
    QCOMPARE(pageSpy.size(), 1);
    QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 4);

    // Scrubbing timer control and immediate seek dispatch
    QVERIFY(nav->isShown());
    QVERIFY(nav->isHideTimerActive());
    nav->onScrubbingStarted();
    QVERIFY(nav->isScrubbing());
    QVERIFY(!nav->isHideTimerActive());

    nav->seekToPage(2);
    QCOMPARE(pageSpy.size(), 1);
    QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 2);

    nav->onScrubbingFinished();
    QVERIFY(!nav->isScrubbing());
    QVERIFY(nav->isHideTimerActive());

    // Flag cleanup on loss of visibility
    nav->onScrubbingStarted();
    QVERIFY(nav->isScrubbing());
    overlays.setFolderViewActive(true);
    QVERIFY(!nav->isVisible());
    QVERIFY(!nav->isScrubbing());
    QVERIFY(!nav->isHideTimerActive());
  }
};

int runOverlayTests(int argc, char **argv) {
  OverlayTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_overlays.moc"
