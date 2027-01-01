#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <utility>

#include "appservices.h"
#include "components/actionmanager/actionmanager.h"
#include "components/cache/thumbnailcache.h"
#include "components/cache/thumbnailsourcestamp.h"
#include "components/directorymodel.h"
#include "components/directorypresenter.h"
#include "components/foldertabs/tabmanager.h"
#include "components/foldertabs/tabstate.h"
#include "components/thumbnailer/thumbnailer.h"
#include "components/thumbnailer/thumbnailerrunnable.h"
#include "components/viewmode/viewmodecontroller.h"
#include "core.h"
#include "gui/idirectoryview.h"
#include "gui/ports/uievents.h"
#include "gui/ports/uiports.h"
#include "gui/quick/adapters/actionmanagerdispatcher.h"
#include "gui/quick/adapters/bridgesnapshots.h"
#include "gui/quick/adapters/directoryviewadapter.h"
#include "gui/quick/adapters/quickfolderviewactions.h"
#include "gui/quick/adapters/quickmainwindowcontroller.h"
#include "gui/quick/ui/crop/cropcontroller.h"
#include "gui/quick/ui/folderview/foldergridcontroller.h"
#include "gui/quick/ui/folderview/folderviewcontroller.h"
#include "gui/quick/ui/imageviewportcontroller.h"
#include "gui/quick/ui/mainwindowshell.h"
#include "gui/quick/ui/menus/contextmenumodel.h"
#include "gui/quick/ui/overlays/fullscreenchromecontroller.h"
#include "gui/quick/ui/overlays/notificationoverlaymodel.h"
#include "gui/quick/ui/overlays/overlaycoordinator.h"
#include "gui/quick/ui/thumbnails/thumbnailpanelcontroller.h"
#include "gui/settingseditor/settingsvaluemapping.h"
#include "settings.h"
#include "utils/winvideothumbnail.h"

namespace {
using namespace Qt::StringLiterals;

constexpr int kWaitMs = 4000;

void writeTinyPng(const QString &path, const QSize &size = {16, 16}) {
  QImage img(size, QImage::Format_RGB32);
  img.fill(Qt::darkCyan);
  QVERIFY2(img.save(path, "PNG"), qPrintable(path));
}

void writeDummyFile(const QString &path) {
  QFile f(path);
  QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(path));
  f.write("video-placeholder");
  f.close();
}

class RecordingDirectoryView final : public IDirectoryView {
public:
  int totalCount = 0;
  int dirCount = 0;
  QList<int> videoItems;
  QList<int> selectedIndices;
  int focusedIndex = -1;
  QList<int> insertedIndices;
  QList<int> removedIndices;
  QList<int> reloadedIndices;
  QString directoryPath;
  bool wantsImageSizes = false;
  QList<QSize> lastKnownSizes;

  void populate(int count, int dirs = 0, const QList<QSize> &knownSizes = {}) override {
    totalCount = count;
    dirCount = dirs;
    lastKnownSizes = knownSizes;
    videoItems.clear();
  }
  void setThumbnail(int, std::shared_ptr<Thumbnail>) override {}
  void setThumbnailUnavailable(int, QSize) override {}
  void select(QList<int> indices) override { selectedIndices = std::move(indices); }
  void select(int index) override { selectedIndices = {index}; }
  void focusOn(int index) override { focusedIndex = index; }
  void focusOnSelection() override {
    focusedIndex = selectedIndices.isEmpty() ? -1 : selectedIndices.constLast();
  }
  QList<int> selection() override { return selectedIndices; }
  void setDirectoryPath(QString path) override { directoryPath = std::move(path); }
  void insertItem(int index) override {
    ++totalCount;
    insertedIndices.append(index);
  }
  void removeItem(int index) override {
    if (totalCount > 0)
      --totalCount;
    removedIndices.append(index);
    videoItems.removeAll(index);
  }
  void reloadItem(int index) override { reloadedIndices.append(index); }
  void setDragHover(int) override {}
  void setDirCount(int count) override { dirCount = count; }
  void setVideoItems(const QList<int> &indices) override { videoItems = indices; }
  void setItemVideo(int pos, bool isVideo) override {
    if (isVideo && !videoItems.contains(pos))
      videoItems.append(pos);
    else if (!isVideo)
      videoItems.removeAll(pos);
  }
  bool imageSizesWanted() const override { return wantsImageSizes; }

  void itemActivated(int) override {}
  void thumbnailsRequested(QList<ThumbnailItemRequest>, bool, bool) override {}
  void draggedOut() override {}
  void draggedOver(int) override {}
  void droppedInto(QList<QUrl>, QObject *, int, Qt::DropAction) override {}
  void backRequested() override {}
  void forwardRequested() override {}
};

class FakeNotifications final : public INotificationPort {
public:
  QList<NotificationRequest> notifications;
  void showNotification(const NotificationRequest &request) override {
    notifications.append(request);
  }
  void hideNotifications() override {}
};

class FakeDialogs final : public IDialogPort {
public:
  bool autoConfirm = true;
  QList<QSize> resizeRequests;
  std::optional<ResizeRequest> resizeResponse;

  ConfirmationResult confirm(const ConfirmationRequest &) override {
    return {.accepted = autoConfirm};
  }
  FileReplaceDecision resolveFileReplace(const FileReplaceRequest &) override {
    return {};
  }
  SavePathResult requestSavePath(const SavePathRequest &) override { return {}; }
  std::optional<ResizeRequest> requestResize(QSize initialSize) override {
    resizeRequests.append(initialSize);
    return resizeResponse;
  }
  TextInputResult requestText(const TextInputRequest &) override { return {}; }
  BatchConversionResult runBatchConverter(const BatchConversionRequest &) override {
    return {};
  }
  void print(const PrintRequest &) override {}
};

class FakeViewer final : public IViewerPort {
public:
  QString lastShownPath;
  int closeCount = 0;

  void showImage(std::shared_ptr<const QImage>, const QString &filePath) override {
    lastShownPath = filePath;
  }
  void showAnimation(const QString &filePath, const QString &, QSize) override {
    lastShownPath = filePath;
  }
  void closeImage() override {
    ++closeCount;
    lastShownPath.clear();
  }
  void showPreview(const QImage &, QSize) override {}
  void setLoopPlayback(bool) override {}
  void showUpscaledCrop(const QImage &, const QRect &) override {}
  void hideUpscaledCrop() override {}
  void refreshScaling() override {}
  QRect visibleOriginalImageRect() const override { return {}; }
  float currentScale() const override { return 1.0f; }
  float devicePixelRatio() const override { return 1.0f; }
  bool isBusyInteracting() const override { return false; }
  bool isRenderingSettled() const override { return true; }
  bool panoramaMode() const override { return false; }
};

class FakeShell final : public IShellPort {
public:
  QString directoryPath;
  bool folderViewHasImages = true;
  int hasImagesUpdates = 0;
  ShellFileInfo lastInfo;
  std::optional<TabState> restoredTab;
  int loadInitialRestoredTabCalls = 0;
  std::function<void(const TabState &)> onLoadInitialRestoredTab;
  std::function<bool()> hasRestoredTabsFn;
  std::function<void(const QString &, bool)> activateOrOpenTabForPathFn;
  std::function<std::optional<TabState>()> activeTabStateFn;
  std::function<void(const QString &, const QStringList &, const QStringList &)>
      syncActiveTabNavigationFn;
  std::function<void(quint64, bool, const QString &)> setActiveTabErrorFn;
  std::function<void(const TabState &)> applyTabViewStateFn;

  void setDirectoryPath(const QString &path) override { directoryPath = path; }
  void setFolderViewHasImages(bool hasImages) override {
    folderViewHasImages = hasImages;
    ++hasImagesUpdates;
  }
  void setCurrentInfo(const ShellFileInfo &info) override { lastInfo = info; }
  void setMetadata(const MetadataEntries &) override {}
  void setTrashUndoState(const TrashUndoState &) override {}
  void notifySortingChanged(SortingMode) override {}
  void notifyFolderSortingChanged(SortingMode) override {}
  void refreshFolderTree(const QString &) override {}
  void setSaveOverlayVisible(bool) override {}
  bool isCropPanelActive() const override { return false; }
  void toggleCropPanel() override {}
  void toggleFullscreenInfoBar() override {}
  void toggleRenamePrompt(const QString &, const QString & = {}) override {}
  bool hasRestoredTabs() const override {
    return hasRestoredTabsFn ? hasRestoredTabsFn() : restoredTab.has_value();
  }
  void loadInitialRestoredTab() override {
    ++loadInitialRestoredTabCalls;
    if (onLoadInitialRestoredTab) {
      const std::optional<TabState> tab = activeTabState();
      if (tab.has_value())
        onLoadInitialRestoredTab(*tab);
    }
  }
  void activateOrOpenTabForPath(const QString &dirPath, bool loadDirectory) override {
    if (activateOrOpenTabForPathFn)
      activateOrOpenTabForPathFn(dirPath, loadDirectory);
  }
  void openFolderInNewTab(const QString &, bool, int) override {}
  std::optional<TabState> activeTabState() const override {
    return activeTabStateFn ? activeTabStateFn() : restoredTab;
  }
  void syncActiveTabNavigation(const QString &path, const QStringList &backStack,
                               const QStringList &forwardStack) override {
    if (syncActiveTabNavigationFn)
      syncActiveTabNavigationFn(path, backStack, forwardStack);
  }
  void setActiveTabError(quint64 tabId, bool hasError, const QString &message) override {
    if (setActiveTabErrorFn)
      setActiveTabErrorFn(tabId, hasError, message);
  }
  int folderViewFirstVisibleIndex() const override { return 0; }
  qreal folderViewScrollOffset() const override { return 0.0; }
  void saveTabScrollAndSelection(quint64, const QString &, qreal,
                                 const QStringList &) override {}
  void applyTabViewState(const TabState &tab) override {
    if (applyTabViewStateFn)
      applyTabViewStateFn(tab);
  }
  void restoreFolderViewScroll(int, qreal) override {}
  void persistTabSession() override {}
};

class FakeWindow final : public IWindowPort {
public:
  bool visible = true;
  bool revealed = false;

  void showWindow() override { visible = true; }
  void hideWindow() override { visible = false; }
  bool isWindowVisible() const override { return visible; }
  void setWindowConcealed(bool concealed) override {
    if (concealed)
      revealed = false;
  }
  void revealWindowAfterComposition() override { revealed = true; }
  bool isWindowMinimized() const override { return false; }
  void raiseAndActivateWindow() override {}
  void saveWindowGeometry() override {}
};

class FakeViewMode final : public IViewModePort {
public:
  ViewMode mode = MODE_DOCUMENT;
  int enableFolderViewCalls = 0;

  ViewMode currentViewMode() const override { return mode; }
  void enableDocumentView() override { mode = MODE_DOCUMENT; }
  void enableFolderView() override {
    ++enableFolderViewCalls;
    mode = MODE_FOLDERVIEW;
  }
};

struct CoreHarness {
  FakeNotifications notifications;
  FakeDialogs dialogs;
  FakeViewer viewer;
  FakeShell shell;
  FakeWindow window;
  FakeViewMode viewMode;
  UiEvents events;
  std::shared_ptr<RecordingDirectoryView> thumbView =
      std::make_shared<RecordingDirectoryView>();
  std::shared_ptr<RecordingDirectoryView> folderView =
      std::make_shared<RecordingDirectoryView>();
  std::unique_ptr<Core> core;

  CoreHarness() {
    UiPorts ports{
        .notifications = notifications,
        .dialogs = dialogs,
        .viewer = viewer,
        .shell = shell,
        .window = window,
        .viewMode = viewMode,
        .events = events,
        .thumbnailPanelView = thumbView,
        .folderView = folderView,
    };
    core = std::make_unique<Core>(ports);
  }
};

} // namespace

class CoreVideoTests : public QObject {
  Q_OBJECT

private slots:
  void init() {
    settings->setShowVideoFiles(true);
    settings->setSortingMode(SORT_NAME);
    settings->setFolderEndAction(FOLDER_END_NO_ACTION);
    settings->setConfirmDelete(false);
    settings->setConfirmTrash(false);
  }

  void videoThumbnailKeepsUnscaledFrameSizeAcrossTargetsAndCrop() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString videoPath = dir.filePath(u"clip.mp4"_s);
    writeDummyFile(videoPath);
    const std::optional<ThumbnailSourceStamp> stamp = ThumbnailSourceStamp::fromPath(videoPath);
    QVERIFY(stamp.has_value());

    const int savedResolution = settings->thumbnailResolution();
    const bool savedAutoResolution = settings->autoThumbnailResolution();
    const auto restoreSettings = qScopeGuard([&]() {
      settings->setThumbnailResolution(savedResolution);
      settings->setAutoThumbnailResolution(savedAutoResolution);
    });
    settings->setThumbnailResolution(256);
    settings->setAutoThumbnailResolution(true);

    // Explicit sourceSize overrides both missing metadata (0x0) and scaled image dimensions.
    QImage scaledVideo(QSize(304, 171), QImage::Format_RGB32);
    scaledVideo.fill(Qt::darkGray);
    scaledVideo.setText(u"originalWidth"_s, u"0"_s);
    scaledVideo.setText(u"originalHeight"_s, u"0"_s);
    const Thumbnail explicitThumb(u"clip.mp4"_s, QString(), QSize(304, 171), scaledVideo,
                                  QSize(512, 288));
    QCOMPARE(explicitThumb.sourceSize(), QSize(512, 288));
    const Thumbnail fallbackThumb(u"clip.mp4"_s, QString(), QSize(304, 171), scaledVideo);
    QCOMPARE(fallbackThumb.sourceSize(), QSize(304, 171));

    // Seed the thumbnail cache with an unscaled 512x288 video bucket frame.
    ThumbnailCache cache(dir.filePath(u"thumbnails.db"_s));
    QImage bucketFrame(QSize(512, 288), QImage::Format_RGB32);
    bucketFrame.fill(Qt::darkBlue);
    bucketFrame.setText(u"originalWidth"_s, u"0"_s);
    bucketFrame.setText(u"originalHeight"_s, u"0"_s);
    bucketFrame.setText(u"label"_s,
                        ThumbnailerRunnable::formatVideoCacheLabel(
                            WinVideoThumbnail::kMediumBucketPx, false));
    const QString cacheId = QString::fromLatin1(
        QCryptographicHash::hash((videoPath + QString::number(256)).toUtf8(),
                                 QCryptographicHash::Md5)
            .toHex());
    cache.storeDecodedThumbnail(cacheId, *stamp, bucketFrame, false, false, false, 0, 0);

    const auto runFor = [&](QSize targetSize, bool crop) {
      ThumbnailRequest req;
      req.cache = &cache;
      req.path = videoPath;
      req.sourceStamp = stamp;
      req.targetSize = targetSize;
      req.crop = crop;
      return ThumbnailerRunnable::generate(req);
    };

    const ThumbnailTaskResult first = runFor(QSize(319, 180), false);
    QVERIFY(first.thumbnail != nullptr);
    QCOMPARE(first.thumbnail->image().size(), QSize(319, 179));
    QCOMPARE(first.thumbnail->sourceSize(), QSize(512, 288));

    const ThumbnailTaskResult second = runFor(QSize(304, 171), false);
    QVERIFY(second.thumbnail != nullptr);
    QCOMPARE(second.thumbnail->image().size(), QSize(304, 171));
    QCOMPARE(second.thumbnail->sourceSize(), QSize(512, 288));

    const ThumbnailTaskResult cropped = runFor(QSize(180, 180), true);
    QVERIFY(cropped.thumbnail != nullptr);
    QCOMPARE(cropped.thumbnail->image().size(), QSize(180, 180));
    QCOMPARE(cropped.thumbnail->sourceSize(), QSize(512, 288));
  }

  void thumbnailVideoCacheHelpersAndEffectiveBucket() {
    // Round-trip formatting and parsing.
    const QString label256 =
        ThumbnailerRunnable::formatVideoCacheLabel(WinVideoThumbnail::kSmallBucketPx, false);
    QCOMPARE(label256, u"[v:256]"_s);
    const auto parsed256 = ThumbnailerRunnable::parseVideoCacheLabel(label256);
    QVERIFY(parsed256.has_value());
    QCOMPARE(parsed256->bucket, 256);
    QCOMPARE(parsed256->capped, false);
    QVERIFY(!parsed256->durationMs.has_value());

    const QString label512Capped =
        ThumbnailerRunnable::formatVideoCacheLabel(WinVideoThumbnail::kMediumBucketPx, true);
    QCOMPARE(label512Capped, u"[v:512c]"_s);
    const auto parsed512Capped = ThumbnailerRunnable::parseVideoCacheLabel(label512Capped);
    QVERIFY(parsed512Capped.has_value());
    QCOMPARE(parsed512Capped->bucket, 512);
    QCOMPARE(parsed512Capped->capped, true);
    QVERIFY(!parsed512Capped->durationMs.has_value());

    const QString label256WithDuration =
        ThumbnailerRunnable::formatVideoCacheLabel(WinVideoThumbnail::kSmallBucketPx, false, 65000);
    QCOMPARE(label256WithDuration, u"[v:256;d:65000]"_s);
    const auto parsed256WithDuration =
        ThumbnailerRunnable::parseVideoCacheLabel(label256WithDuration);
    QVERIFY(parsed256WithDuration.has_value());
    QCOMPARE(parsed256WithDuration->bucket, 256);
    QCOMPARE(parsed256WithDuration->capped, false);
    QCOMPARE(parsed256WithDuration->durationMs, std::optional<qint64>(65000));

    const QString label512CappedWithDuration =
        ThumbnailerRunnable::formatVideoCacheLabel(WinVideoThumbnail::kMediumBucketPx, true, 3661000);
    QCOMPARE(label512CappedWithDuration, u"[v:512c;d:3661000]"_s);
    const auto parsed512CappedWithDuration =
        ThumbnailerRunnable::parseVideoCacheLabel(label512CappedWithDuration);
    QVERIFY(parsed512CappedWithDuration.has_value());
    QCOMPARE(parsed512CappedWithDuration->bucket, 512);
    QCOMPARE(parsed512CappedWithDuration->capped, true);
    QCOMPARE(parsed512CappedWithDuration->durationMs, std::optional<qint64>(3661000));

    // Non-positive durations are omitted from cache labels.
    QCOMPARE(
        ThumbnailerRunnable::formatVideoCacheLabel(WinVideoThumbnail::kSmallBucketPx, false, 0),
        u"[v:256]"_s);
    QCOMPARE(
        ThumbnailerRunnable::formatVideoCacheLabel(WinVideoThumbnail::kSmallBucketPx, false, -5),
        u"[v:256]"_s);

    // Invalid inputs are rejected.
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u""_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"1920x1080"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"[v:]"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"[v:0]"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"[v:-10]"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"[v:abc]"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"v:256]"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"[v:256;d:]"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"[v:256;d:0]"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"[v:256;d:-5]"_s).has_value());
    QVERIFY(!ThumbnailerRunnable::parseVideoCacheLabel(u"[v:256;d:abc]"_s).has_value());

    // Duration formatting truncates to whole seconds before splitting into H/M/S.
    QCOMPARE(WinVideoThumbnail::formatDuration(-1000), QString());
    QCOMPARE(WinVideoThumbnail::formatDuration(0), QString());
    QCOMPARE(WinVideoThumbnail::formatDuration(999), QString());
    QCOMPARE(WinVideoThumbnail::formatDuration(1000), u"0:01"_s);
    QCOMPARE(WinVideoThumbnail::formatDuration(59999), u"0:59"_s);
    QCOMPARE(WinVideoThumbnail::formatDuration(60000), u"1:00"_s);
    QCOMPARE(WinVideoThumbnail::formatDuration(245000), u"4:05"_s);
    QCOMPARE(WinVideoThumbnail::formatDuration(3912000), u"1:05:12"_s);

    // Sufficiency rules.
    QVERIFY(ThumbnailerRunnable::isVideoCacheSufficient({256, false}, 256));
    QVERIFY(!ThumbnailerRunnable::isVideoCacheSufficient({256, false}, 512));
    QVERIFY(ThumbnailerRunnable::isVideoCacheSufficient({512, false}, 256));
    QVERIFY(ThumbnailerRunnable::isVideoCacheSufficient({512, false}, 512));
    QVERIFY(!ThumbnailerRunnable::isVideoCacheSufficient({512, false}, 1024));
    QVERIFY(ThumbnailerRunnable::isVideoCacheSufficient({256, true}, 1024));
    QVERIFY(ThumbnailerRunnable::isVideoCacheSufficient({512, true}, 1024));

    // SIIGBF_BIGGERSIZEOK effective bucket upgrades so zoom does not re-query Shell.
    QCOMPARE(ThumbnailerRunnable::effectiveVideoBucket(256, 256), 256);
    QCOMPARE(ThumbnailerRunnable::effectiveVideoBucket(256, 160), 256);
    QCOMPARE(ThumbnailerRunnable::effectiveVideoBucket(256, 640), 512);
    QCOMPARE(ThumbnailerRunnable::effectiveVideoBucket(256, 1280), 1024);
    QCOMPARE(ThumbnailerRunnable::effectiveVideoBucket(512, 320), 512);
    QCOMPARE(ThumbnailerRunnable::effectiveVideoBucket(512, 1024), 1024);
    QCOMPARE(ThumbnailerRunnable::effectiveVideoBucket(1024, 640), 1024);
  }

  void directoryPresenterExcludesVideosAndTracksRemovalsAndRenames() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString a = dir.filePath(u"01_a.png"_s);
    const QString b = dir.filePath(u"02_b.mp4"_s);
    const QString c = dir.filePath(u"03_c.png"_s);
    const QString d = dir.filePath(u"04_d.mkv"_s);
    const QString e = dir.filePath(u"05_e.png"_s);
    writeTinyPng(a);
    writeDummyFile(b);
    writeTinyPng(c);
    writeDummyFile(d);
    writeTinyPng(e);

    auto model = std::make_shared<DirectoryModel>();
    model->setSortingMode(SORT_NAME);
    model->setShowVideoFiles(true);
    QSignalSpy loadedSpy(model.get(), &DirectoryModel::loaded);
    QVERIFY(model->setDirectory(dir.path()));
    QTRY_COMPARE_WITH_TIMEOUT(loadedSpy.count(), 1, kWaitMs);
    QCOMPARE(model->fileCount(), 5);
    QCOMPARE(model->imageCount(), 3);

    auto view = std::make_shared<RecordingDirectoryView>();
    DirectoryPresenter presenter;
    presenter.setShowVideos(false);
    presenter.setView(view);
    presenter.setModel(model);
    QCOMPARE(view->totalCount, 3);
    QVERIFY(view->videoItems.isEmpty());
    QCOMPARE(presenter.pathAtViewIndex(0), a);
    QCOMPARE(presenter.pathAtViewIndex(1), c);
    QCOMPARE(presenter.pathAtViewIndex(2), e);

    // Removing a video must not affect the image-only view.
    FileOpResult opResult = FileOpResult::SUCCESS;
    model->removeFile(d, false, opResult);
    QCOMPARE(opResult, FileOpResult::SUCCESS);
    QCOMPARE(model->fileCount(), 4);
    QCOMPARE(model->imageCount(), 3);
    QCOMPARE(view->totalCount, 3);
    QVERIFY(view->removedIndices.isEmpty());

    // Removing c.png (file index 2, image index 1) removes view index 1.
    model->removeFile(c, false, opResult);
    QCOMPARE(opResult, FileOpResult::SUCCESS);
    QCOMPARE(model->imageCount(), 2);
    QCOMPARE(view->totalCount, 2);
    QCOMPARE(view->removedIndices, QList<int>{1});
    QCOMPARE(presenter.pathAtViewIndex(0), a);
    QCOMPARE(presenter.pathAtViewIndex(1), e);

    // Renaming a video into an image extension adds it to the view cleanly.
    model->renameEntry(b, u"02_b.png"_s, false, opResult);
    QCOMPARE(opResult, FileOpResult::SUCCESS);
    QCOMPARE(model->imageCount(), 3);
    QCOMPARE(view->totalCount, 3);
    QVERIFY(view->videoItems.isEmpty());
    QCOMPARE(presenter.pathAtViewIndex(0), a);
    QCOMPARE(presenter.pathAtViewIndex(1), dir.filePath(u"02_b.png"_s));
    QCOMPARE(presenter.pathAtViewIndex(2), e);

    // Renaming an image into a video extension removes it from the view cleanly.
    model->renameEntry(e, u"05_e.mp4"_s, false, opResult);
    QCOMPARE(opResult, FileOpResult::SUCCESS);
    QCOMPARE(model->imageCount(), 2);
    QCOMPARE(view->totalCount, 2);
    QVERIFY(view->videoItems.isEmpty());
    QCOMPARE(presenter.pathAtViewIndex(0), a);
    QCOMPARE(presenter.pathAtViewIndex(1), dir.filePath(u"02_b.png"_s));
  }

  void directoryPresenterReusesCachedVideoSizesOnReload() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString videoPath = dir.filePath(u"01_clip.mp4"_s);
    writeDummyFile(videoPath);

    auto model = std::make_shared<DirectoryModel>();
    model->setSortingMode(SORT_NAME);
    model->setShowVideoFiles(true);
    QSignalSpy loadedSpy(model.get(), &DirectoryModel::loaded);
    QVERIFY(model->setDirectory(dir.path()));
    QTRY_COMPARE_WITH_TIMEOUT(loadedSpy.count(), 1, kWaitMs);

    auto thumbnailer = std::make_shared<Thumbnailer>();
    auto view = std::make_shared<RecordingDirectoryView>();
    view->wantsImageSizes = true;

    DirectoryPresenter presenter;
    presenter.setShowVideos(true);
    presenter.setThumbnailer(thumbnailer);
    presenter.setView(view);
    presenter.setModel(model);

    QCOMPARE(view->lastKnownSizes.size(), 1);
    QVERIFY(!view->lastKnownSizes.at(0).isValid());

    QImage scaledVideo(QSize(304, 171), QImage::Format_RGB32);
    scaledVideo.fill(Qt::darkBlue);
    auto thumb = std::make_shared<Thumbnail>(
        u"01_clip.mp4"_s, QString(), QSize(304, 171), scaledVideo, QSize(512, 288));
    emit thumbnailer->thumbnailReady(thumb, videoPath);

    // Simulating switching back to the tab: cached video frame size must be
    // supplied immediately in populate() knownSizes to prevent masonry reflow.
    presenter.reloadModel();
    QCOMPARE(view->lastKnownSizes.size(), 1);
    QCOMPARE(view->lastKnownSizes.at(0), QSize(512, 288));

    // Modifying the video invalidates its cached frame size.
    emit model->fileModified(videoPath);
    presenter.reloadModel();
    QCOMPARE(view->lastKnownSizes.size(), 1);
    QVERIFY(!view->lastKnownSizes.at(0).isValid());
  }

  void coreRefusesViewerForVideoOnlyFolder() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeDummyFile(dir.filePath(u"clip1.mp4"_s));
    writeDummyFile(dir.filePath(u"clip2.mkv"_s));

    CoreHarness harness;
    QVERIFY(harness.core->loadPath(dir.path()));
    QTRY_COMPARE_WITH_TIMEOUT(harness.folderView->totalCount, 2, kWaitMs);
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
    QVERIFY(!harness.shell.folderViewHasImages);

    emit actionManager->documentView();
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
    QVERIFY(harness.viewer.lastShownPath.isEmpty());
  }

  void coreViewerNavigationCounterFocusReturnAndLastImageRemoval() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString img1 = dir.filePath(u"01_a.png"_s);
    const QString vid1 = dir.filePath(u"02_clip.mp4"_s);
    const QString img2 = dir.filePath(u"03_b.png"_s);
    const QString vid2 = dir.filePath(u"04_vid.mkv"_s);
    const QString img3 = dir.filePath(u"05_c.png"_s);
    writeTinyPng(img1, {24, 16});
    writeDummyFile(vid1);
    writeTinyPng(img2, {32, 20});
    writeDummyFile(vid2);
    writeTinyPng(img3, {40, 24});

    CoreHarness harness;
    QVERIFY(harness.core->loadPath(dir.path()));
    QTRY_COMPARE_WITH_TIMEOUT(harness.folderView->totalCount, 5, kWaitMs);
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
    QCOMPARE(harness.thumbView->totalCount, 3);
    QVERIFY(harness.shell.folderViewHasImages);

    // Mixed selection (video + image) with focus on the video:
    // showResizeDialog() must pick the first image rather than aborting.
    harness.folderView->select(QList<int>{1, 2});
    harness.folderView->focusOn(1);
    emit actionManager->resize();
    QTRY_COMPARE_WITH_TIMEOUT(harness.dialogs.resizeRequests.count(), 1, kWaitMs);
    QCOMPARE(harness.dialogs.resizeRequests.constFirst(), QSize(32, 20));

    // Enter Viewer: starts on first image (img1), counter excludes videos (1 / 3).
    harness.folderView->select(QList<int>{});
    emit actionManager->documentView();
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, img1, kWaitMs);
    QCOMPARE(harness.shell.lastInfo.index, 0);
    QCOMPARE(harness.shell.lastInfo.fileCount, 3);

    // nextImage skips vid1 -> img2 (index 1 / 3).
    emit actionManager->nextImage();
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, img2, kWaitMs);
    QCOMPARE(harness.shell.lastInfo.index, 1);
    QCOMPARE(harness.shell.lastInfo.fileCount, 3);

    // nextImage skips vid2 -> img3 (index 2 / 3).
    emit actionManager->nextImage();
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, img3, kWaitMs);
    QCOMPARE(harness.shell.lastInfo.index, 2);
    QCOMPARE(harness.shell.lastInfo.fileCount, 3);

    // prevImage skips vid2 -> img2 (index 1 / 3).
    emit actionManager->prevImage();
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, img2, kWaitMs);
    QCOMPARE(harness.shell.lastInfo.index, 1);
    QCOMPARE(harness.shell.lastInfo.fileCount, 3);

    // jumpToFirst -> img1 (index 0 / 3).
    emit actionManager->jumpToFirst();
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, img1, kWaitMs);
    QCOMPARE(harness.shell.lastInfo.index, 0);
    QCOMPARE(harness.shell.lastInfo.fileCount, 3);

    // jumpToLast -> img3 (index 2 / 3).
    emit actionManager->jumpToLast();
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, img3, kWaitMs);
    QCOMPARE(harness.shell.lastInfo.index, 2);
    QCOMPARE(harness.shell.lastInfo.fileCount, 3);

    // Returning to Folder View focuses img3's real folder index (4, not 2).
    emit actionManager->folderView();
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
    QCOMPARE(harness.folderView->focusedIndex, 4);

    // Re-enter Viewer and delete all 3 images one by one while 2 videos remain.
    emit actionManager->documentView();
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, img3, kWaitMs);
    emit actionManager->removeFile();
    QTRY_COMPARE_WITH_TIMEOUT(harness.thumbView->totalCount, 2, kWaitMs);
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);

    emit actionManager->removeFile();
    QTRY_COMPARE_WITH_TIMEOUT(harness.thumbView->totalCount, 1, kWaitMs);
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);

    emit actionManager->removeFile();
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW, kWaitMs);
    QCOMPARE(harness.thumbView->totalCount, 0);
    QCOMPARE(harness.folderView->totalCount, 2);
    QVERIFY(!harness.shell.folderViewHasImages);
  }

  void standbyResumeWithEmptyPathRestoresFolderViewForSavedTab() {
    const bool savedRememberLastSession = settings->rememberLastSession();
    const QByteArray savedFolderTabSession = settings->folderTabSession();
    const auto restoreSettings = qScopeGuard([&]() {
      settings->setRememberLastSession(savedRememberLastSession);
      settings->setFolderTabSession(savedFolderTabSession);
    });

    settings->setRememberLastSession(true);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString imgPath = dir.filePath(u"01_a.png"_s);
    writeTinyPng(imgPath, {32, 20});

    CoreHarness harness;
    TabState tab;
    tab.id = 1;
    tab.path = dir.path();
    harness.shell.restoredTab = tab;

    ViewMode viewModeDuringTabLoad = MODE_DOCUMENT;
    harness.shell.onLoadInitialRestoredTab = [&](const TabState &activeTab) {
      viewModeDuringTabLoad = harness.viewMode.currentViewMode();
      emit harness.events.tabLoadRequested(0, activeTab);
    };

    // Cold-start path: already in MODE_FOLDERVIEW, so loadDefaultPath() must
    // not emit a redundant enableFolderView() call.
    harness.viewMode.mode = MODE_FOLDERVIEW;
    harness.viewMode.enableFolderViewCalls = 0;
    QVERIFY(harness.core->loadDefaultPath());
    QCOMPARE(harness.viewMode.enableFolderViewCalls, 0);
    QCOMPARE(harness.shell.loadInitialRestoredTabCalls, 1);
    QTRY_COMPARE_WITH_TIMEOUT(harness.folderView->totalCount, 1, kWaitMs);

    // Open a file in viewer, suspend to standby, then wake with an empty path.
    harness.shell.loadInitialRestoredTabCalls = 0;
    harness.viewMode.enableFolderViewCalls = 0;
    QVERIFY(harness.core->loadPath(imgPath));
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, imgPath, kWaitMs);
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);

    harness.core->suspendToStandby();
    QVERIFY(!harness.core->hasActiveState());
    QVERIFY(!harness.window.visible);
    QVERIFY(harness.shell.directoryPath.isEmpty());
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);

    // Clear recorded view state and phase trackers so post-wake assertions
    // cannot pass on leftovers from the cold-start phase.
    // (DirectoryManager::setDirectory("") clears the model without emitting loaded.)
    harness.folderView->totalCount = 0;
    viewModeDuringTabLoad = MODE_DOCUMENT;

    harness.core->raiseWindow(QString());
    QVERIFY(harness.window.visible);
    QCOMPARE(harness.shell.loadInitialRestoredTabCalls, 1);
    QCOMPARE(harness.viewMode.enableFolderViewCalls, 1);
    QCOMPARE(viewModeDuringTabLoad, MODE_FOLDERVIEW);
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
    QCOMPARE(harness.shell.directoryPath, nativeTabPath(dir.path()));
    QTRY_COMPARE_WITH_TIMEOUT(harness.folderView->totalCount, 1, kWaitMs);
    QTRY_VERIFY_WITH_TIMEOUT(harness.window.revealed, kWaitMs);
  }

  void openingExternalFileDoesNotEnableFolderView() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString imgPath = dir.filePath(u"01_a.png"_s);
    writeTinyPng(imgPath, {32, 20});

    CoreHarness harness;
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);
    QVERIFY(harness.core->openExternalPath(imgPath));
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, imgPath, kWaitMs);
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);
    QCOMPARE(harness.viewMode.enableFolderViewCalls, 0);
  }

  void loadDefaultPathExplicitlyEnablesFolderViewOnce() {
    const bool savedRememberLastSession = settings->rememberLastSession();
    const QByteArray savedFolderTabSession = settings->folderTabSession();
    const QStringList savedBookmarks = settings->bookmarks();
    const auto restoreSettings = qScopeGuard([&]() {
      settings->setRememberLastSession(savedRememberLastSession);
      settings->setFolderTabSession(savedFolderTabSession);
      settings->setBookmarks(savedBookmarks);
    });

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString imgPath = dir.filePath(u"01_a.png"_s);
    writeTinyPng(imgPath, {32, 20});

    settings->setRememberLastSession(true);
    settings->setBookmarks({dir.path()});

    // Without restored tabs: transitions from MODE_DOCUMENT to MODE_FOLDERVIEW once.
    {
      CoreHarness harness;
      QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);
      QVERIFY(harness.core->loadDefaultPath());
      QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
      QCOMPARE(harness.viewMode.enableFolderViewCalls, 1);
      QTRY_COMPARE_WITH_TIMEOUT(harness.folderView->totalCount, 1, kWaitMs);
    }

    // With restored tabs: transitions from MODE_DOCUMENT to MODE_FOLDERVIEW once.
    {
      CoreHarness harness;
      TabState tab;
      tab.id = 1;
      tab.path = dir.path();
      harness.shell.restoredTab = tab;
      ViewMode viewModeDuringTabLoad = MODE_DOCUMENT;
      harness.shell.onLoadInitialRestoredTab = [&](const TabState &activeTab) {
        viewModeDuringTabLoad = harness.viewMode.currentViewMode();
        emit harness.events.tabLoadRequested(0, activeTab);
      };
      QCOMPARE(harness.viewMode.currentViewMode(), MODE_DOCUMENT);
      QVERIFY(harness.core->loadDefaultPath());
      QCOMPARE(viewModeDuringTabLoad, MODE_FOLDERVIEW);
      QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
      QCOMPARE(harness.viewMode.enableFolderViewCalls, 1);
      QTRY_COMPARE_WITH_TIMEOUT(harness.folderView->totalCount, 1, kWaitMs);
    }
  }

  void loadDefaultPathFallsBackWhenRememberLastSessionIsDisabled() {
    const bool savedRememberLastSession = settings->rememberLastSession();
    const QByteArray savedFolderTabSession = settings->folderTabSession();
    const QStringList savedBookmarks = settings->bookmarks();
    const auto restoreSettings = qScopeGuard([&]() {
      settings->setRememberLastSession(savedRememberLastSession);
      settings->setFolderTabSession(savedFolderTabSession);
      settings->setBookmarks(savedBookmarks);
    });

    QTemporaryDir savedTabDir;
    QVERIFY(savedTabDir.isValid());
    QTemporaryDir bookmarkDir;
    QVERIFY(bookmarkDir.isValid());
    writeTinyPng(bookmarkDir.filePath(u"01_b.png"_s), {32, 20});

    settings->setRememberLastSession(false);

    // With an existing bookmark: skips restored tab and opens the bookmark.
    {
      settings->setBookmarks({bookmarkDir.path()});
      CoreHarness harness;
      TabState tab;
      tab.id = 1;
      tab.path = savedTabDir.path();
      harness.shell.restoredTab = tab;
      QVERIFY(harness.core->loadDefaultPath());
      QCOMPARE(harness.shell.loadInitialRestoredTabCalls, 0);
      QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
      QCOMPARE(harness.shell.directoryPath, bookmarkDir.path());
      QTRY_COMPARE_WITH_TIMEOUT(harness.folderView->totalCount, 1, kWaitMs);
    }

    // Without any existing bookmark: skips restored tab and falls back to home.
    {
      settings->setBookmarks({});
      CoreHarness harness;
      TabState tab;
      tab.id = 1;
      tab.path = savedTabDir.path();
      harness.shell.restoredTab = tab;
      QVERIFY(harness.core->loadDefaultPath());
      QCOMPARE(harness.shell.loadInitialRestoredTabCalls, 0);
      QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);
      QCOMPARE(harness.shell.directoryPath, QDir::homePath());
    }
  }

  void externalOpenReusesRestoredSingleTabAcrossColdStartIpcStandbyAndBack() {
    const bool savedRememberLastSession = settings->rememberLastSession();
    const QByteArray savedFolderTabSession = settings->folderTabSession();
    const bool savedHideTabBarWhenSingle = settings->hideTabBarWhenSingle();
    const auto restoreSettings = qScopeGuard([&]() {
      settings->setRememberLastSession(savedRememberLastSession);
      settings->setFolderTabSession(savedFolderTabSession);
      settings->setHideTabBarWhenSingle(savedHideTabBarWhenSingle);
    });

    QTemporaryDir dirA;
    QTemporaryDir dirB;
    QTemporaryDir dirC;
    QTemporaryDir dirD;
    QVERIFY(dirA.isValid());
    QVERIFY(dirB.isValid());
    QVERIFY(dirC.isValid());
    QVERIFY(dirD.isValid());
    const QString imgA = dirA.filePath(u"01_a.png"_s);
    const QString imgB = dirB.filePath(u"02_b.png"_s);
    const QString imgC = dirC.filePath(u"03_c.png"_s);
    writeTinyPng(imgA, {32, 20});
    writeTinyPng(imgB, {32, 20});
    writeTinyPng(imgC, {32, 20});

    settings->setRememberLastSession(true);
    settings->setHideTabBarWhenSingle(true);

    TabManager tabManager(dirA.path(), true);
    TabSessionData session;
    session.activeIndex = 0;
    TabState restoredTab;
    restoredTab.path = dirA.path();
    restoredTab.nameFilter = u"portrait"_s;
    session.tabs.append(restoredTab);
    tabManager.restoreSession(session, true);
    QCOMPARE(tabManager.count(), 1);
    QCOMPARE(tabManager.tabBarVisible(), false);

    CoreHarness harness;
    QString lastAppliedFilter = u"stale"_s;
    QObject::connect(&tabManager, &TabManager::tabLoadRequested, &harness.events,
                     &UiEvents::tabLoadRequested);
    harness.shell.hasRestoredTabsFn = [&]() { return tabManager.hasRestoredSession(); };
    harness.shell.onLoadInitialRestoredTab = [&](const TabState &) { tabManager.loadActiveTab(); };
    harness.shell.activateOrOpenTabForPathFn = [&](const QString &path, bool loadDirectory) {
      tabManager.activateOrOpenExternalPath(path, loadDirectory);
    };
    harness.shell.activeTabStateFn = [&]() { return tabManager.tabs()->activeTab(); };
    harness.shell.syncActiveTabNavigationFn =
        [&](const QString &path, const QStringList &back, const QStringList &forward) {
          tabManager.updateActiveTabNavigation(path, back, forward);
        };
    harness.shell.setActiveTabErrorFn = [&](quint64 tabId, bool hasError, const QString &msg) {
      tabManager.setTabError(tabId, hasError, msg);
    };
    harness.shell.applyTabViewStateFn = [&](const TabState &tab) {
      lastAppliedFilter = tab.nameFilter;
    };

    // Cold start with CLI path under rememberLastSession=true reuses the restored tab.
    QVERIFY(harness.core->openExternalPath(imgB));
    QCOMPARE(tabManager.count(), 1);
    QCOMPARE(tabManager.tabBarVisible(), false);
    QCOMPARE(tabManager.tabs()->tabAt(0)->path, normalizeTabPath(dirB.path()));
    QCOMPARE(tabManager.tabs()->tabAt(0)->backStack, QStringList({normalizeTabPath(dirA.path())}));
    QVERIFY(tabManager.tabs()->tabAt(0)->forwardStack.isEmpty());
    QVERIFY(tabManager.tabs()->tabAt(0)->nameFilter.isEmpty());
    QVERIFY(lastAppliedFilter.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, imgB, kWaitMs);
    QTRY_COMPARE_WITH_TIMEOUT(harness.shell.directoryPath, dirB.path(), kWaitMs);

    // Single-instance IPC raise request reuses the same tab and resets nameFilter.
    lastAppliedFilter = u"stale"_s;
    tabManager.saveActiveTabSnapshot({
        .hasSelectionAndAnchor = false,
        .nameFilter = u"stale"_s,
    });
    harness.core->raiseWindow(imgC);
    QCOMPARE(tabManager.count(), 1);
    QCOMPARE(tabManager.tabBarVisible(), false);
    QCOMPARE(tabManager.tabs()->tabAt(0)->path, normalizeTabPath(dirC.path()));
    QCOMPARE(tabManager.tabs()->tabAt(0)->backStack,
             QStringList({normalizeTabPath(dirA.path()), normalizeTabPath(dirB.path())}));
    QVERIFY(tabManager.tabs()->tabAt(0)->nameFilter.isEmpty());
    QVERIFY(lastAppliedFilter.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, imgC, kWaitMs);
    QTRY_COMPARE_WITH_TIMEOUT(harness.shell.directoryPath, dirC.path(), kWaitMs);

    // Standby resume with an external folder path reuses the same tab and resets nameFilter.
    lastAppliedFilter = u"stale"_s;
    tabManager.saveActiveTabSnapshot({
        .hasSelectionAndAnchor = false,
        .nameFilter = u"stale"_s,
    });
    harness.core->suspendToStandby();
    harness.core->raiseWindow(dirD.path());
    QCOMPARE(tabManager.count(), 1);
    QCOMPARE(tabManager.tabBarVisible(), false);
    QCOMPARE(tabManager.tabs()->tabAt(0)->path, normalizeTabPath(dirD.path()));
    QCOMPARE(tabManager.tabs()->tabAt(0)->backStack,
             QStringList({normalizeTabPath(dirA.path()), normalizeTabPath(dirB.path()),
                          normalizeTabPath(dirC.path())}));
    QVERIFY(tabManager.tabs()->tabAt(0)->nameFilter.isEmpty());
    QVERIFY(lastAppliedFilter.isEmpty());
    QCOMPARE(harness.viewMode.currentViewMode(), MODE_FOLDERVIEW);

    // Back navigation returns the reused tab to the previous folder.
    emit actionManager->folderBack();
    QCOMPARE(tabManager.count(), 1);
    QCOMPARE(tabManager.tabs()->tabAt(0)->path, normalizeTabPath(dirC.path()));
    QCOMPARE(tabManager.tabs()->tabAt(0)->forwardStack, QStringList({normalizeTabPath(dirD.path())}));
  }

  void fullscreenViewerCloseButtonsRespectStandbyMode() {
    const bool savedStandby = settings->standbyMode();
    const auto restoreSettings = qScopeGuard([&]() { settings->setStandbyMode(savedStandby); });

    const UiSettingsSnapshot uiSettings = BridgeSnapshots::readUiSettings(*settings);
    QQuickWindow window;
    MainWindowShell shell;
    ImageViewportController viewport(uiSettings);
    OverlayCoordinator overlays(uiSettings);
    DirectoryViewAdapter thumbnailView;
    ThumbnailPanelController thumbnailPanel(thumbnailView, uiSettings);
    ActionManagerDispatcher dispatcher(*actionManager);
    ContextMenuModel contextMenu(dispatcher);
    CropController crop(uiSettings);
    DirectoryViewAdapter folderGridView;
    FolderGridController folderGrid(folderGridView, uiSettings);
    TabManager tabManager(QDir::homePath(), false);
    FolderViewController folderView(folderGrid, uiSettings, QDir::homePath());
    UiEvents events;
    QuickFolderViewActions folderViewActions(QuickFolderViewContext{
        .folderView = folderView,
        .grid = folderGrid,
        .gridView = folderGridView,
        .events = events,
        .settings = *settings,
        .actions = *actionManager,
        .tabManager = &tabManager,
    });
    ViewModeController viewMode(MODE_DOCUMENT);
    QuickMainWindowController controller(QuickMainWindowContext{
        .window = window,
        .shell = shell,
        .viewport = viewport,
        .overlays = overlays,
        .thumbnailPanel = thumbnailPanel,
        .contextMenu = contextMenu,
        .crop = crop,
        .folderView = folderView,
        .folderViewActions = folderViewActions,
        .tabManager = tabManager,
        .viewMode = viewMode,
        .events = events,
        .settings = *settings,
        .actions = *actionManager,
    });

    overlays.setFullscreen(true);
    thumbnailPanel.setFullscreen(true);

    QSignalSpy suspendSpy(&events, &UiEvents::suspendRequested);
    QSignalSpy exitSpy(actionManager, &ActionManager::exit);

    // Standby enabled: both fullscreen viewer close buttons suspend instead of exiting.
    settings->setStandbyMode(true);
    overlays.fullscreenChrome()->requestWindowClose();
    QCOMPARE(suspendSpy.count(), 1);
    QCOMPARE(exitSpy.count(), 0);
    thumbnailPanel.requestWindowClose();
    QCOMPARE(suspendSpy.count(), 2);
    QCOMPARE(exitSpy.count(), 0);

    // Standby disabled: both fullscreen viewer close buttons exit instead of suspending.
    settings->setStandbyMode(false);
    overlays.fullscreenChrome()->requestWindowClose();
    QCOMPARE(suspendSpy.count(), 2);
    QCOMPARE(exitSpy.count(), 1);
    thumbnailPanel.requestWindowClose();
    QCOMPARE(suspendSpy.count(), 2);
    QCOMPARE(exitSpy.count(), 2);
  }

  void toggleTaskbarInFullscreenSyncsSettingsWindowStateAndNotification() {
    const bool savedShowTaskbar = settings->showTaskbarInFullscreen();
    const QRect savedGeometry = settings->windowGeometry();
    const bool savedMaximized = settings->maximizedWindow();
    const int savedDisplay = settings->lastDisplay();
    const auto restoreSettings = qScopeGuard([&]() {
      settings->setShowTaskbarInFullscreen(savedShowTaskbar);
      settings->setWindowGeometry(savedGeometry);
      settings->setMaximizedWindow(savedMaximized);
      settings->setLastDisplay(savedDisplay);
    });

    const QString actionName = u"toggleTaskbarInFullscreen"_s;
    QVERIFY(appActions->contains(actionName));
    QCOMPARE(appActions->category(actionName), ActionCategory::Common);
    QCOMPARE(appActions->group(actionName), ActionGroup::Application);
    QVERIFY(actionManager->defaultShortcuts().keys(actionName).isEmpty());

    // Start with the setting enabled so startup sync is exercised before the first call.
    settings->setShowTaskbarInFullscreen(true);
    settings->setLastDisplay(0);

    const UiSettingsSnapshot uiSettings = BridgeSnapshots::readUiSettings(*settings);
    QQuickWindow window;
    const auto hideWindow = qScopeGuard([&]() { window.hide(); });
    MainWindowShell shell;
    ImageViewportController viewport(uiSettings);
    OverlayCoordinator overlays(uiSettings);
    DirectoryViewAdapter thumbnailView;
    ThumbnailPanelController thumbnailPanel(thumbnailView, uiSettings);
    ActionManagerDispatcher dispatcher(*actionManager);
    ContextMenuModel contextMenu(dispatcher);
    CropController crop(uiSettings);
    DirectoryViewAdapter folderGridView;
    FolderGridController folderGrid(folderGridView, uiSettings);
    TabManager tabManager(QDir::homePath(), false);
    FolderViewController folderView(folderGrid, uiSettings, QDir::homePath());
    UiEvents events;
    QuickFolderViewActions folderViewActions(QuickFolderViewContext{
        .folderView = folderView,
        .grid = folderGrid,
        .gridView = folderGridView,
        .events = events,
        .settings = *settings,
        .actions = *actionManager,
        .tabManager = &tabManager,
    });
    ViewModeController viewMode(MODE_DOCUMENT);
    QuickMainWindowController controller(QuickMainWindowContext{
        .window = window,
        .shell = shell,
        .viewport = viewport,
        .overlays = overlays,
        .thumbnailPanel = thumbnailPanel,
        .contextMenu = contextMenu,
        .crop = crop,
        .folderView = folderView,
        .folderViewActions = folderViewActions,
        .tabManager = tabManager,
        .viewMode = viewMode,
        .events = events,
        .settings = *settings,
        .actions = *actionManager,
    });

    const QList<QScreen *> screens = QGuiApplication::screens();
    QVERIFY(!screens.isEmpty());
    QScreen *targetScreen = screens.at(0);
    const QRect fullGeometry = targetScreen->geometry();
    const QRect availableGeometry = targetScreen->availableGeometry();

    QSignalSpy settingsChangedSpy(settings, &Settings::settingsChanged);

    // Entering fullscreen reflects the pre-existing setting immediately.
    emit actionManager->toggleFullscreen();
    QVERIFY(controller.isFullscreen());
    QTRY_COMPARE(window.geometry(), availableGeometry);

    // Toggling off in fullscreen updates Settings, AppSettingsStore mapping,
    // window geometry, and OSD without emitting global settingsChanged.
    QVERIFY(actionManager->invokeAction(actionName));
    QVERIFY(!settings->showTaskbarInFullscreen());
    QVERIFY(!SettingsValueMapping(*settings).load().general.showTaskbarInFullscreen);
    QVERIFY(overlays.messages()->isVisible());
    QCOMPARE(overlays.messages()->text(),
             QCoreApplication::translate("MW", "Taskbar in fullscreen: OFF"));
    QCOMPARE(settingsChangedSpy.count(), 0);
    QTRY_COMPARE(window.geometry(), fullGeometry);

    // Toggling back on in fullscreen updates everything live again.
    QVERIFY(actionManager->invokeAction(actionName));
    QVERIFY(settings->showTaskbarInFullscreen());
    QVERIFY(SettingsValueMapping(*settings).load().general.showTaskbarInFullscreen);
    QVERIFY(overlays.messages()->isVisible());
    QCOMPARE(overlays.messages()->text(),
             QCoreApplication::translate("MW", "Taskbar in fullscreen: ON"));
    QCOMPARE(settingsChangedSpy.count(), 0);
    QTRY_COMPARE(window.geometry(), availableGeometry);

    // Exiting fullscreen and toggling while windowed persists and applies on next entry.
    emit actionManager->toggleFullscreen();
    QVERIFY(!controller.isFullscreen());
    QVERIFY(actionManager->invokeAction(actionName));
    QVERIFY(!settings->showTaskbarInFullscreen());
    QVERIFY(!SettingsValueMapping(*settings).load().general.showTaskbarInFullscreen);
    QVERIFY(overlays.messages()->isVisible());
    QCOMPARE(overlays.messages()->text(),
             QCoreApplication::translate("MW", "Taskbar in fullscreen: OFF"));
    QCOMPARE(settingsChangedSpy.count(), 0);

    emit actionManager->toggleFullscreen();
    QVERIFY(controller.isFullscreen());
    QTRY_COMPARE(window.geometry(), fullGeometry);
  }

  void interactiveMoveClosesActiveViewerOnlyWhenAffected() {
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString srcDir = root.filePath(u"src"_s);
    const QString dstDir = root.filePath(u"dst"_s);
    const QString albumDir = root.filePath(u"album"_s);
    const QString targetDir = root.filePath(u"target"_s);
    QVERIFY(QDir().mkpath(srcDir));
    QVERIFY(QDir().mkpath(dstDir));
    QVERIFY(QDir().mkpath(albumDir));
    QVERIFY(QDir().mkpath(targetDir));

    const QString activePath = QDir(srcDir).filePath(u"active.png"_s);
    const QString movedPath = QDir(dstDir).filePath(u"active.png"_s);
    const QString albumPicPath = QDir(albumDir).filePath(u"pic.png"_s);
    const QString movedAlbumPicPath = QDir(targetDir).filePath(u"album/pic.png"_s);
    writeTinyPng(activePath);
    writeTinyPng(albumPicPath);

    CoreHarness harness;
    QVERIFY(harness.core->loadPath(activePath));
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, activePath, kWaitMs);

    // Moving to the same directory is a no-op and must not close the viewer.
    harness.viewer.closeCount = 0;
    emit harness.events.moveUrlsRequested({activePath}, srcDir);
    QTest::qWait(50);
    QCOMPARE(harness.viewer.closeCount, 0);
    QVERIFY(QFile::exists(activePath));

    // Moving the active file to another directory closes the viewer immediately.
    harness.viewer.closeCount = 0;
    emit harness.events.moveUrlsRequested({activePath}, dstDir);
    QCOMPARE(harness.viewer.closeCount, 1);
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(movedPath) && !QFile::exists(activePath), kWaitMs);

    // Moving the parent directory containing the active file closes the viewer.
    QVERIFY(harness.core->loadPath(albumPicPath));
    QTRY_COMPARE_WITH_TIMEOUT(harness.viewer.lastShownPath, albumPicPath, kWaitMs);
    harness.viewer.closeCount = 0;
    emit harness.events.moveUrlsRequested({albumDir}, targetDir);
    QCOMPARE(harness.viewer.closeCount, 1);
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(movedAlbumPicPath) && !QFile::exists(albumDir), kWaitMs);
  }

  void fileOpFinishedReportsWarningOrErrorWhenErrorsOccur() {
    CoreHarness harness;

    // Single failure with no processed items shows error with file name and reason.
    harness.notifications.notifications.clear();
    const FileOpSummary singleFailureSummary{
        .requestId = 1,
        .cancelled = false,
        .filesProcessed = 0,
        .dirsProcessed = 0,
        .errorCount = 1,
        .isMove = true,
        .firstErrorName = u"locked.jpg"_s,
        .firstErrorReason = u"File is in use by another process"_s,
    };
    QVERIFY(QMetaObject::invokeMethod(harness.core.get(), "onFileOpFinished",
                                      Qt::DirectConnection,
                                      Q_ARG(FileOpSummary, singleFailureSummary)));
    QCOMPARE(harness.notifications.notifications.size(), 1);
    const NotificationRequest singleFailureToast =
        harness.notifications.notifications.constFirst();
    QCOMPARE(singleFailureToast.kind, NotificationKind::Error);
    QVERIFY(singleFailureToast.text.contains(u"locked.jpg"_s));
    QVERIFY(singleFailureToast.text.contains(u"File is in use by another process"_s));

    // Single failure without firstErrorName falls back to the count message.
    harness.notifications.notifications.clear();
    const FileOpSummary singleFallbackSummary{
        .requestId = 2,
        .cancelled = false,
        .filesProcessed = 0,
        .dirsProcessed = 0,
        .errorCount = 1,
        .isMove = true,
    };
    QVERIFY(QMetaObject::invokeMethod(harness.core.get(), "onFileOpFinished",
                                      Qt::DirectConnection,
                                      Q_ARG(FileOpSummary, singleFallbackSummary)));
    QCOMPARE(harness.notifications.notifications.size(), 1);
    const NotificationRequest singleFallbackToast =
        harness.notifications.notifications.constFirst();
    QCOMPARE(singleFallbackToast.kind, NotificationKind::Error);
    QVERIFY(singleFallbackToast.text.contains(u"1"_s));

    // Partial success with one failure shows warning with counts, name, and reason.
    harness.notifications.notifications.clear();
    const FileOpSummary partialSingleSummary{
        .requestId = 3,
        .cancelled = false,
        .filesProcessed = 2,
        .dirsProcessed = 0,
        .errorCount = 1,
        .isMove = true,
        .firstErrorName = u"busy.png"_s,
        .firstErrorReason = u"File is in use by another process"_s,
    };
    QVERIFY(QMetaObject::invokeMethod(harness.core.get(), "onFileOpFinished",
                                      Qt::DirectConnection,
                                      Q_ARG(FileOpSummary, partialSingleSummary)));
    QCOMPARE(harness.notifications.notifications.size(), 1);
    const NotificationRequest partialSingleToast =
        harness.notifications.notifications.constFirst();
    QCOMPARE(partialSingleToast.kind, NotificationKind::Warning);
    QVERIFY(partialSingleToast.text.contains(u"2"_s));
    QVERIFY(partialSingleToast.text.contains(u"1"_s));
    QVERIFY(partialSingleToast.text.contains(u"busy.png"_s));
    QVERIFY(partialSingleToast.text.contains(u"File is in use by another process"_s));

    // Partial success with multiple failures shows counts, first name, and ellipsis.
    harness.notifications.notifications.clear();
    const FileOpSummary partialMultiSummary{
        .requestId = 4,
        .cancelled = false,
        .filesProcessed = 2,
        .dirsProcessed = 0,
        .errorCount = 3,
        .isMove = true,
        .firstErrorName = u"first.jpg"_s,
        .firstErrorReason = u"File is in use by another process"_s,
    };
    QVERIFY(QMetaObject::invokeMethod(harness.core.get(), "onFileOpFinished",
                                      Qt::DirectConnection,
                                      Q_ARG(FileOpSummary, partialMultiSummary)));
    QCOMPARE(harness.notifications.notifications.size(), 1);
    const NotificationRequest partialMultiToast =
        harness.notifications.notifications.constFirst();
    QCOMPARE(partialMultiToast.kind, NotificationKind::Warning);
    QVERIFY(partialMultiToast.text.contains(u"2"_s));
    QVERIFY(partialMultiToast.text.contains(u"3"_s));
    QVERIFY(partialMultiToast.text.contains(u"first.jpg"_s));
    QVERIFY(partialMultiToast.text.contains(u"..."_s));

    // Total failure with multiple items shows count, first name, and ellipsis.
    harness.notifications.notifications.clear();
    const FileOpSummary multiFailureSummary{
        .requestId = 5,
        .cancelled = false,
        .filesProcessed = 0,
        .dirsProcessed = 0,
        .errorCount = 2,
        .isMove = true,
        .firstErrorName = u"locked.jpg"_s,
        .firstErrorReason = u"File is in use by another process"_s,
    };
    QVERIFY(QMetaObject::invokeMethod(harness.core.get(), "onFileOpFinished",
                                      Qt::DirectConnection,
                                      Q_ARG(FileOpSummary, multiFailureSummary)));
    QCOMPARE(harness.notifications.notifications.size(), 1);
    const NotificationRequest multiFailureToast =
        harness.notifications.notifications.constFirst();
    QCOMPARE(multiFailureToast.kind, NotificationKind::Error);
    QVERIFY(multiFailureToast.text.contains(u"2"_s));
    QVERIFY(multiFailureToast.text.contains(u"locked.jpg"_s));
    QVERIFY(multiFailureToast.text.contains(u"..."_s));

    // Clean completion still reports success.
    harness.notifications.notifications.clear();
    const FileOpSummary successSummary{
        .requestId = 6,
        .cancelled = false,
        .filesProcessed = 2,
        .dirsProcessed = 0,
        .errorCount = 0,
        .isMove = true,
    };
    QVERIFY(QMetaObject::invokeMethod(harness.core.get(), "onFileOpFinished",
                                      Qt::DirectConnection,
                                      Q_ARG(FileOpSummary, successSummary)));
    QCOMPARE(harness.notifications.notifications.size(), 1);
    QCOMPARE(harness.notifications.notifications.constFirst().kind,
             NotificationKind::Success);
  }

  void cacheOnlyRejectsUndersizedCachedImageAndVideo() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString imagePath = dir.filePath(u"photo.jpg"_s);
    const QString videoPath = dir.filePath(u"clip.mp4"_s);
    writeDummyFile(imagePath);
    writeDummyFile(videoPath);

    const std::optional<ThumbnailSourceStamp> imageStamp =
        ThumbnailSourceStamp::fromPath(imagePath);
    const std::optional<ThumbnailSourceStamp> videoStamp =
        ThumbnailSourceStamp::fromPath(videoPath);
    QVERIFY(imageStamp.has_value());
    QVERIFY(videoStamp.has_value());

    const int savedResolution = settings->thumbnailResolution();
    const bool savedAutoResolution = settings->autoThumbnailResolution();
    const auto restoreSettings = qScopeGuard([&]() {
      settings->setThumbnailResolution(savedResolution);
      settings->setAutoThumbnailResolution(savedAutoResolution);
    });
    settings->setThumbnailResolution(256);
    settings->setAutoThumbnailResolution(true);

    ThumbnailCache cache(dir.filePath(u"thumbnails.db"_s));
    const auto makeCacheId = [](const QString &path, int resolution) {
      return QString::fromLatin1(
          QCryptographicHash::hash((path + QString::number(resolution)).toUtf8(),
                                   QCryptographicHash::Md5)
              .toHex());
    };

    QImage cachedImage(QSize(256, 144), QImage::Format_RGB32);
    cachedImage.fill(Qt::darkGreen);
    cachedImage.setText(u"originalWidth"_s, u"1920"_s);
    cachedImage.setText(u"originalHeight"_s, u"1080"_s);
    cache.storeDecodedThumbnail(makeCacheId(imagePath, 256), *imageStamp,
                                cachedImage, false, false, false, 0, 0);

    QImage cachedVideo(QSize(256, 144), QImage::Format_RGB32);
    cachedVideo.fill(Qt::darkBlue);
    cachedVideo.setText(u"originalWidth"_s, u"0"_s);
    cachedVideo.setText(u"originalHeight"_s, u"0"_s);
    cachedVideo.setText(u"label"_s,
                        ThumbnailerRunnable::formatVideoCacheLabel(
                            WinVideoThumbnail::kSmallBucketPx, false));
    cache.storeDecodedThumbnail(makeCacheId(videoPath, 256), *videoStamp,
                                cachedVideo, false, false, false, 0, 0);

    const auto runCacheOnly = [&](const QString &path,
                                  const std::optional<ThumbnailSourceStamp> &stamp,
                                  QSize targetSize) {
      ThumbnailRequest req;
      req.cache = &cache;
      req.path = path;
      req.sourceStamp = stamp;
      req.targetSize = targetSize;
      req.cacheOnly = true;
      return ThumbnailerRunnable::generate(req);
    };

    // Auto ON: 341x192 exceeds both the 256x144 image cache and the 256 video bucket.
    const ThumbnailTaskResult imageMiss =
        runCacheOnly(imagePath, imageStamp, QSize(341, 192));
    QVERIFY(imageMiss.cacheMiss);
    QVERIFY(imageMiss.thumbnail == nullptr);
    QVERIFY(!imageMiss.accessTouch.has_value());

    const ThumbnailTaskResult videoMiss =
        runCacheOnly(videoPath, videoStamp, QSize(341, 192));
    QVERIFY(videoMiss.cacheMiss);
    QVERIFY(videoMiss.thumbnail == nullptr);
    QVERIFY(!videoMiss.accessTouch.has_value());

    // Sufficient size (256x144) still returns the cached thumbnail.
    const ThumbnailTaskResult imageHit =
        runCacheOnly(imagePath, imageStamp, QSize(256, 144));
    QVERIFY(!imageHit.cacheMiss);
    QVERIFY(imageHit.thumbnail != nullptr);
    QCOMPARE(imageHit.thumbnail->image().size(), QSize(256, 144));

    const ThumbnailTaskResult videoHit =
        runCacheOnly(videoPath, videoStamp, QSize(256, 144));
    QVERIFY(!videoHit.cacheMiss);
    QVERIFY(videoHit.thumbnail != nullptr);
    QCOMPARE(videoHit.thumbnail->image().size(), QSize(256, 144));

    // Auto OFF: targetSize is clamped to thumbnailResolution (256), so cache suffices.
    settings->setAutoThumbnailResolution(false);
    const ThumbnailTaskResult imageManualHit =
        runCacheOnly(imagePath, imageStamp, QSize(341, 192));
    QVERIFY(!imageManualHit.cacheMiss);
    QVERIFY(imageManualHit.thumbnail != nullptr);
    QCOMPARE(imageManualHit.thumbnail->image().size(), QSize(256, 144));
  }
};

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  const AppServices services(AppServices::Scope::All);
  CoreVideoTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_core_video.moc"
