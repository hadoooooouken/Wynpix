#include <QGuiApplication>

#include <memory>

#include "settings.h"
#include "testsuites.h"
#include "utils/actions.h"
#include "utils/inputmap.h"

namespace {
// Owns the services the tested code reaches through their globals
// (ShortcutMap, ShortcutBuilder, ImageLib, Settings) for the whole run, as
// AppServices does in the application.
class TestServices {
public:
  TestServices() {
    mInputMap = std::make_unique<InputMap>();
    inputMap = mInputMap.get();
    mActions = std::make_unique<Actions>();
    appActions = mActions.get();
    mSettings = std::make_unique<Settings>();
    settings = mSettings.get();
    mSettings->init();
  }
  ~TestServices() {
    mSettings.reset();
    settings = nullptr;
    mActions.reset();
    appActions = nullptr;
    mInputMap.reset();
    inputMap = nullptr;
  }

  TestServices(const TestServices &) = delete;
  TestServices &operator=(const TestServices &) = delete;

private:
  std::unique_ptr<InputMap> mInputMap;
  std::unique_ptr<Actions> mActions;
  std::unique_ptr<Settings> mSettings;
};
} // namespace

// Runs every suite, so one failing suite does not hide the others; the exit
// code is non-zero when any suite failed. QMovie (AnimationPlayer) needs a
// QGuiApplication; CTest runs the suites on the offscreen platform.
int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  const TestServices services;
  int status = 0;
  status |= runWynpixTests(argc, argv);
  status |= runViewTransformTests(argc, argv);
  status |= runTileGridTests(argc, argv);
  status |= runImageFilterTests(argc, argv);
  status |= runColorTransformTests(argc, argv);
  status |= runAnimationPlayerTests(argc, argv);
  status |= runViewportInteractionTests(argc, argv);
  status |= runImageViewportControllerTests(argc, argv);
  status |= runWindowStateTests(argc, argv);
  status |= runSingleInstanceTests(argc, argv);
  status |= runWindowTitleTests(argc, argv);
  status |= runQuickShellTests(argc, argv);
  status |= runDecodedPixelsTests(argc, argv);
  status |= runDecodeBudgetTests(argc, argv);
  status |= runUpscaleDecisionTests(argc, argv);
  status |= runDeviceLossPolicyTests(argc, argv);
  status |= runUiMetricsTests(argc, argv);
  status |= runOverlayTests(argc, argv);
  status |= runThumbnailStripTests(argc, argv);
  status |= runStripMasonryTests(argc, argv);
  status |= runThumbnailCacheTests(argc, argv);
  status |= runThumbnailGeometryTests(argc, argv);
  status |= runThumbnailTaskRegistryTests(argc, argv);
  status |= runFolderViewTests(argc, argv);
  status |= runContextMenuTests(argc, argv);
  status |= runCropTests(argc, argv);
  status |= runSvgRasterizerTests(argc, argv);
  status |= runDialogTests(argc, argv);
  status |= runSettingsEditorTests(argc, argv);
  status |= runBatchPrintTests(argc, argv);
  status |= runViewerTogglesTests(argc, argv);
  status |= runNavigationThrottleTests(argc, argv);
  status |= runRenderErrorChannelTests(argc, argv);
  status |= runHdrSourceTests(argc, argv);
  status |= runSettingsValueMappingTests(argc, argv);
  status |= runImageLibTests(argc, argv);
  status |= runApngTests(argc, argv);
  status |= runColdStartWindowTests(argc, argv);
  status |= runComfyJsonSanitizerTests(argc, argv);
  status |= runFileOperationsTests(argc, argv);
  status |= runTrashUndoTests(argc, argv);
  status |= runClipboardTests(argc, argv);
  status |= runFolderTabsTests(argc, argv);
  status |= runPageOverviewTests(argc, argv);
  status |= runAppTranslatorTests(argc, argv);
  return status;
}
