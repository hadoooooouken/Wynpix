#include <QDir>
#include <QFile>
#include <QFileSystemModel>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <cmath>

#include "components/directorymanager/directorymanager.h"
#include "components/imagesizeprovider.h"
#include "gui/quick/ui/folderview/bookmarksmodel.h"
#include "gui/quick/ui/folderview/foldergridcontroller.h"
#include "gui/quick/ui/folderview/foldergridlayout.h"
#include "gui/quick/ui/folderview/folderviewcontroller.h"
#include "gui/quick/ui/folderview/formatfiltermodel.h"
#include "gui/quick/ui/thumbnails/thumbnaillistmodel.h"
#include "gui/quick/ui/thumbnails/tileaspect.h"
#include "settings.h"
#include "sourcecontainers/documentinfo.h"
#include "utils/formatregistry.h"
#include "utils/videolauncher.h"
#include "utils/winvideothumbnail.h"
#include "testsuites.h"

namespace {
using namespace Qt::StringLiterals;
namespace Enums = SettingsEnums;

constexpr int kTextHeight = 15;
constexpr int kIconSize = 128;
// 628 px leave 600 px between the margins: four 148 px cells.
constexpr int kFourColumnWidth = 628;
constexpr int kItemCount = 10;
constexpr qreal kViewHeight = 2000.0;
constexpr int kWheelStep = 120;
constexpr int kWaitMs = 1000;
constexpr int kTreeLoadTimeoutMs = 5000;

UiSettingsSnapshot folderSettings() {
  UiSettingsSnapshot settings;
  settings.folderView.iconSize = kIconSize;
  settings.folderView.placesPanelWidth = FolderViewController::kPlacesPanelMinimumWidth;
  settings.folderView.bookmarksExpanded = true;
  settings.folderView.treeExpanded = true;
  settings.folderView.bookmarks = {u"C:/bookmarked"_s};
  settings.viewer.mouseScrollingSpeed = 1.0;
  return settings;
}

// A grid of kItemCount items in four columns, active over a tall view.
struct GridFixture {
  ThumbnailListModel model;
  FolderGridController grid{model, folderSettings()};

  explicit GridFixture(int count = kItemCount) {
    grid.setViewWidth(kFourColumnWidth);
    model.populate(count);
    model.setViewport(0.0, kViewHeight);
    grid.tiles()->setViewport(0.0, kViewHeight);
    model.setActive(true);
  }

  // Centre of the item's cell in view coordinates.
  [[nodiscard]] QPointF centreOf(int index) const {
    return grid.layout().itemRect(index).center() - QPointF(0.0, model.viewOffset());
  }

  bool key(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    return grid.keyPressed(key, modifiers.toInt());
  }
};

QList<FormatCategory> testCategories() {
  return {
      {u"Common"_s, {{u"JPG"_s, {u"jpg"_s, u"jpeg"_s}}, {u"PNG"_s, {u"png"_s}}}},
      {u"Other"_s, {{u"RAW"_s, {u"cr2"_s, u"nef"_s}}}},
  };
}

QStringList bookmarkNames(const BookmarksModel &bookmarks) {
  QStringList names;
  const QAbstractItemModel *items = bookmarks.items();
  const int nameRole = items->roleNames().key("name");
  for (int row = 0; row < items->rowCount(); ++row)
    names.append(items->data(items->index(row, 0), nameRole).toString());
  return names;
}
} // namespace

// The folder view of the Qt Quick UI: the grid layout and controller, the
// format filter, the bookmarks and the folder view controller.
class FolderViewTests : public QObject {
  Q_OBJECT

private slots:
  //--- layout ---------------------------------------------------------------
  void gridLayoutFollowsTheWidgetGrid() {
    const FolderGridLayout layout = folderGridLayoutFor(
        {.viewWidth = 1000, .iconSize = kIconSize, .itemCount = 20, .textHeight = kTextHeight});
    // 128 + 2 * (8 + 2) wide; 96 + 20 + 9 + 2 * 15 high.
    QCOMPARE(layout.cellWidth(), 148);
    QCOMPARE(layout.cellHeight(), 155);
    QCOMPARE(layout.cell.imageArea, QSize(128, 96));
    QCOMPARE(layout.cell.labelTop, 115);
    QCOMPARE(layout.cell.infoTop, 132);
    QVERIFY(layout.cell.labels);
    // 972 px between the margins: six columns, 84 px split on both sides.
    QCOMPARE(FolderGridLayout::kLeftMargin + FolderGridLayout::kCellMargin, 16);
    QCOMPARE(FolderGridLayout::kRightMargin + FolderGridLayout::kCellMargin, 16);
    QCOMPARE(FolderGridLayout::kTopMargin + FolderGridLayout::kCellMargin, 16);
    QCOMPARE(layout.columns, 6);
    QCOMPARE(layout.left, 14.0 + 42.0);
    QCOMPARE(layout.itemRect(7), QRectF(56.0 + 148.0, 14.0 + 155.0, 148.0, 155.0));
    // An odd remainder (973 % 148 = 85) floors to a whole pixel (42, not 42.5).
    const FolderGridLayout oddRemainder = folderGridLayoutFor(
        {.viewWidth = 1001, .iconSize = kIconSize, .itemCount = 20, .textHeight = kTextHeight});
    QCOMPARE(oddRemainder.left, 14.0 + 42.0);
  }

  void shortDirectoriesAreNotCentred() {
    const FolderGridLayout layout = folderGridLayoutFor(
        {.viewWidth = 1000, .iconSize = kIconSize, .itemCount = 3, .textHeight = kTextHeight});
    QCOMPARE(layout.left, static_cast<qreal>(FolderGridLayout::kLeftMargin));
    // A view narrower than a cell still has one column.
    const FolderGridLayout narrow = folderGridLayoutFor(
        {.viewWidth = 50, .iconSize = kIconSize, .itemCount = 3, .textHeight = kTextHeight});
    QCOMPARE(narrow.columns, 1);
    // Disabling centring keeps a full row with a non-zero remainder left-aligned.
    const FolderGridLayout leftAligned = folderGridLayoutFor({.viewWidth = 1000,
                                                              .iconSize = kIconSize,
                                                              .itemCount = 20,
                                                              .textHeight = kTextHeight,
                                                              .centre = false});
    QCOMPARE(leftAligned.columns, 6);
    QCOMPARE(leftAligned.left, static_cast<qreal>(FolderGridLayout::kLeftMargin));
  }

  void masonryFolderStripIsNotCentred() {
    GridFixture fixture(10);
    fixture.grid.setViewWidth(1000);
    fixture.grid.setIconSize(256);
    fixture.model.setDirCount(6);

    // Grid mode: 972 px / 276 px = 3 columns, remainder 144 px -> +72 px centring.
    const FolderGridLayout gridLayout = fixture.grid.layout();
    QVERIFY(fixture.model.itemCount() >= gridLayout.columns);
    QVERIFY(gridLayout.left > FolderGridLayout::kLeftMargin);
    QCOMPARE(gridLayout.left, 14.0 + 72.0);

    // Masonry mode: 972 px / 212 px = 4 columns, remainder 124 px, full folder row
    // (6 >= 4), yet the folder strip stays flush with kLeftMargin.
    fixture.grid.setMasonryEnabled(true);
    const FolderGridLayout masonryLayout = fixture.grid.layout();
    QVERIFY(fixture.model.dirCount() >= masonryLayout.columns);
    QCOMPARE(masonryLayout.left, static_cast<qreal>(FolderGridLayout::kLeftMargin));
    QCOMPARE(masonryLayout.itemRect(0).left(), static_cast<qreal>(FolderGridLayout::kLeftMargin));

    // Returning to Grid mode restores horizontal centring for the full row.
    fixture.grid.setMasonryEnabled(false);
    QCOMPARE(fixture.grid.layout().left, gridLayout.left);
    QCOMPARE(fixture.grid.layout().justifyExtra, 0);
  }

  void masonryFolderRowJustifiesFullRowsWithGapCap() {
    // Full row of 6 columns (1000 px wide, 128 px icon -> 148 px cell, remainder 84 px):
    // both outer selection-frame edges align exactly with MasonryLayout::kSideMargin.
    GridFixture fixture(10);
    fixture.grid.setViewWidth(1000);
    fixture.grid.setIconSize(kIconSize);
    fixture.model.setDirCount(7);
    fixture.grid.setMasonryEnabled(true);

    const FolderGridLayout justified = fixture.grid.layout();
    QCOMPARE(justified.columns, 6);
    QCOMPARE(justified.left, static_cast<qreal>(FolderGridLayout::kLeftMargin));
    QCOMPARE(justified.justifyExtra, 84);
    QCOMPARE(justified.itemRect(0).left() + FolderGridLayout::kCellMargin,
             static_cast<qreal>(MasonryLayout::kSideMargin));
    QCOMPARE(justified.itemRect(justified.columns - 1).right() - FolderGridLayout::kCellMargin,
             static_cast<qreal>(1000 - MasonryLayout::kSideMargin));
    for (int col = 0; col < justified.columns; ++col) {
      const qreal x = justified.itemRect(col).left();
      QCOMPARE(x, std::floor(x));
    }
    // Incomplete second row starts flush under column 0.
    QCOMPARE(justified.itemRect(justified.columns).left(), justified.itemRect(0).left());

    // Short folder list (itemCount < columns) does not justify.
    fixture.model.setDirCount(3);
    QCOMPARE(fixture.grid.layout().justifyExtra, 0);

    // Single column (columns == 1) does not justify.
    fixture.grid.setViewWidth(180);
    QCOMPARE(fixture.grid.layout().columns, 1);
    QCOMPARE(fixture.grid.layout().justifyExtra, 0);

    // Narrow 2-column window (450 px -> available 422 px, remainder 126 px):
    // capped to round(148 * 0.25) * (2 - 1) = 37 px.
    fixture.grid.setViewWidth(450);
    const FolderGridLayout capped = fixture.grid.layout();
    QCOMPARE(capped.columns, 2);
    const int expectedCap =
        qRound(capped.cellWidth() * FolderGridLayout::kMaxJustifyGapRatio) * (capped.columns - 1);
    QCOMPARE(capped.justifyExtra, expectedCap);
    QVERIFY(capped.justifyExtra < 126);

    // Returning to Grid disables justify and restores centring (972 % 148 = 84 -> +42 px).
    fixture.grid.setViewWidth(1000);
    fixture.grid.setMasonryEnabled(false);
    const FolderGridLayout gridLayout = fixture.grid.layout();
    QCOMPARE(gridLayout.justifyExtra, 0);
    QCOMPARE(gridLayout.left, 14.0 + 42.0);
  }

  void iconSizeIsBounded() {
    QCOMPARE(boundedFolderIconSize(10), FolderGridLayout::kMinimumIconSize);
    QCOMPARE(boundedFolderIconSize(9999), FolderGridLayout::kMaximumIconSize);
    QCOMPARE(boundedFolderIconSize(300), 300);
  }

  //--- grid controller ----------------------------------------------------
  void gridConfiguresTheModel() {
    GridFixture fixture;
    fixture.grid.setDevicePixelRatio(1.5);
    const ThumbnailRequestConfig request = fixture.model.requestConfig();
    // The image area of a 128 px icon is 128 x 96; the box is that at 1.5.
    QCOMPARE(request.targetSize, QSize(192, 144));
    QVERIFY(!request.crop);
    const ThumbnailScrollConfig scroll = fixture.model.scrollConfig();
    QCOMPARE(scroll.columns, 4);
    QCOMPARE(scroll.itemExtent, fixture.grid.layout().cellHeight());
    QCOMPARE(scroll.leadingSpace, FolderGridLayout::kTopMargin);
    QCOMPARE(scroll.preloadDistance, FolderGridController::kPreloadDistance);
    QVERIFY(!scroll.focusShowsNeighbours);
    QVERIFY(!scroll.horizontal);
    QVERIFY(!scroll.snapWheelToRows);

    // Toggling only snapWheelToRows applies live through applySettings().
    UiSettingsSnapshot updated = folderSettings();
    updated.folderView.snapWheelToRows = true;
    fixture.grid.applySettings(updated);
    QVERIFY(fixture.model.scrollConfig().snapWheelToRows);
    updated.folderView.snapWheelToRows = false;
    fixture.grid.applySettings(updated);
    QVERIFY(!fixture.model.scrollConfig().snapWheelToRows);
  }

  // At kIconSize (128 == kMinimumIconSize), Masonry clamps folderIconSizeFor(128)
  // to 128, so the folder target box stays unchanged while image targets switch
  // to Masonry's box; larger icon sizes scale folders to 0.75x (covered by
  // masonryScalesFoldersToThreeQuartersOfIconSize).
  void masonryPreservesClampedFolderTargetAtMinIconSize() {
    GridFixture fixture;
    fixture.model.setDirCount(2);
    QCOMPARE(MasonryLayout::folderIconSizeFor(fixture.grid.iconSize()),
             fixture.grid.iconSize());
    const QSize gridFolderTarget = fixture.grid.layout().cell.imageTargetSize(1.0);
    QCOMPARE(fixture.model.requestConfig().folderTargetSize, gridFolderTarget);
    QCOMPARE(fixture.model.requestConfig().targetSize, gridFolderTarget);

    fixture.grid.setMasonryEnabled(true);
    QVERIFY(fixture.grid.masonryEnabled());
    const ThumbnailRequestConfig masonryRequest = fixture.model.requestConfig();
    QCOMPARE(masonryRequest.folderTargetSize, gridFolderTarget);
    QCOMPARE(masonryRequest.targetSize,
             MasonryLayout::thumbnailBoxFor(
                 MasonryLayout::targetRowHeightFor(fixture.grid.iconSize()), 1.0));
    // Auto is off by default: masonry uses the shared box, not per-item targets.
    QVERIFY(masonryRequest.itemTargetSizes.isEmpty());

    UiSettingsSnapshot autoSettings = folderSettings();
    autoSettings.folderView.masonry = true;
    autoSettings.panel.autoThumbnailResolution = true;
    fixture.grid.applySettings(autoSettings);
    QCOMPARE(fixture.model.requestConfig().itemTargetSizes.size(), fixture.model.itemCount());

    fixture.grid.setMasonryEnabled(false);
    QCOMPARE(fixture.model.requestConfig().folderTargetSize, gridFolderTarget);
    QCOMPARE(fixture.model.requestConfig().targetSize, gridFolderTarget);
    QVERIFY(fixture.model.requestConfig().itemTargetSizes.isEmpty());
  }

  // At kIconSize (128 == kMinimumIconSize), toggling Masonry keeps folder target
  // size clamped at 128x96, so cached/in-flight folders are neither cancelled nor
  // reloaded. At iconSize > 128, folders resize to 0.75x and are re-requested.
  void togglingMasonryAtMinIconSizeDoesNotReloadFolders() {
    GridFixture fixture(6);
    fixture.model.setDirCount(2);
    QCOMPARE(MasonryLayout::folderIconSizeFor(fixture.grid.iconSize()),
             fixture.grid.iconSize());
    const QSize folderTarget = fixture.grid.layout().cell.imageTargetSize(1.0);

    QImage folderImage(40, 30, QImage::Format_RGB32);
    folderImage.fill(Qt::gray);
    fixture.model.setThumbnail(
        0,
        ThumbnailEntry{
            .handle = {.image = folderImage},
            .name = u"folder0"_s,
            .info = u"Folder"_s,
            .targetSize = folderTarget,
        });
    QVERIFY(fixture.model.data(fixture.model.index(0), ThumbnailListModel::LoadedRole).toBool());

    QSignalSpy requests(&fixture.model, &ThumbnailListModel::thumbnailsNeeded);
    QSignalSpy cancelled(&fixture.model, &ThumbnailListModel::thumbnailsCancelled);
    fixture.grid.setMasonryEnabled(true);

    // Folder 0 remains loaded and valid, and in-flight folder 1 is not cancelled.
    QVERIFY(fixture.model.data(fixture.model.index(0), ThumbnailListModel::LoadedRole).toBool());
    for (const QList<QVariant> &args : std::as_const(cancelled)) {
      const auto batch = args.at(0).value<QList<ThumbnailItemRequest>>();
      for (const ThumbnailItemRequest &req : batch) {
        QVERIFY(req.index != 0);
        QVERIFY(req.index != 1);
      }
    }

    // Wait for the delayed thumbnail reload pass.
    QTRY_VERIFY(!requests.isEmpty());

    bool sawImagesWithMasonryTarget = false;
    for (const QList<QVariant> &args : std::as_const(requests)) {
      const auto batch = args.at(0).value<QList<ThumbnailItemRequest>>();
      for (const ThumbnailItemRequest &req : batch) {
        // Loaded folder 0 and already-requested folder 1 must never be re-requested.
        QVERIFY(req.index != 0);
        QVERIFY(req.index != 1);
        if (req.index >= 2 && req.index < 6) {
          QCOMPARE(req.targetSize, fixture.model.requestConfig().targetSizeFor(req.index, 2));
          sawImagesWithMasonryTarget = true;
        }
      }
    }
    QVERIFY(sawImagesWithMasonryTarget);

    // A cleared in-flight folder request is re-requested with the unchanged folderTarget.
    requests.clear();
    fixture.model.clearThumbnailRequest(1, folderTarget);
    QCOMPARE(requests.count(), 1);
    const auto folderBatch = requests.first().at(0).value<QList<ThumbnailItemRequest>>();
    QCOMPARE(folderBatch.size(), 1);
    QCOMPARE(folderBatch.first().index, 1);
    QCOMPARE(folderBatch.first().targetSize, folderTarget);

    // Toggle masonry back off: folder 0 remains loaded, images revert to grid target.
    requests.clear();
    fixture.grid.setMasonryEnabled(false);
    QVERIFY(fixture.model.data(fixture.model.index(0), ThumbnailListModel::LoadedRole).toBool());

    QTRY_VERIFY(!requests.isEmpty());
    bool sawImagesWithGridTarget = false;
    for (const QList<QVariant> &args : std::as_const(requests)) {
      const auto batch = args.at(0).value<QList<ThumbnailItemRequest>>();
      for (const ThumbnailItemRequest &req : batch) {
        QVERIFY(req.index != 0);
        if (req.index >= 2 && req.index < 6) {
          QCOMPARE(req.targetSize, folderTarget);
          sawImagesWithGridTarget = true;
        }
      }
    }
    QVERIFY(sawImagesWithGridTarget);
  }

  void openingDirectoryInMasonryRequestsFoldersWithFolderTarget() {
    GridFixture fixture(0);
    fixture.grid.setMasonryEnabled(true);
    QVERIFY(fixture.grid.masonryEnabled());

    QSignalSpy requests(&fixture.model, &ThumbnailListModel::thumbnailsNeeded);

    // Simulate opening a directory with 3 folders and 4 images.
    const int dirCount = 3;
    const int totalCount = 7;
    fixture.model.populate(totalCount, dirCount);

    QTRY_VERIFY(!requests.isEmpty());

    const QSize folderTarget = fixture.grid.layout().cell.imageTargetSize(1.0);

    bool sawFolders = false;
    bool sawImages = false;
    for (const QList<QVariant> &args : std::as_const(requests)) {
      const auto batch = args.at(0).value<QList<ThumbnailItemRequest>>();
      for (const ThumbnailItemRequest &req : batch) {
        if (req.index >= 0 && req.index < dirCount) {
          QCOMPARE(req.targetSize, folderTarget);
          sawFolders = true;
        } else if (req.index >= dirCount && req.index < totalCount) {
          QCOMPARE(req.targetSize, fixture.model.requestConfig().targetSizeFor(req.index, dirCount));
          sawImages = true;
        }
      }
    }
    QVERIFY(sawFolders);
    QVERIFY(sawImages);
  }

  void masonryRequestsPerItemTileSizesForWideAndTallImages() {
    GridFixture fixture(0);
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.masonry = true;
    settings.panel.autoThumbnailResolution = true;
    fixture.grid.applySettings(settings);
    fixture.grid.setDevicePixelRatio(1.5);

    QSignalSpy requests(&fixture.model, &ThumbnailListModel::thumbnailsNeeded);
    const QList<QSize> knownSizes{QSize(4000, 1000), QSize(1000, 4000)};
    fixture.model.populate(2, 0, knownSizes);

    QTRY_VERIFY(!requests.isEmpty());

    const auto batch = requests.last().at(0).value<QList<ThumbnailItemRequest>>();
    QCOMPARE(batch.size(), 2);
    QVERIFY(batch.at(0).targetSize.width() > batch.at(0).targetSize.height() * 3);
    QVERIFY(batch.at(1).targetSize.height() > batch.at(1).targetSize.width() * 3);
    fixture.grid.tiles()->setViewport(0.0, kViewHeight);
    const QVariant layout0 = fixture.grid.tiles()->data(
        fixture.grid.tiles()->index(0, 0), MasonryTilesModel::CellLayoutRole);
    const ThumbnailStripLayout cell0 = layout0.value<ThumbnailStripLayout>();
    QCOMPARE(batch.at(0).targetSize,
             TileAspect::deviceTileSize(QSizeF(cell0.cellWidth, cell0.cellHeight), 1.5));
  }

  void populateWithKnownSizesPopulatesSourceSizesImmediately() {
    GridFixture fixture(0);
    const QList<QSize> knownSizes{QSize(), QSize(1920, 1080), QSize(800, 1200)};
    fixture.model.populate(3, 1, knownSizes);

    const QList<QSize> sourceSizes = fixture.model.sourceSizes();
    QCOMPARE(sourceSizes.size(), 3);
    QCOMPARE(sourceSizes.at(0), QSize());
    QCOMPARE(sourceSizes.at(1), QSize(1920, 1080));
    QCOMPARE(sourceSizes.at(2), QSize(800, 1200));
  }

  void masonryLayoutUsesKnownSizesImmediatelyOnPopulate() {
    GridFixture fixture(0);
    fixture.grid.setMasonryEnabled(true);
    QVERIFY(fixture.grid.masonryEnabled());

    // 1 folder, 2 images with 16:9 aspect ratio (1920x1080)
    const QList<QSize> knownSizes{QSize(), QSize(1920, 1080), QSize(1920, 1080)};
    fixture.model.populate(3, 1, knownSizes);

    // Tiles model should reflect the masonry layout geometry immediately
    QCOMPARE(fixture.grid.tiles()->rowCount(), 3);
    const QVariant layout1 = fixture.grid.tiles()->data(
        fixture.grid.tiles()->index(1, 0), MasonryTilesModel::CellLayoutRole);
    const ThumbnailStripLayout cell1 = layout1.value<ThumbnailStripLayout>();
    QVERIFY(cell1.cellWidth > cell1.cellHeight);
    QVERIFY(fixture.grid.masonryReady());
  }

  void masonryHoldsDisplayDuringGracePeriodAndSettlesOnFirstBatch() {
    GridFixture fixture(0);
    fixture.grid.setMasonryEnabled(true);
    QVERIFY(fixture.grid.masonryEnabled());

    // 1 folder, 2 images with unknown sizes
    fixture.model.populate(3, 1);
    // Display should be held initially during the grace period
    QVERIFY(!fixture.grid.masonryReady());

    // First batch of sizes arrives via batched setSourceSizes
    fixture.model.setSourceSizes({{1, QSize(1920, 1080)}, {2, QSize(800, 1200)}});
    // Immediately settled without waiting for the 120 ms throttle timer
    QVERIFY(fixture.grid.masonryReady());
  }

  void singleThumbnailDoesNotPrematurelyDropGracePeriod() {
    GridFixture fixture(0);
    fixture.grid.setMasonryEnabled(true);
    QVERIFY(fixture.grid.masonryEnabled());

    // 1 folder, 3 images with unknown sizes
    fixture.model.populate(4, 1);
    QVERIFY(!fixture.grid.masonryReady());

    // Single thumbnail arrives early for image 1 (e.g. from thumbnail decoder)
    fixture.model.setSourceSize(1, QSize(1920, 1080));
    // Still waiting for remaining visible images (2 and 3)
    QVERIFY(!fixture.grid.masonryReady());

    // Remaining sizes arrive
    fixture.model.setSourceSizes({{2, QSize(800, 1200)}, {3, QSize(1024, 768)}});
    // Now all visible items are known and layout settles
    QVERIFY(fixture.grid.masonryReady());
  }

  void enablingMasonryOnOpenFolderWithUnknownSizesTriggersGracePeriod() {
    GridFixture fixture(3);
    fixture.model.setDirCount(1);
    // Masonry initially disabled, ready is true for standard grid
    QVERIFY(!fixture.grid.masonryEnabled());
    QVERIFY(fixture.grid.masonryReady());

    // Enable masonry: sizes for images 1 and 2 are not known, so grace period starts
    fixture.grid.setMasonryEnabled(true);
    QVERIFY(fixture.grid.masonryEnabled());
    QVERIFY(!fixture.grid.masonryReady());

    // Batch arrives
    fixture.model.setSourceSizes({{1, QSize(1920, 1080)}, {2, QSize(800, 1200)}});
    QVERIFY(fixture.grid.masonryReady());
  }

  void thumbnailListModelHasSourceSize() {
    ThumbnailListModel model;
    model.populate(3);
    QVERIFY(!model.hasSourceSize(0));
    QVERIFY(!model.hasSourceSize(1));
    model.setSourceSize(1, QSize(1920, 1080));
    QVERIFY(model.hasSourceSize(1));
    QVERIFY(!model.hasSourceSize(0));
    model.setSourceSize(2, QSize(0, 0));
    QVERIFY(!model.hasSourceSize(2));
    model.setSourceSizes({{2, QSize(0, 0)}});
    QVERIFY(!model.hasSourceSize(2));
  }

  void thumbnailListModelViewExtent() {
    ThumbnailListModel model;
    QCOMPARE(model.viewExtent(), 0.0);
    model.setViewport(100.0, 850.0);
    QCOMPARE(model.viewOffset(), 100.0);
    QCOMPARE(model.viewExtent(), 850.0);
  }

  void masonryGraceTimeoutRevealsLayoutWhenSizesDelayed() {
    GridFixture fixture(0);
    fixture.grid.setMasonryEnabled(true);
    QVERIFY(fixture.grid.masonryEnabled());

    // 1 folder, 2 images with unknown sizes
    fixture.model.populate(3, 1);
    QVERIFY(!fixture.grid.masonryReady());

    // After the grace period timeout, the layout is revealed regardless
    QTRY_VERIFY_WITH_TIMEOUT(fixture.grid.masonryReady(), 300);
  }

  void masonryTargetRowHeightBoundsWideImagesToIconSize() {
    // Standard icon size is 256. Target row height aims for 16:9 width <= iconSize.
    const int iconSize = 256;
    const int rowHeight = MasonryLayout::targetRowHeightFor(iconSize);
    QCOMPARE(rowHeight, 144);

    // At target row height, 16:9 image width equals icon size exactly.
    const double wideAspect = 16.0 / 9.0;
    const int targetWideWidth = qRound(rowHeight * wideAspect);
    QCOMPARE(targetWideWidth, iconSize);

    // Full layout test with 16:9 images to verify tiles do not blow up beyond icon size.
    MasonryLayoutInput input;
    input.viewWidth = 1000;
    input.targetRowHeight = rowHeight;
    input.itemCount = 4;
    input.dirCount = 0;
    input.sourceSizes = {QSize(1920, 1080), QSize(1920, 1080), QSize(1920, 1080), QSize(1920, 1080)};
    const auto layout = MasonryLayout::create(input);
    QVERIFY(layout != nullptr);
    for (int i = 0; i < input.itemCount; ++i) {
      const QRectF rect = layout->itemRect(i);
      // With justified row planning across 1000px, 16:9 tiles stay bounded near iconSize.
      QVERIFY(rect.width() <= iconSize + 16);
    }

    // Incomplete final row inherits height from previous full row so identical photos align.
    input.itemCount = 6;
    input.sourceSizes = {QSize(1920, 1080), QSize(1920, 1080), QSize(1920, 1080),
                         QSize(1920, 1080), QSize(1920, 1080), QSize(1920, 1080)};
    const auto multiRowLayout = MasonryLayout::create(input);
    QVERIFY(multiRowLayout != nullptr);
    QCOMPARE(multiRowLayout->rowCount(), 2);
    QCOMPARE(multiRowLayout->rowExtent(1), multiRowLayout->rowExtent(0));
    QCOMPARE(multiRowLayout->itemRect(4).x(), multiRowLayout->itemRect(0).x());
    QCOMPARE(multiRowLayout->itemRect(4).width(), multiRowLayout->itemRect(0).width());
  }

  void masonryOuterMarginsAreFixedAndPreserveInnerGaps() {
    QCOMPARE(MasonryLayout::kSideMargin,
             FolderGridLayout::kLeftMargin + FolderGridLayout::kCellMargin);
    QCOMPARE(MasonryLayout::kTopMargin,
             FolderGridLayout::kTopMargin + FolderGridLayout::kCellMargin);
    QCOMPARE(MasonryLayout::kSideMargin, 16);
    QCOMPARE(MasonryLayout::kTopMargin, 16);
    QCOMPARE(MasonryLayout::kSpacing, 4);

    constexpr int kViewWidth = 1000;
    const int rowHeight = MasonryLayout::targetRowHeightFor(256);

    // Images only: uniform 16 px outer margin on all four sides, inner gaps unchanged.
    MasonryLayoutInput input;
    input.viewWidth = kViewWidth;
    input.targetRowHeight = rowHeight;
    input.itemCount = 6;
    input.dirCount = 0;
    input.sourceSizes = {QSize(1920, 1080), QSize(1920, 1080), QSize(1920, 1080),
                         QSize(1920, 1080), QSize(1920, 1080), QSize(1920, 1080)};
    const auto layout = MasonryLayout::create(input);
    QVERIFY(layout != nullptr);
    QCOMPARE(layout->rowCount(), 2);

    const QRectF r0 = layout->itemRect(0);
    const QRectF r1 = layout->itemRect(1);
    const QRectF r2 = layout->itemRect(2);
    const QRectF r3 = layout->itemRect(3);
    const QRectF r4 = layout->itemRect(4);
    const QRectF r5 = layout->itemRect(5);

    QCOMPARE(r0.left(), static_cast<qreal>(MasonryLayout::kSideMargin));
    QCOMPARE(r3.left() + r3.width(), static_cast<qreal>(kViewWidth - MasonryLayout::kSideMargin));
    QCOMPARE(r1.left() - (r0.left() + r0.width()), static_cast<qreal>(MasonryLayout::kSpacing));
    QCOMPARE(r2.left() - (r1.left() + r1.width()), static_cast<qreal>(MasonryLayout::kSpacing));
    QCOMPARE(r3.left() - (r2.left() + r2.width()), static_cast<qreal>(MasonryLayout::kSpacing));

    QCOMPARE(r4.left(), static_cast<qreal>(MasonryLayout::kSideMargin));
    QCOMPARE(r5.left() - (r4.left() + r4.width()), static_cast<qreal>(MasonryLayout::kSpacing));

    QCOMPARE(layout->rowStart(0), static_cast<qreal>(MasonryLayout::kTopMargin));
    QCOMPARE(layout->rowStart(1) - (layout->rowStart(0) + layout->rowExtent(0)),
             static_cast<qreal>(MasonryLayout::kSpacing));
    QCOMPARE(layout->contentExtent(),
             layout->rowStart(1) + layout->rowExtent(1) + MasonryLayout::kTopMargin);

    // Hit-test and marquee queries treat both side margins as empty background.
    const qreal midY = r0.center().y();
    QCOMPARE(layout->itemAt(QPointF(0.0, midY)), -1);
    QCOMPARE(layout->itemAt(QPointF(MasonryLayout::kSideMargin - 1, midY)), -1);
    QCOMPARE(layout->itemAt(QPointF(MasonryLayout::kSideMargin, midY)), 0);
    QCOMPARE(layout->itemAt(QPointF(kViewWidth - MasonryLayout::kSideMargin - 1, midY)), 3);
    // QRectF::contains() is inclusive on right(), so strictly inside the margin starts past it.
    QCOMPARE(layout->itemAt(QPointF(kViewWidth - MasonryLayout::kSideMargin + 0.5, midY)), -1);
    QCOMPARE(layout->itemAt(QPointF(kViewWidth - 1, midY)), -1);

    QVERIFY(layout->itemsIn(QRectF(0.0, 0.0, MasonryLayout::kSideMargin - 0.5, layout->contentExtent()))
                .isEmpty());
    QVERIFY(layout->itemsIn(QRectF(kViewWidth - MasonryLayout::kSideMargin + 0.5, 0.0,
                                   MasonryLayout::kSideMargin - 0.5, layout->contentExtent()))
                .isEmpty());
    QCOMPARE(layout->itemsIn(QRectF(MasonryLayout::kSideMargin - 1.0, midY - 1.0, 2.0, 2.0)),
             QList<int>({0}));
    QCOMPARE(
        layout->itemsIn(QRectF(kViewWidth - MasonryLayout::kSideMargin - 1.0, midY - 1.0, 2.0, 2.0)),
        QList<int>({3}));

    // Image strip width and X coordinates do not depend on dynamic folder centring.
    const FolderGridLayout centeredFolders = folderGridLayoutFor(
        {.viewWidth = kViewWidth, .iconSize = 256, .itemCount = 3, .textHeight = kTextHeight});
    QVERIFY(centeredFolders.left > FolderGridLayout::kLeftMargin);

    FolderGridLayout uncenteredFolders = centeredFolders;
    uncenteredFolders.left = FolderGridLayout::kLeftMargin;

    MasonryLayoutInput withCenteredFolders;
    withCenteredFolders.viewWidth = kViewWidth;
    withCenteredFolders.targetRowHeight = rowHeight;
    withCenteredFolders.itemCount = 7;
    withCenteredFolders.dirCount = 3;
    withCenteredFolders.folders = centeredFolders;
    withCenteredFolders.sourceSizes = {QSize(), QSize(), QSize(),
                                       QSize(1920, 1080), QSize(1920, 1080),
                                       QSize(1920, 1080), QSize(1920, 1080)};

    MasonryLayoutInput withUncenteredFolders = withCenteredFolders;
    withUncenteredFolders.folders = uncenteredFolders;

    const auto centeredLayout = MasonryLayout::create(withCenteredFolders);
    const auto uncenteredLayout = MasonryLayout::create(withUncenteredFolders);
    for (int i = 3; i < 7; ++i) {
      QCOMPARE(centeredLayout->itemRect(i).left(), uncenteredLayout->itemRect(i).left());
      QCOMPARE(centeredLayout->itemRect(i).width(), uncenteredLayout->itemRect(i).width());
    }
    QCOMPARE(centeredLayout->itemRect(3).left(), static_cast<qreal>(MasonryLayout::kSideMargin));
    QCOMPARE(centeredLayout->itemRect(6).left() + centeredLayout->itemRect(6).width(),
             static_cast<qreal>(kViewWidth - MasonryLayout::kSideMargin));
    QCOMPARE(centeredLayout->rowStart(1) -
                 (centeredLayout->rowStart(0) + centeredLayout->rowExtent(0)),
             static_cast<qreal>(MasonryLayout::kFolderSectionGap));

    // Narrow viewports never collapse row width or height to zero or negative values.
    for (const int narrowWidth : {2 * MasonryLayout::kSideMargin, MasonryLayout::kSideMargin, 0}) {
      MasonryLayoutInput narrow;
      narrow.viewWidth = narrowWidth;
      narrow.targetRowHeight = rowHeight;
      narrow.itemCount = 2;
      narrow.dirCount = 0;
      narrow.sourceSizes = {QSize(1920, 1080), QSize(800, 1200)};
      const auto narrowLayout = MasonryLayout::create(narrow);
      QVERIFY(narrowLayout != nullptr);
      QCOMPARE(narrowLayout->rowCount(), 2);
      for (int i = 0; i < 2; ++i) {
        const QRectF rect = narrowLayout->itemRect(i);
        QCOMPARE(rect.left(), static_cast<qreal>(MasonryLayout::kSideMargin));
        QVERIFY(rect.width() >= 1.0);
        QVERIFY(rect.height() >= 1.0);
      }
      QVERIFY(narrowLayout->contentExtent() > 0.0);
      QCOMPARE(narrowLayout->itemAt(QPointF(0.0, narrowLayout->rowStart(0) + 1.0)), -1);
    }
  }

  void masonryFoldersReserveSingleLabelLine() {
    GridFixture fixture;
    const int textHeight = fixture.grid.layout().cell.textHeight;
    QVERIFY(textHeight > 0);
    const int gridCellHeight = fixture.grid.layout().cellHeight();
    const QSize gridImageArea = fixture.grid.layout().cell.imageArea;
    const int gridLabelTop = fixture.grid.layout().cell.labelTop;
    const int gridFolderTargetHeight =
        fixture.model.requestConfig().targetSize.height();

    fixture.grid.setMasonryEnabled(true);
    const FolderGridLayout masonryFolders = fixture.grid.layout();
    QCOMPARE(masonryFolders.cellHeight(), gridCellHeight - textHeight);
    QCOMPARE(masonryFolders.cell.imageArea, gridImageArea);
    QCOMPARE(masonryFolders.cell.labelTop, gridLabelTop);
    QCOMPARE(fixture.model.requestConfig().folderTargetSize.height(), gridFolderTargetHeight);

    // Toggling back restores the two-line cell height for grid mode.
    fixture.grid.setMasonryEnabled(false);
    QCOMPARE(fixture.grid.layout().cellHeight(), gridCellHeight);
  }

  void masonryScalesFoldersToThreeQuartersOfIconSize() {
    QCOMPARE(MasonryLayout::folderIconSizeFor(128), FolderGridLayout::kMinimumIconSize);
    QCOMPARE(MasonryLayout::folderIconSizeFor(256), 192);
    QCOMPARE(MasonryLayout::folderIconSizeFor(1024), 768);
    QCOMPARE(MasonryLayout::folderIconSizeFor(10), FolderGridLayout::kMinimumIconSize);

    GridFixture fixture(6);
    fixture.model.setDirCount(2);
    fixture.grid.setDevicePixelRatio(1.0);
    fixture.grid.setIconSize(256);

    QCOMPARE(fixture.grid.layout().cell.imageArea, QSize(256, 192));
    QCOMPARE(fixture.model.requestConfig().folderTargetSize, QSize(256, 192));

    QImage folderImage(40, 30, QImage::Format_RGB32);
    folderImage.fill(Qt::gray);
    fixture.model.setThumbnail(
        0,
        ThumbnailEntry{
            .handle = {.image = folderImage},
            .name = u"folder0"_s,
            .info = u"Folder"_s,
            .targetSize = QSize(256, 192),
        });
    QSignalSpy requests(&fixture.model, &ThumbnailListModel::thumbnailsNeeded);

    fixture.grid.setMasonryEnabled(true);
    fixture.grid.tiles()->setViewport(0.0, kViewHeight);
    const QSize expectedMasonryFolder(192, 144);
    QCOMPARE(fixture.grid.layout().cell.imageArea, expectedMasonryFolder);
    QCOMPARE(fixture.model.requestConfig().folderTargetSize, expectedMasonryFolder);
    QCOMPARE(fixture.grid.layout().cell.imageArea.height(),
             MasonryLayout::targetRowHeightFor(256));

    QTRY_VERIFY(!requests.isEmpty());
    bool sawScaledFolderRequest = false;
    for (const QList<QVariant> &args : std::as_const(requests)) {
      const auto batch = args.at(0).value<QList<ThumbnailItemRequest>>();
      for (const ThumbnailItemRequest &req : batch) {
        if (req.index == 0) {
          QCOMPARE(req.targetSize, expectedMasonryFolder);
          sawScaledFolderRequest = true;
        }
      }
    }
    QVERIFY(sawScaledFolderRequest);

    const auto folderTileCell = fixture.grid.tiles()
                                    ->data(fixture.grid.tiles()->index(0, 0),
                                           MasonryTilesModel::CellLayoutRole)
                                    .value<ThumbnailStripLayout>();
    QCOMPARE(folderTileCell.imageArea, expectedMasonryFolder);
    QCOMPARE(folderTileCell.cellWidth, fixture.grid.layout().cellWidth());
    QCOMPARE(folderTileCell.cellHeight, fixture.grid.layout().cellHeight());

    fixture.grid.setMasonryEnabled(false);
    QCOMPARE(fixture.grid.layout().cell.imageArea, QSize(256, 192));
    QCOMPARE(fixture.model.requestConfig().folderTargetSize, QSize(256, 192));
  }

  void folderHandleClearsSourceSizeWhileFilesKeepNoUpscale() {
    GridFixture fixture(4);
    fixture.model.setDirCount(1);
    fixture.grid.setDevicePixelRatio(1.0);
    fixture.grid.setIconSize(256);
    fixture.grid.setMasonryEnabled(true);
    fixture.grid.tiles()->setViewport(0.0, kViewHeight);

    const QSize masonryFolderTarget(192, 144);
    QImage folderImage(masonryFolderTarget, QImage::Format_RGB32);
    folderImage.fill(Qt::gray);
    fixture.model.setThumbnail(
        0,
        ThumbnailEntry{
            .handle = {.image = folderImage, .sourceSize = masonryFolderTarget},
            .name = u"folder0"_s,
            .targetSize = masonryFolderTarget,
        });

    const QSize fileTarget = fixture.model.requestConfig().targetSizeFor(1, 1);
    const QSize tinyFileSize(120, 90);
    QImage fileImage(tinyFileSize, QImage::Format_RGB32);
    fileImage.fill(Qt::blue);
    fixture.model.setThumbnail(
        1,
        ThumbnailEntry{
            .handle = {.image = fileImage, .sourceSize = tinyFileSize},
            .name = u"tiny.png"_s,
            .targetSize = fileTarget,
        });

    const auto folderHandle = fixture.model
                                  .data(fixture.model.index(0), ThumbnailListModel::ThumbnailRole)
                                  .value<ThumbnailHandle>();
    QVERIFY(!folderHandle.sourceSize.isValid());
    QCOMPARE(thumbnailDeviceDrawSize(folderHandle.pixelSize(), folderHandle.sourceSize,
                                     QSize(256, 192), 1.0),
             QSize(256, 192));

    const auto fileHandle = fixture.model
                                .data(fixture.model.index(1), ThumbnailListModel::ThumbnailRole)
                                .value<ThumbnailHandle>();
    QCOMPARE(fileHandle.sourceSize, tinyFileSize);
    QCOMPARE(thumbnailDeviceDrawSize(fileHandle.pixelSize(), fileHandle.sourceSize,
                                     QSize(256, 192), 1.0),
             tinyFileSize);
  }

  void switchingMasonryToGridRequestsFoldersImmediately() {
    GridFixture fixture(4);
    fixture.model.setDirCount(2);
    fixture.grid.setDevicePixelRatio(1.0);
    fixture.grid.setIconSize(256);
    fixture.grid.setMasonryEnabled(true);
    fixture.grid.tiles()->setViewport(0.0, kViewHeight);

    const QSize masonryFolderTarget(192, 144);
    const QSize gridFolderTarget(256, 192);
    QImage folderImage(masonryFolderTarget, QImage::Format_RGB32);
    folderImage.fill(Qt::gray);
    fixture.model.setThumbnail(
        0,
        ThumbnailEntry{
            .handle = {.image = folderImage, .sourceSize = masonryFolderTarget},
            .name = u"folder0"_s,
            .targetSize = masonryFolderTarget,
        });
    fixture.model.setThumbnail(
        1,
        ThumbnailEntry{
            .handle = {.image = folderImage, .sourceSize = masonryFolderTarget},
            .name = u"folder1"_s,
            .targetSize = masonryFolderTarget,
        });

    // While transitioning back to Grid, the existing folder thumbnail must
    // immediately scale to the full Grid box before the reload arrives.
    QSignalSpy requests(&fixture.model, &ThumbnailListModel::thumbnailsNeeded);
    fixture.grid.setMasonryEnabled(false);

    QCOMPARE(requests.count(), 1);
    const auto batch = requests.first().at(0).value<QList<ThumbnailItemRequest>>();
    bool sawFolder0 = false;
    bool sawFolder1 = false;
    for (const ThumbnailItemRequest &req : batch) {
      if (req.index == 0) {
        QCOMPARE(req.targetSize, gridFolderTarget);
        sawFolder0 = true;
      } else if (req.index == 1) {
        QCOMPARE(req.targetSize, gridFolderTarget);
        sawFolder1 = true;
      }
    }
    QVERIFY(sawFolder0);
    QVERIFY(sawFolder1);

    const auto folderHandle = fixture.model
                                  .data(fixture.model.index(0), ThumbnailListModel::ThumbnailRole)
                                  .value<ThumbnailHandle>();
    QCOMPARE(thumbnailDeviceDrawSize(folderHandle.pixelSize(), folderHandle.sourceSize,
                                     gridFolderTarget, 1.0),
             gridFolderTarget);
  }

  void imageSizeProviderCachePreservesAcrossReset() {
    ImageSizeProvider provider;
    const QString path = QStringLiteral("C:/test/sample.jpg");
    const QSize size(1920, 1080);

    QCOMPARE(provider.cachedSize(path), QSize());
    provider.insert(path, size);
    QCOMPARE(provider.cachedSize(path), size);

    // reset() cancels tasks but preserves the LRU cache
    provider.reset();
    QCOMPARE(provider.cachedSize(path), size);

    provider.invalidate(path);
    QCOMPARE(provider.cachedSize(path), QSize());
  }

  void imageSizeProviderNormalizesPathAndRejectsInvalidSize() {
    ImageSizeProvider provider;
    const QString forwardSlash = QStringLiteral("C:/test/folder/Sample.JPG");
    const QString backSlash = QStringLiteral("c:\\test\\folder\\sample.jpg");
    const QSize size(1920, 1080);

    // Invalid sizes should not be cached
    provider.insert(forwardSlash, QSize());
    QCOMPARE(provider.cachedSize(forwardSlash), QSize());

    // Valid size should be accessible with normalized path variations
    provider.insert(forwardSlash, size);
    QCOMPARE(provider.cachedSize(backSlash), size);

    // Invalidation works across path variations
    provider.invalidate(backSlash);
    QCOMPARE(provider.cachedSize(forwardSlash), QSize());
  }

  void imageSizeProviderEvictsLeastRecentlyUsed() {
    // Cache capacity of 2 entries
    ImageSizeProvider provider(2);
    const QString path1 = QStringLiteral("C:/test/1.jpg");
    const QString path2 = QStringLiteral("C:/test/2.jpg");
    const QString path3 = QStringLiteral("C:/test/3.jpg");
    const QString path4 = QStringLiteral("C:/test/4.jpg");

    provider.insert(path1, QSize(100, 100));
    provider.insert(path2, QSize(200, 200));

    // Inserting path3 should evict path1 (the oldest)
    provider.insert(path3, QSize(300, 300));
    QCOMPARE(provider.cachedSize(path1), QSize());
    QCOMPARE(provider.cachedSize(path2), QSize(200, 200));
    QCOMPARE(provider.cachedSize(path3), QSize(300, 300));

    // Accessing path2 refreshes its recency; inserting path4 should evict path3
    QCOMPARE(provider.cachedSize(path2), QSize(200, 200));
    provider.insert(path4, QSize(400, 400));
    QCOMPARE(provider.cachedSize(path3), QSize());
    QCOMPARE(provider.cachedSize(path2), QSize(200, 200));
    QCOMPARE(provider.cachedSize(path4), QSize(400, 400));
  }

  void imageSizeProviderRequestReturnsCachedImmediately() {
    ImageSizeProvider provider;
    const QString path1 = QStringLiteral("C:/test/1.jpg");
    const QString path2 = QStringLiteral("C:/test/2.jpg");
    provider.insert(path1, QSize(800, 600));
    provider.insert(path2, QSize(1024, 768));

    QSignalSpy sizesSpy(&provider, &ImageSizeProvider::sizesReady);
    QSignalSpy finishedSpy(&provider, &ImageSizeProvider::finished);

    provider.request({path1, path2});

    QCOMPARE(sizesSpy.count(), 1);
    const auto results = sizesSpy.first().at(0).value<QList<ImageSizeResult>>();
    QCOMPARE(results.size(), 2);
    QCOMPARE(results.at(0).size, QSize(800, 600));
    QCOMPARE(results.at(1).size, QSize(1024, 768));

    QCOMPARE(finishedSpy.count(), 1);
    QCOMPARE(finishedSpy.first().at(0).toInt(), 2);
    QCOMPARE(finishedSpy.first().at(1).toInt(), 0);
  }

  void pressSelectsAndDoubleClickActivates() {
    GridFixture fixture;
    QSignalSpy activated(&fixture.model, &ThumbnailListModel::activated);
    fixture.grid.press(3, Qt::LeftButton, Qt::NoModifier, fixture.centreOf(3));
    fixture.grid.release(3, Qt::LeftButton, fixture.centreOf(3));
    QCOMPARE(fixture.model.selection(), QList<int>{3});
    QCOMPARE(activated.count(), 0);
    fixture.grid.doubleClick(3, Qt::LeftButton);
    QCOMPARE(activated.count(), 1);
  }

  void selectionMovesFollowTheGrid() {
    GridFixture fixture;
    fixture.model.select(0);
    fixture.grid.selectPrevious();
    QCOMPARE(fixture.model.currentIndex(), 0);
    fixture.grid.selectNext();
    QCOMPARE(fixture.model.currentIndex(), 1);
    fixture.grid.selectBelow();
    QCOMPARE(fixture.model.currentIndex(), 5);
    fixture.grid.selectBelow();
    QCOMPARE(fixture.model.currentIndex(), 9);
    // The last row: down stays.
    fixture.grid.selectBelow();
    QCOMPARE(fixture.model.currentIndex(), 9);
    fixture.grid.selectAbove();
    QCOMPARE(fixture.model.currentIndex(), 5);
    fixture.grid.selectFirst();
    QCOMPARE(fixture.model.currentIndex(), 0);
    fixture.grid.selectLast();
    QCOMPARE(fixture.model.currentIndex(), 9);
  }

  void upReturnsToTheColumnDownLeft() {
    GridFixture fixture;
    // Item 6 is in column 2; below it the short last row ends at 9 (column 1).
    fixture.model.select(6);
    fixture.grid.selectBelow();
    QCOMPARE(fixture.model.currentIndex(), 9);
    fixture.grid.selectAbove();
    QCOMPARE(fixture.model.currentIndex(), 6);
  }

  void pagesMoveFourRows() {
    GridFixture fixture(40);
    fixture.model.select(1);
    fixture.grid.pageDown();
    QCOMPARE(fixture.model.currentIndex(), 1 + 4 * 4);
    fixture.grid.pageUp();
    QCOMPARE(fixture.model.currentIndex(), 1);
  }

  void shiftExtendsTheSelection() {
    GridFixture fixture;
    fixture.model.select(1);
    QVERIFY(fixture.key(Qt::Key_Shift, Qt::ShiftModifier));
    fixture.grid.selectNext();
    fixture.grid.selectNext();
    QCOMPARE(fixture.model.selection(), (QList<int>{1, 2, 3}));
    fixture.grid.selectBelow();
    QCOMPARE(fixture.model.selection(), (QList<int>{1, 2, 3, 4, 5, 6, 7}));
    // Shift-click extends from the same anchor.
    fixture.grid.press(0, Qt::LeftButton, Qt::ShiftModifier, fixture.centreOf(0));
    QCOMPARE(fixture.model.selection(), (QList<int>{1, 0}));
    fixture.grid.keyReleased(Qt::Key_Shift);
    fixture.grid.selectNext();
    QCOMPARE(fixture.model.selection(), QList<int>{1});
  }

  void selectAllKeepsTheCurrentItem() {
    GridFixture fixture;
    fixture.model.select(3);
    fixture.grid.selectAll();
    QCOMPARE(fixture.model.selection().count(), kItemCount);
    QCOMPARE(fixture.model.currentIndex(), 3);
  }

  void activatingOpensTheCurrentItem() {
    GridFixture fixture;
    fixture.model.select(2);
    QSignalSpy activated(&fixture.model, &ThumbnailListModel::activated);
    fixture.grid.activateCurrent();
    QCOMPARE(activated.count(), 1);
    QCOMPARE(activated.first().at(0).toInt(), 2);
  }

  // Every key but Shift is left to the action shortcuts, which move the
  // selection.
  void keysGoToTheActions() {
    GridFixture fixture;
    fixture.model.select(2);
    for (const int key : {Qt::Key_Right, Qt::Key_Return, Qt::Key_Backspace, Qt::Key_Home,
                          Qt::Key_PageDown, Qt::Key_B, Qt::Key_F5})
      QVERIFY(!fixture.key(key));
    QVERIFY(!fixture.key(Qt::Key_A, Qt::ControlModifier));
    QVERIFY(!fixture.key(Qt::Key_B, Qt::ShiftModifier));
    QVERIFY(!fixture.key(Qt::Key_B, Qt::AltModifier));
    QCOMPARE(fixture.model.selection(), QList<int>{2});
    QCOMPARE(fixture.model.currentIndex(), 2);
  }

  void rubberBandSelectsTouchedCells() {
    GridFixture fixture;
    const FolderGridLayout layout = fixture.grid.layout();
    QSignalSpy band(&fixture.grid, &FolderGridController::rubberBandChanged);
    fixture.model.select(9);
    // From the left margin into the second cell of the second row.
    const QPointF start(1.0, 1.0);
    const QPointF end = layout.itemRect(5).topLeft() + QPointF(5.0, 5.0);
    fixture.grid.press(-1, Qt::LeftButton, Qt::NoModifier, start);
    QVERIFY(fixture.model.selection().isEmpty());
    fixture.grid.move(end, Qt::LeftButton, Qt::NoModifier);
    QCOMPARE(fixture.model.selection(), (QList<int>{0, 1, 4, 5}));
    QCOMPARE(fixture.grid.rubberBand(), QRectF(start, end).normalized());
    fixture.grid.release(-1, Qt::LeftButton, end);
    QVERIFY(fixture.grid.rubberBand().isNull());
    QVERIFY(band.count() >= 2);
  }

  void controlRubberBandTogglesAgainstItsStart() {
    GridFixture fixture;
    const FolderGridLayout layout = fixture.grid.layout();
    fixture.model.select(0);
    fixture.grid.press(-1, Qt::LeftButton, Qt::ControlModifier, QPointF(1.0, 1.0));
    QCOMPARE(fixture.model.selection(), QList<int>{0});
    const QPointF end = layout.itemRect(1).topLeft() + QPointF(5.0, 5.0);
    fixture.grid.move(end, Qt::LeftButton, Qt::ControlModifier);
    QCOMPARE(fixture.model.selection(), QList<int>{1});
    fixture.grid.release(-1, Qt::LeftButton, end);
  }

  void rightClickOpensTheMenuUnlessItWasAGesture() {
    GridFixture fixture(100);
    QSignalSpy menu(&fixture.grid, &FolderGridController::contextMenuRequested);
    const QPointF point = fixture.centreOf(2);
    fixture.grid.press(2, Qt::RightButton, Qt::NoModifier, point);
    fixture.grid.release(2, Qt::RightButton, point);
    QCOMPARE(menu.count(), 1);
    QCOMPARE(menu.first().at(0).toPointF(), point);
    QCOMPARE(fixture.model.selection(), QList<int>{2});

    fixture.grid.press(2, Qt::RightButton, Qt::NoModifier, point);
    fixture.grid.move(point + QPointF(0.0, ThumbnailListModel::kGestureThreshold + 1.0),
                      Qt::RightButton, Qt::NoModifier);
    fixture.grid.release(2, Qt::RightButton, point);
    QCOMPARE(menu.count(), 1);
  }

  void middleClickPreparesSelectionWhileBackAndForwardKeepIt() {
    GridFixture fixture(100);
    // Selecting an unselected item on middle-click replaces selection.
    fixture.grid.prepareShortcutPress(3, Qt::MiddleButton);
    QCOMPARE(fixture.model.selection(), QList<int>{3});

    // Back, forward and extra buttons keep the selection unchanged even over another item.
    fixture.grid.prepareShortcutPress(1, Qt::BackButton);
    QCOMPARE(fixture.model.selection(), QList<int>{3});
    fixture.grid.prepareShortcutPress(2, Qt::ForwardButton);
    QCOMPARE(fixture.model.selection(), QList<int>{3});
    fixture.grid.prepareShortcutPress(0, Qt::ExtraButton3);
    QCOMPARE(fixture.model.selection(), QList<int>{3});

    // Middle-clicking inside a multi-selection or on empty space keeps it.
    fixture.model.select({1, 3, 4});
    fixture.grid.prepareShortcutPress(3, Qt::MiddleButton);
    QCOMPARE(fixture.model.selection(), (QList<int>{1, 3, 4}));
    fixture.grid.prepareShortcutPress(-1, Qt::MiddleButton);
    QCOMPARE(fixture.model.selection(), (QList<int>{1, 3, 4}));
  }

  void controlWheelZoomsAndStoresTheSize() {
    GridFixture fixture;
    QSignalSpy committed(&fixture.grid, &FolderGridController::iconSizeCommitted);
    QSignalSpy scrolls(&fixture.model, &ThumbnailListModel::scrollRequested);
    fixture.grid.wheel({0, kWheelStep}, {}, Qt::ControlModifier);
    QCOMPARE(fixture.grid.iconSize(), kIconSize + FolderGridLayout::kZoomStep);
    QCOMPARE(committed.count(), 1);
    QCOMPARE(committed.first().at(0).toInt(), kIconSize + FolderGridLayout::kZoomStep);
    // The thumbnails are requested again at the new size.
    const int zoomedSize = kIconSize + FolderGridLayout::kZoomStep;
    QCOMPARE(fixture.model.requestConfig().targetSize,
             QSize(zoomedSize, qRound(zoomedSize * ThumbnailStripLayout::kImageAspect)));
    fixture.grid.wheel({0, -kWheelStep}, {}, Qt::ControlModifier);
    fixture.grid.wheel({0, -kWheelStep}, {}, Qt::ControlModifier);
    QCOMPARE(fixture.grid.iconSize(), FolderGridLayout::kMinimumIconSize);
    QCOMPARE(scrolls.count(), 0);
  }

  void sliderIsLogarithmicAndStoresOnRelease() {
    GridFixture fixture;
    QSignalSpy committed(&fixture.grid, &FolderGridController::iconSizeCommitted);
    QCOMPARE(FolderGridController::zoomSliderMinimum(), 700);
    QCOMPARE(FolderGridController::zoomSliderMaximum(), 1000);
    fixture.grid.setZoomSliderPressed(true);
    // Hundredths of log2 of the size, without snapping.
    fixture.grid.setZoomSliderValue(805);
    QCOMPARE(fixture.grid.iconSize(), 265);
    QCOMPARE(fixture.grid.zoomSliderValue(), 805);
    fixture.grid.setZoomSliderValue(850);
    QCOMPARE(fixture.grid.iconSize(), 362);
    QCOMPARE(committed.count(), 0);
    fixture.grid.setZoomSliderPressed(false);
    QCOMPARE(committed.count(), 1);
    QCOMPARE(committed.first().at(0).toInt(), 362);
  }

  void resetRestoresAndStoresTheDefaultSize() {
    GridFixture fixture;
    QSignalSpy committed(&fixture.grid, &FolderGridController::iconSizeCommitted);
    fixture.grid.setZoomSliderValue(850);
    QCOMPARE(fixture.grid.iconSize(), 362);
    fixture.grid.resetIconSize();
    QCOMPARE(fixture.grid.iconSize(), FolderGridLayout::kDefaultIconSize);
    QCOMPARE(committed.count(), 2);
    QCOMPARE(committed.last().at(0).toInt(), FolderGridLayout::kDefaultIconSize);
  }

  void dropsKeepTheirTargetAndAction() {
    GridFixture fixture;
    QSignalSpy over(&fixture.grid, &FolderGridController::draggedOver);
    QSignalSpy dropped(&fixture.grid, &FolderGridController::urlsDropped);
    QVERIFY(FolderGridController::acceptsDropAction(Qt::CopyAction));
    QVERIFY(FolderGridController::acceptsDropAction(Qt::MoveAction));
    QVERIFY(!FolderGridController::acceptsDropAction(Qt::LinkAction));

    fixture.grid.dragMoved(3);
    QCOMPARE(over.last().at(0).toInt(), 3);
    // The presenter frames a folder; a new target removes the frame.
    fixture.model.setDragHover(3);
    fixture.grid.dragMoved(42);
    QCOMPARE(over.last().at(0).toInt(), -1);
    QVERIFY(!fixture.model.data(fixture.model.index(3), ThumbnailListModel::DragHoverRole).toBool());

    const QList<QUrl> urls{QUrl::fromLocalFile(u"C:/images/a.png"_s)};
    QVERIFY(fixture.grid.requestDrop(urls, nullptr, 3, QPointF(10, 20)));
    fixture.grid.completePendingDrop(Qt::MoveAction);
    QCOMPARE(dropped.count(), 1);
    QCOMPARE(dropped.first().at(0).value<QList<QUrl>>(), urls);
    QCOMPARE(dropped.first().at(2).toInt(), -1);
    QCOMPARE(dropped.first().at(3).value<Qt::DropAction>(), Qt::MoveAction);
    QVERIFY(fixture.grid.requestDrop(urls, nullptr, 3, QPointF(10, 20)));
    QTest::ignoreMessage(QtWarningMsg, "FolderGridController ignores a drop with action 4");
    fixture.grid.completePendingDrop(Qt::LinkAction);
    QCOMPARE(dropped.count(), 1);
  }

  void dropMenuValidatesTargetsAndDispatchesPendingGridDrop() {
    GridFixture fixture;
    fixture.model.setDirCount(2);
    fixture.model.select(QList<int>{0});
    QObject internalSource;
    const QList<QUrl> urls{QUrl::fromLocalFile(u"C:/images/a.png"_s)};
    QSignalSpy menuRequested(&fixture.grid, &FolderGridController::dropMenuRequested);
    QSignalSpy menuClosed(&fixture.grid, &FolderGridController::dropMenuClosed);
    QSignalSpy dropped(&fixture.grid, &FolderGridController::urlsDropped);

    // Folders not in the current selection accept drops; external drops onto
    // empty space or file cells fall back to the current folder (-1), while
    // internal drops onto files, current folder or selected folders are rejected.
    QVERIFY(fixture.grid.canDropAt(nullptr, 1));
    QVERIFY(fixture.grid.canDropAt(&internalSource, 1));
    QVERIFY(!fixture.grid.canDropAt(&internalSource, 0));
    QVERIFY(fixture.grid.canDropAt(nullptr, -1));
    QVERIFY(!fixture.grid.canDropAt(&internalSource, -1));
    QVERIFY(fixture.grid.canDropAt(nullptr, 2));
    QVERIFY(!fixture.grid.canDropAt(&internalSource, 2));

    QVERIFY(!fixture.grid.requestDrop(urls, &internalSource, 2, QPointF(10, 20)));
    QVERIFY(!fixture.grid.requestDrop(urls, &internalSource, 0, QPointF(10, 20)));
    QCOMPARE(menuRequested.count(), 0);

    // External drop over a file targets the current directory (-1).
    QVERIFY(fixture.grid.requestDrop(urls, nullptr, 2, QPointF(10, 20)));
    QCOMPARE(menuRequested.count(), 1);
    fixture.grid.completePendingDrop(Qt::CopyAction);
    QCOMPARE(dropped.count(), 1);
    QCOMPARE(dropped.first().at(2).toInt(), -1);
    QCOMPARE(dropped.first().at(3).value<Qt::DropAction>(), Qt::CopyAction);

    // Choosing Move completes the pending drop; cancelling clears it.
    QVERIFY(fixture.grid.requestDrop(urls, &internalSource, 1, QPointF(15, 25)));
    QCOMPARE(menuRequested.count(), 2);
    QCOMPARE(menuRequested.last().at(0).toPointF(), QPointF(15, 25));
    fixture.grid.completePendingDrop(Qt::MoveAction);
    QCOMPARE(dropped.count(), 2);
    QCOMPARE(dropped.last().at(0).value<QList<QUrl>>(), urls);
    QCOMPARE(dropped.last().at(2).toInt(), 1);
    QCOMPARE(dropped.last().at(3).value<Qt::DropAction>(), Qt::MoveAction);

    QVERIFY(fixture.grid.requestDrop(urls, nullptr, -1, QPointF(5, 5)));
    fixture.grid.cancelPendingDrop();
    QCOMPARE(menuClosed.count(), 1);
    fixture.grid.completePendingDrop(Qt::CopyAction);
    QCOMPARE(dropped.count(), 2);

    // Structural model updates invalidate an indexed pending drop and close the menu.
    QVERIFY(fixture.grid.requestDrop(urls, &internalSource, 1, QPointF(15, 25)));
    fixture.model.insertItem(0);
    QCOMPARE(menuClosed.count(), 2);
    fixture.grid.completePendingDrop(Qt::CopyAction);
    QCOMPARE(dropped.count(), 2);

    QVERIFY(fixture.grid.requestDrop(urls, nullptr, -1, QPointF(5, 5)));
    fixture.model.populate(4);
    QCOMPARE(menuClosed.count(), 3);
    fixture.grid.completePendingDrop(Qt::CopyAction);
    QCOMPARE(dropped.count(), 2);
  }

  void selectedImagesSkipFolders() {
    GridFixture fixture;
    QSignalSpy changed(&fixture.grid, &FolderGridController::selectedImageCountChanged);
    fixture.model.setDirCount(2);
    fixture.model.select(QList<int>{0, 1, 2, 3});
    QCOMPARE(fixture.grid.selectedImageCount(), 2);
    fixture.model.setDirCount(3);
    QCOMPARE(fixture.grid.selectedImageCount(), 1);
    QCOMPARE(changed.count(), 2);
  }

  void labelColourContrastsWithTheSurface() {
    QCOMPARE(FolderGridController::labelTextColor(QColor(Qt::white)), QColor(Qt::black));
    QCOMPARE(FolderGridController::labelTextColor(QColor(30, 30, 30)), QColor(Qt::white));
  }

  //--- format filter --------------------------------------------------------
  void formatFilterStartsANewSetFromAllFormats() {
    FormatFilterModel filter(testCategories());
    QSignalSpy selected(&filter, &FormatFilterModel::filterSelected);
    QVERIFY(filter.allFormats());
    QCOMPARE(filter.displayText(), u"All formats"_s);
    filter.setFormatChecked(1, true);
    QCOMPARE(filter.displayText(), u"PNG"_s);
    QCOMPARE(selected.last().at(0).toStringList(), QStringList{u"png"_s});
    QCOMPARE(filter.data(filter.index(0), FormatFilterModel::CheckStateRole).toInt(),
             static_cast<int>(Qt::PartiallyChecked));
    filter.setFormatChecked(0, true);
    QCOMPARE(filter.displayText(), u"Custom"_s);
    QCOMPARE(filter.data(filter.index(0), FormatFilterModel::CheckStateRole).toInt(),
             static_cast<int>(Qt::Checked));
    QCOMPARE(selected.last().at(0).toStringList(),
             (QStringList{u"jpg"_s, u"jpeg"_s, u"png"_s}));
  }

  void formatFilterCategoriesAndEmptySets() {
    FormatFilterModel filter(testCategories());
    QSignalSpy selected(&filter, &FormatFilterModel::filterSelected);
    filter.setCategoryChecked(1, true);
    QCOMPARE(selected.last().at(0).toStringList(), (QStringList{u"cr2"_s, u"nef"_s}));
    // Unchecking the last format shows all formats again.
    filter.setCategoryChecked(1, false);
    QVERIFY(filter.allFormats());
    QVERIFY(selected.last().at(0).toStringList().isEmpty());
    filter.setFormatChecked(0, true);
    filter.selectAllFormats();
    QVERIFY(filter.allFormats());
    QCOMPARE(selected.count(), 4);
    const QVariantList formats =
        filter.data(filter.index(0), FormatFilterModel::FormatsRole).toList();
    QCOMPARE(formats.size(), 2);
    QCOMPARE(formats.at(1).toMap().value(u"label"_s).toString(), u"PNG"_s);
    QCOMPARE(formats.at(1).toMap().value(u"index"_s).toInt(), 1);
  }

  void formatFilterShowsTheStoredExtensions() {
    FormatFilterModel filter(testCategories());
    QSignalSpy selected(&filter, &FormatFilterModel::filterSelected);
    filter.setCheckedExtensions({u"NEF"_s});
    QCOMPARE(filter.displayText(), u"RAW"_s);
    QCOMPARE(filter.checkedExtensions(), (QStringList{u"cr2"_s, u"nef"_s}));
    filter.setCheckedExtensions({u"xyz"_s});
    QVERIFY(filter.allFormats());
    QCOMPARE(selected.count(), 0);
    QTest::ignoreMessage(QtWarningMsg, "FormatFilterModel has no format 7");
    filter.setFormatChecked(7, true);
  }

  //--- bookmarks ------------------------------------------------------------
  void bookmarksHoldTheHomeFolderWhenEmpty() {
    BookmarksModel bookmarks(u"C:/Users/me"_s);
    QSignalSpy changed(&bookmarks, &BookmarksModel::pathsChanged);
    bookmarks.setPaths({});
    QCOMPARE(bookmarks.paths(), QStringList{u"C:/Users/me"_s});
    QCOMPARE(changed.count(), 1);
    QCOMPARE(bookmarkNames(bookmarks), QStringList{u"me"_s});
  }

  void bookmarksAddMoveAndRemove() {
    BookmarksModel bookmarks(u"C:/home"_s);
    QSignalSpy changed(&bookmarks, &BookmarksModel::pathsChanged);
    bookmarks.setPaths({u"C:/a"_s, u"C:/b"_s, u"C:/a"_s});
    QCOMPARE(bookmarks.paths(), (QStringList{u"C:/a"_s, u"C:/b"_s}));
    QCOMPARE(changed.count(), 0);
    bookmarks.add(u"C:/c"_s);
    bookmarks.add(u"C:/a"_s);
    QCOMPARE(bookmarks.paths(), (QStringList{u"C:/a"_s, u"C:/b"_s, u"C:/c"_s}));
    bookmarks.moveUp(u"C:/c"_s);
    QCOMPARE(bookmarks.paths(), (QStringList{u"C:/a"_s, u"C:/c"_s, u"C:/b"_s}));
    bookmarks.moveDown(u"C:/a"_s);
    QCOMPARE(bookmarks.paths(), (QStringList{u"C:/c"_s, u"C:/a"_s, u"C:/b"_s}));
    bookmarks.move(0, 2);
    QCOMPARE(bookmarks.paths(), (QStringList{u"C:/a"_s, u"C:/b"_s, u"C:/c"_s}));
    bookmarks.move(2, 0);
    QCOMPARE(bookmarks.paths(), (QStringList{u"C:/c"_s, u"C:/a"_s, u"C:/b"_s}));
    bookmarks.remove(u"C:/a"_s);
    QCOMPARE(bookmarks.paths(), (QStringList{u"C:/c"_s, u"C:/b"_s}));
    QCOMPARE(changed.count(), 6);
    QCOMPARE(changed.last().at(0).toStringList(), bookmarks.paths());
    // A drive root shows its path.
    bookmarks.add(u"D:/"_s);
    QCOMPARE(bookmarkNames(bookmarks).last(), u"D:\\"_s);
  }

  void bookmarksTakeDroppedFolders() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(QDir(dir.path()).mkdir(u"folder"_s));
    QFile file(dir.filePath(u"image.png"_s));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    BookmarksModel bookmarks(u"C:/home"_s);
    bookmarks.setPaths({u"C:/a"_s});
    QVERIFY(!bookmarks.addFolders({QUrl::fromLocalFile(file.fileName())}));
    QVERIFY(bookmarks.addFolders({QUrl::fromLocalFile(dir.filePath(u"folder"_s))}));
    QCOMPARE(bookmarks.paths().last(), dir.filePath(u"folder"_s));
    QSignalSpy current(&bookmarks, &BookmarksModel::currentPathChanged);
    bookmarks.setCurrentPath(u"C:/a"_s);
    bookmarks.setCurrentPath(u"C:/a"_s);
    QCOMPARE(current.count(), 1);
  }

  //--- folder view controller ---------------------------------------------
  void placesPanelNeedsRoomAndTheButton() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy stored(&view, &FolderViewController::placesPanelEnabledRequested);
    QVERIFY(!view.isPlacesPanelShown());
    view.setPlacesPanelEnabled(true);
    QVERIFY(view.isPlacesPanelShown());
    QCOMPARE(stored.count(), 1);
    view.togglePlacesPanel();
    QVERIFY(!view.isPlacesPanelEnabled());
    QCOMPARE(stored.count(), 2);
    view.togglePlacesPanel();
    QVERIFY(view.isPlacesPanelEnabled());
    QVERIFY(view.isPlacesPanelShown());
    QCOMPARE(stored.count(), 3);
    view.setViewWidth(FolderViewController::kPlacesPanelMinimumViewWidth - 1);
    QVERIFY(!view.isPlacesPanelShown());
    view.setViewWidth(FolderViewController::kPlacesPanelMinimumViewWidth);
    QVERIFY(view.isPlacesPanelShown());

    QSignalSpy width(&view, &FolderViewController::placesPanelWidthRequested);
    view.resizePlacesPanel(10);
    QCOMPARE(view.placesPanelWidth(), FolderViewController::kPlacesPanelMinimumWidth);
    QCOMPARE(width.count(), 0);
    view.resizePlacesPanel(400);
    QCOMPARE(width.last().at(0).toInt(), 400);
  }

  void settingsAreApplied() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy exitButton(&view, &FolderViewController::exitButtonVisibleChanged);
    QVERIFY(!view.isExitButtonVisible());

    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.placesPanel = true;
    settings.folderView.placesPanelWidth = 333;
    settings.folderView.treeExpanded = false;
    settings.folderView.folderSortingMode = Enums::SortingMode::TimeDescending;
    settings.folderView.formatFilter = {u"png"_s};
    settings.folderView.bookmarks = {u"C:/x"_s, u"C:/y"_s};
    settings.folderView.iconSize = 200;
    settings.folderView.standbyMode = true;
    view.applySettings(settings);
    QVERIFY(view.isPlacesPanelEnabled());
    QCOMPARE(view.placesPanelWidth(), 333);
    QVERIFY(!view.treeExpanded());
    QCOMPARE(view.folderSortingMode(), static_cast<int>(Enums::SortingMode::TimeDescending));
    QCOMPARE(view.formatFilter()->displayText(), u"PNG"_s);
    QVERIFY(view.formatFilter()->checkedExtensions().contains(u"png"_s));
    QCOMPARE(view.bookmarks()->paths(), (QStringList{u"C:/x"_s, u"C:/y"_s}));
    QCOMPARE(grid.iconSize(), 200);
    QVERIFY(view.isExitButtonVisible());
    QCOMPARE(exitButton.count(), 1);

    // Reapplying the same standby setting emits no duplicate signal.
    view.applySettings(settings);
    QCOMPARE(exitButton.count(), 1);

    settings.folderView.standbyMode = false;
    view.applySettings(settings);
    QVERIFY(!view.isExitButtonVisible());
    QCOMPARE(exitButton.count(), 2);

    // Constructing the controller with standby enabled initializes the flag.
    settings.folderView.standbyMode = true;
    FolderGridController standbyGrid(model, settings);
    FolderViewController standbyView(standbyGrid, settings, u"C:/home"_s);
    QVERIFY(standbyView.isExitButtonVisible());
  }

  void windowCloseIsRequested() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy closeRequested(&view, &FolderViewController::closeWindowRequested);
    view.requestWindowClose();
    QCOMPARE(closeRequested.count(), 1);
  }

  void windowMinimizeAndRestoreRequireFullscreen() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy minimizeSpy(&view, &FolderViewController::minimizeRequested);
    QSignalSpy restoreSpy(&view, &FolderViewController::restoreWindowedRequested);

    view.requestMinimize();
    view.requestRestoreWindowed();
    QCOMPARE(minimizeSpy.count(), 0);
    QCOMPARE(restoreSpy.count(), 0);

    view.setFullscreen(true);
    view.requestMinimize();
    view.requestRestoreWindowed();
    QCOMPARE(minimizeSpy.count(), 1);
    QCOMPARE(restoreSpy.count(), 1);
  }

  void nameFilterIsPublishedAfterTheDelay() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy selected(&view, &FolderViewController::nameFilterSelected);
    view.editNameFilter(u"a"_s);
    view.editNameFilter(u"ab"_s);
    QCOMPARE(selected.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(selected.count(), 1, kWaitMs);
    QCOMPARE(selected.first().at(0).toString(), u"ab"_s);
    QCOMPARE(view.nameFilter(), u"ab"_s);
  }

  void nameFilterFocusNeedsTheActiveView() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy focus(&view, &FolderViewController::nameFilterFocusRequested);
    view.focusNameFilter();
    QCOMPARE(focus.count(), 0);
    view.setActive(true);
    view.focusNameFilter();
    QCOMPARE(focus.count(), 1);
  }

  void sortingRequestsAreChecked() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy sorting(&view, &FolderViewController::sortingSelected);
    QSignalSpy folderSorting(&view, &FolderViewController::folderSortingSelected);
    view.selectSorting(static_cast<int>(Enums::SortingMode::SizeDescending));
    QCOMPARE(sorting.last().at(0).value<Enums::SortingMode>(), Enums::SortingMode::SizeDescending);
    view.selectFolderSorting(static_cast<int>(Enums::SortingMode::Time));
    QCOMPARE(folderSorting.last().at(0).value<Enums::SortingMode>(), Enums::SortingMode::Time);
    QTest::ignoreMessage(QtWarningMsg, "FolderViewController ignores the sorting mode 9");
    view.selectSorting(9);
    QCOMPARE(sorting.count(), 1);
    // The indicators follow Core without publishing.
    view.setSortingMode(Enums::SortingMode::Name);
    QCOMPARE(view.sortingMode(), static_cast<int>(Enums::SortingMode::Name));
    QCOMPARE(sorting.count(), 1);
  }

  void inactiveInitKeepsFolderViewUncreated() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy created(&view, &FolderViewController::createdChanged);
    QSignalSpy treeRequests(&view, &FolderViewController::folderTreeRequested);
    view.setActive(false);
    QVERIFY(!view.isCreated());
    QCOMPARE(created.count(), 0);
    QCOMPARE(treeRequests.count(), 0);
  }

  void firstActivationAsksForTheTree() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy created(&view, &FolderViewController::createdChanged);
    QSignalSpy treeRequests(&view, &FolderViewController::folderTreeRequested);
    view.setActive(true);
    QVERIFY(view.isCreated());
    QCOMPARE(created.count(), 1);
    QCOMPARE(treeRequests.count(), 1);
    QFileSystemModel tree;
    view.setFolderTree(&tree);
    view.setActive(false);
    view.setActive(true);
    QCOMPARE(created.count(), 1);
    QCOMPARE(treeRequests.count(), 1);
    view.setFolderTree(nullptr);
  }

  void readyAtOnceWithoutTheTree() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy ready(&view, &FolderViewController::filesystemViewReady);
    // Nothing is ready before the view is laid out.
    view.setDirectoryPath(u"Z:/missing/folder"_s);
    QCOMPARE(ready.count(), 0);
    // The places panel is off.
    view.setViewWidth(kFourColumnWidth);
    QCOMPARE(ready.count(), 1);
    view.setDirectoryPath(u"Z:/missing/other"_s);
    QCOMPARE(ready.count(), 2);

    // Shown with the tree: the parent never loads until the tree hides.
    view.setPlacesPanelEnabled(true);
    view.setDirectoryPath(u"Z:/missing/folder"_s);
    QCOMPARE(ready.count(), 2);
    QSignalSpy stored(&view, &FolderViewController::treeExpandedRequested);
    view.toggleTree();
    QCOMPARE(ready.count(), 3);
    QCOMPARE(stored.last().at(0).toBool(), false);
  }

  void readyOnceTheTreeLoadedTheParent() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(QDir(dir.path()).mkpath(u"a/b"_s));
    QVERIFY(QDir(dir.path()).mkdir(u"c"_s));
    const QString path = QDir(dir.path()).filePath(u"a/b"_s);

    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.placesPanel = true;
    FolderViewController view(grid, settings, u"C:/home"_s);
    view.setViewWidth(kFourColumnWidth);
    QFileSystemModel tree;
    tree.setFilter(QDir::NoDotAndDotDot | QDir::AllDirs);
    tree.setRootPath(QString());
    view.setFolderTree(&tree);
    QSignalSpy ready(&view, &FolderViewController::filesystemViewReady);
    QSignalSpy current(&view, &FolderViewController::currentFolderChanged);
    view.setDirectoryPath(path);
    QCOMPARE(current.count(), 1);
    QVERIFY(view.hasCurrentFolder());
    QCOMPARE(tree.filePath(view.currentFolder()), path);
    QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, kTreeLoadTimeoutMs);
    // The folders above are listed like an expanded widget tree: the
    // sibling of the parent shows.
    QTRY_COMPARE_WITH_TIMEOUT(tree.rowCount(tree.index(dir.path())), 2, kTreeLoadTimeoutMs);

    // A refresh waits again.
    view.beginFolderTreeRefresh(path);
    emit tree.directoryLoaded(QDir(dir.path()).filePath(u"a"_s));
    view.endFolderTreeRefresh();
    QCOMPARE(ready.count(), 2);

    QSignalSpy selected(&view, &FolderViewController::directorySelected);
    QSignalSpy newTab(&view, &FolderViewController::openDirectoryInNewTabRequested);
    view.openFolder(view.currentFolder());
    QCOMPARE(selected.last().at(0).toString(), path);
    view.openFolderInNewTab(view.currentFolder());
    QCOMPARE(newTab.count(), 1);
    QCOMPARE(newTab.last().at(0).toString(), path);
    QCOMPARE(newTab.last().at(1).toBool(), false);
    QTest::ignoreMessage(QtWarningMsg,
                         "FolderViewController cannot open a folder outside the folder tree");
    view.openFolderInNewTab({});
    QCOMPARE(newTab.count(), 1);
    view.setFolderTree(nullptr);
  }

  void driveRootEmitsFilesystemViewReadyWithoutWaiting() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.placesPanel = true;
    FolderViewController view(grid, settings, u"C:/home"_s);
    view.setViewWidth(kFourColumnWidth);
    QFileSystemModel tree;
    tree.setFilter(QDir::NoDotAndDotDot | QDir::AllDirs);
    tree.setRootPath(QString());
    view.setFolderTree(&tree);
    QSignalSpy ready(&view, &FolderViewController::filesystemViewReady);

    const QString rootPath = QDir::rootPath();
    view.setDirectoryPath(rootPath);
    // A folder with no valid parent in the tree model (a drive root) must emit
    // filesystemViewReady as soon as the index is valid, without waiting for
    // directoryLoaded of mDirectoryToLoad.
    QCOMPARE(ready.count(), 1);
    QVERIFY(view.hasCurrentFolder());
    QVERIFY(!view.currentFolder().parent().isValid());
    view.setFolderTree(nullptr);
  }

  void dropMenuQueuesAndDispatchesPlacesDrops() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(QDir(dir.path()).mkdir(u"folder"_s));
    QFile file(dir.filePath(u"image.png"_s));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    const QUrl fileUrl = QUrl::fromLocalFile(file.fileName());
    const QUrl folderUrl = QUrl::fromLocalFile(dir.filePath(u"folder"_s));

    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy menuRequested(&view, &FolderViewController::dropMenuRequested);
    QSignalSpy menuClosed(&view, &FolderViewController::dropMenuClosed);
    QSignalSpy copies(&view, &FolderViewController::copyUrlsRequested);
    QSignalSpy moves(&view, &FolderViewController::moveUrlsRequested);

    // Dropping only a folder onto a bookmark bookmarks it without a transfer menu.
    QVERIFY(view.requestDropOnBookmark({folderUrl}, u"C:/bookmarked"_s, QPointF(8, 12)));
    QVERIFY(view.bookmarks()->paths().contains(dir.filePath(u"folder"_s)));
    QCOMPARE(menuRequested.count(), 0);
    // Only folders are taken by the header.
    QVERIFY(!view.dropFoldersOnBookmarks({fileUrl}));

    // Dropping a file onto a bookmark opens the menu and dispatches Copy/Move.
    QVERIFY(view.requestDropOnBookmark({fileUrl}, u"C:/bookmarked"_s, QPointF(8, 12)));
    QCOMPARE(menuRequested.count(), 1);
    view.completePendingDrop(Qt::CopyAction);
    QCOMPARE(copies.count(), 1);
    QCOMPARE(copies.first().at(0).value<QList<QString>>(), QList<QString>{file.fileName()});
    QCOMPARE(copies.first().at(1).toString(), u"C:/bookmarked"_s);

    QFileSystemModel tree;
    view.setFolderTree(&tree);
    const QModelIndex target = tree.index(dir.filePath(u"folder"_s));
    // Dropping a folder onto itself is ignored.
    QVERIFY(!view.requestDropOnFolder({folderUrl}, target, QPointF(10, 10)));
    QCOMPARE(menuRequested.count(), 1);

    QVERIFY(view.requestDropOnFolder({fileUrl}, target, QPointF(20, 30)));
    QCOMPARE(menuRequested.count(), 2);
    view.completePendingDrop(Qt::MoveAction);
    QCOMPARE(moves.count(), 1);
    QCOMPARE(moves.first().at(0).value<QList<QString>>(), QList<QString>{file.fileName()});
    QCOMPARE(moves.first().at(1).toString(), dir.filePath(u"folder"_s));

    QVERIFY(view.requestDropOnFolder({fileUrl}, target, QPointF(20, 30)));
    view.cancelPendingDrop();
    QCOMPARE(menuClosed.count(), 1);
    view.completePendingDrop(Qt::CopyAction);
    QCOMPARE(copies.count(), 1);

    QTest::ignoreMessage(QtWarningMsg,
                         "FolderViewController cannot drop onto a folder outside the folder tree");
    QVERIFY(!view.requestDropOnFolder({fileUrl}, {}, QPointF(20, 30)));
    view.setFolderTree(nullptr);
  }

  void dropActionSettingSkipsMenuWhenConfigured() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(QDir(dir.path()).mkdir(u"folder"_s));
    QFile file(dir.filePath(u"image.png"_s));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    const QUrl fileUrl = QUrl::fromLocalFile(file.fileName());

    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.dropAction = Enums::FolderDropAction::Copy;

    ThumbnailListModel model;
    model.populate(4);
    model.setDirCount(2);
    FolderGridController grid(model, settings);
    FolderViewController view(grid, settings, u"C:/home"_s);
    QFileSystemModel tree;
    view.setFolderTree(&tree);
    const QModelIndex treeTarget = tree.index(dir.filePath(u"folder"_s));

    QSignalSpy gridMenu(&grid, &FolderGridController::dropMenuRequested);
    QSignalSpy gridDropped(&grid, &FolderGridController::urlsDropped);
    QSignalSpy viewMenu(&view, &FolderViewController::dropMenuRequested);
    QSignalSpy copies(&view, &FolderViewController::copyUrlsRequested);
    QSignalSpy moves(&view, &FolderViewController::moveUrlsRequested);

    // Copy setting dispatches CopyAction directly without opening the menu.
    QVERIFY(grid.requestDrop({fileUrl}, nullptr, 1, QPointF(10, 10)));
    QCOMPARE(gridMenu.count(), 0);
    QCOMPARE(gridDropped.count(), 1);
    QCOMPARE(gridDropped.last().at(3).value<Qt::DropAction>(), Qt::CopyAction);

    QVERIFY(view.requestDropOnFolder({fileUrl}, treeTarget, QPointF(10, 10)));
    QVERIFY(view.requestDropOnBookmark({fileUrl}, u"C:/bookmarked"_s, QPointF(10, 10)));
    QCOMPARE(viewMenu.count(), 0);
    QCOMPARE(copies.count(), 2);

    // Move setting dispatches MoveAction directly without opening the menu.
    settings.folderView.dropAction = Enums::FolderDropAction::Move;
    view.applySettings(settings);
    QVERIFY(grid.requestDrop({fileUrl}, nullptr, 1, QPointF(10, 10)));
    QCOMPARE(gridMenu.count(), 0);
    QCOMPARE(gridDropped.count(), 2);
    QCOMPARE(gridDropped.last().at(3).value<Qt::DropAction>(), Qt::MoveAction);

    QVERIFY(view.requestDropOnFolder({fileUrl}, treeTarget, QPointF(10, 10)));
    QVERIFY(view.requestDropOnBookmark({fileUrl}, u"C:/bookmarked"_s, QPointF(10, 10)));
    QCOMPARE(viewMenu.count(), 0);
    QCOMPARE(moves.count(), 2);
    view.setFolderTree(nullptr);
  }

  void bookmarkDialogFolders() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy selected(&view, &FolderViewController::directorySelected);
    QSignalSpy newTab(&view, &FolderViewController::openDirectoryInNewTabRequested);
    view.openBookmark(u"C:/bookmarked"_s);
    QCOMPARE(selected.last().at(0).toString(), u"C:/bookmarked"_s);
    view.openBookmarkInNewTab(u"C:/bookmarked"_s);
    QCOMPARE(newTab.count(), 1);
    QCOMPARE(newTab.last().at(0).toString(), u"C:/bookmarked"_s);
    QCOMPARE(newTab.last().at(1).toBool(), false);
    view.openBookmarkInNewTab(QString());
    QCOMPARE(newTab.count(), 1);
    QCOMPARE(view.bookmarkDialogFolder(), QUrl::fromLocalFile(u"C:/home"_s));
    view.setDirectoryPath(dir.path());
    QCOMPARE(view.bookmarkDialogFolder(), QUrl::fromLocalFile(dir.path()));
    view.addBookmark(QUrl::fromLocalFile(dir.path()));
    QVERIFY(view.bookmarks()->paths().contains(dir.path()));
    QCOMPARE(view.bookmarks()->currentPath(), dir.path());
  }

  //--- video support --------------------------------------------------------
  void formatFilterShowsVideoGroupInsideOtherOnlyWhenEnabled() {
    FormatFilterModel filter;
    const auto findVideoGroup = [&filter]() -> std::pair<int, int> {
      for (int cat = 0; cat < filter.rowCount(); ++cat) {
        const QVariantList formats =
            filter.data(filter.index(cat), FormatFilterModel::FormatsRole).toList();
        for (const QVariant &item : formats) {
          const QVariantMap map = item.toMap();
          if (map.value(u"label"_s).toString() == u"Video"_s)
            return {cat, map.value(u"index"_s).toInt()};
        }
      }
      return {-1, -1};
    };

    // Hidden by default.
    QCOMPARE(findVideoGroup().first, -1);

    // Shown inside "Other" when enabled.
    filter.setVideoFormatsVisible(true);
    const auto [videoCat, videoFormatIdx] = findVideoGroup();
    QVERIFY(videoCat >= 0);
    QVERIFY(videoFormatIdx >= 0);
    QCOMPARE(filter.data(filter.index(videoCat), FormatFilterModel::LabelRole).toString(),
             u"Other"_s);

    // Select Video, then hide videos: checked video extensions clear synchronously.
    filter.setFormatChecked(videoFormatIdx, true);
    QVERIFY(!filter.allFormats());
    QCOMPARE(filter.displayText(), u"Video"_s);
    QVERIFY(filter.checkedExtensions().contains(u"mp4"_s));

    filter.setVideoFormatsVisible(false);
    QCOMPARE(findVideoGroup().first, -1);
    QVERIFY(filter.allFormats());
    QVERIFY(filter.checkedExtensions().isEmpty());
  }

  void videoSelectionStateAndImageCountExcludeVideos() {
    GridFixture fixture(6);
    fixture.model.setDirCount(1);
    fixture.model.setVideoItems({2, 4});
    QCOMPARE(fixture.model.data(fixture.model.index(2), ThumbnailListModel::VideoRole).toBool(),
             true);
    QCOMPARE(fixture.model.data(fixture.model.index(1), ThumbnailListModel::VideoRole).toBool(),
             false);

    // Single video selected.
    fixture.model.select(2);
    QCOMPARE(fixture.grid.selectedImageCount(), 0);
    QVERIFY(fixture.grid.singleVideoSelected());
    QVERIFY(fixture.grid.onlyVideosSelected());

    // Two videos selected.
    fixture.model.select(QList<int>{2, 4});
    QCOMPARE(fixture.grid.selectedImageCount(), 0);
    QVERIFY(!fixture.grid.singleVideoSelected());
    QVERIFY(fixture.grid.onlyVideosSelected());

    // Mixed selection: folder + image + videos.
    fixture.model.select(QList<int>{0, 1, 2, 3, 4});
    QCOMPARE(fixture.grid.selectedImageCount(), 2);
    QVERIFY(!fixture.grid.singleVideoSelected());
    QVERIFY(!fixture.grid.onlyVideosSelected());
  }

  void masonryUses16By9PlaceholderForVideosWithoutSize() {
    MasonryLayoutInput input;
    input.viewWidth = 1000;
    input.targetRowHeight = 144;
    input.itemCount = 2;
    input.dirCount = 0;
    input.sourceSizes = {QSize(), QSize()};
    input.videoItems = {false, true};

    const auto layout = MasonryLayout::create(input);
    const QRectF imageRect = layout->itemRect(0);
    const QRectF videoRect = layout->itemRect(1);
    const double imageAspect = imageRect.width() / imageRect.height();
    const double videoAspect = videoRect.width() / videoRect.height();
    QVERIFY(std::abs(imageAspect - TileAspect::kUnknown) < 0.05);
    QVERIFY(std::abs(videoAspect - TileAspect::kVideoUnknown) < 0.05);
  }

  void masonryUpdatesVerticalVideoAspectWithoutPreCropping() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    grid.setViewWidth(1000);
    grid.setMasonryEnabled(true);
    model.populate(2);
    model.setVideoItems({0});
    model.setViewport(0.0, kViewHeight);
    grid.tiles()->setViewport(0.0, kViewHeight);
    model.setActive(true);

    // Before the thumbnail arrives, the video tile uses a 16:9 placeholder.
    const auto makeLayout = [&] {
      return MasonryLayout::create({
          .viewWidth = 1000,
          .targetRowHeight = MasonryLayout::targetRowHeightFor(kIconSize),
          .itemCount = 2,
          .dirCount = 0,
          .sourceSizes = model.sourceSizes(),
          .videoItems = model.videoFlags(),
      });
    };
    const auto beforeRect = makeLayout()->itemRect(0);
    QVERIFY(std::abs((beforeRect.width() / beforeRect.height()) - TileAspect::kVideoUnknown) < 0.05);

    // A vertical 9:16 video thumbnail arrives uncropped (with cropped = false,
    // matching FolderGridController::configureModel(), and pixel size = 180x320).
    QImage verticalFrame(180, 320, QImage::Format_RGB32);
    verticalFrame.fill(Qt::black);
    ThumbnailEntry entry;
    entry.handle.image = verticalFrame;
    entry.handle.sourceSize = verticalFrame.size();
    entry.cropped = false;
    entry.targetSize =
        MasonryLayout::thumbnailBoxFor(MasonryLayout::targetRowHeightFor(kIconSize), 1.0);
    model.setThumbnail(0, entry);

    QCOMPARE(model.sourceSizes().at(0), QSize(180, 320));
    const auto afterRect = makeLayout()->itemRect(0);
    const double afterAspect = afterRect.width() / afterRect.height();
    QVERIFY(std::abs(afterAspect - (9.0 / 16.0)) < 0.05);
  }

  void masonryDoesNotChurnLayoutForStableVideoSourceSize() {
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.masonry = true;
    settings.panel.autoThumbnailResolution = true;

    ThumbnailListModel model;
    FolderGridController grid(model, settings);
    grid.setViewWidth(1000);
    model.populate(1);
    model.setVideoItems({0});
    model.setViewport(0.0, kViewHeight);
    grid.tiles()->setViewport(0.0, kViewHeight);
    model.setActive(true);

    QSignalSpy sourceSizeSpy(&model, &ThumbnailListModel::sourceSizesChanged);

    const auto makeEntry = [](QSize targetSize, QSize imageSize, QSize sourceSize) {
      QImage img(imageSize, QImage::Format_RGB32);
      img.fill(Qt::darkGray);
      ThumbnailEntry entry;
      entry.handle.image = img;
      entry.handle.sourceSize = sourceSize;
      entry.cropped = false;
      entry.targetSize = targetSize;
      return entry;
    };

    const QSize firstTarget = model.requestConfig().targetSizeFor(0, 0);
    QVERIFY(firstTarget.isValid() && !firstTarget.isEmpty());
    model.setThumbnail(0, makeEntry(firstTarget, firstTarget, QSize(512, 288)));
    QCOMPARE(sourceSizeSpy.count(), 1);
    QCOMPARE(model.sourceSizes().at(0), QSize(512, 288));

    // Change the icon size so the requested targetSize differs, then deliver
    // a new scaled image with the same unscaled sourceSize: it must be accepted
    // without emitting sourceSizesChanged() or re-triggering layout churn.
    grid.setIconSize(300);
    const QSize secondTarget = model.requestConfig().targetSizeFor(0, 0);
    QVERIFY(secondTarget.isValid() && !secondTarget.isEmpty());
    QVERIFY(secondTarget != firstTarget);
    model.setThumbnail(0, makeEntry(secondTarget, secondTarget, QSize(512, 288)));
    QCOMPARE(sourceSizeSpy.count(), 1);
    QCOMPARE(model.sourceSizes().at(0), QSize(512, 288));
    QCOMPARE(model.data(model.index(0, 0), ThumbnailListModel::ThumbnailRole)
                 .value<ThumbnailHandle>()
                 .pixelSize(),
             secondTarget);
  }

  void documentInfoAndSizeProviderSkipVideoFiles() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const QString &ext : {u"mp4"_s, u"ts"_s, u"m2ts"_s, u"flv"_s}) {
      const QString filePath = dir.filePath(u"clip."_s + ext);
      QFile f(filePath);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("not an image");
      f.close();
      QVERIFY(FormatRegistry::isVideoFile(filePath));
      DocumentInfo info(filePath);
      QCOMPARE(info.type(), DocumentType::NONE);
      const ImageSizeResult sizeResult = ImageSizeProvider::readSize(filePath);
      QVERIFY(!sizeResult.size.isValid());
    }
  }

  void winVideoThumbnailBucketQuantization() {
    QCOMPARE(WinVideoThumbnail::bucketForLongSide(100), 256);
    QCOMPARE(WinVideoThumbnail::bucketForLongSide(256), 256);
    QCOMPARE(WinVideoThumbnail::bucketForLongSide(257), 512);
    QCOMPARE(WinVideoThumbnail::bucketForLongSide(512), 512);
    QCOMPARE(WinVideoThumbnail::bucketForLongSide(513), 1024);
    QCOMPARE(WinVideoThumbnail::bucketForLongSide(1800), 1024);
  }

  void directoryManagerVideoFilteringAndImageProjection() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto touchFile = [&dir](const QString &name) {
      QFile f(dir.filePath(name));
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("data");
      f.close();
    };
    touchFile(u"a.jpg"_s);
    touchFile(u"b.mp4"_s);
    touchFile(u"c.png"_s);
    touchFile(u"d.mkv"_s);

    DirectoryManager dm;
    dm.setSortingMode(SORT_NAME);
    dm.setShowVideoFiles(false);
    QSignalSpy loadedSpy(&dm, &DirectoryManager::loaded);
    QVERIFY(dm.setDirectory(dir.path()));
    QTRY_COMPARE_WITH_TIMEOUT(loadedSpy.count(), 1, kWaitMs);
    QCOMPARE(dm.fileCount(), 2UL);
    QCOMPARE(dm.imageCount(), 2UL);
    QVERIFY(dm.hasImages());
    QVERIFY(!dm.hasVideos());

    // Enable videos and rescan: all 4 files appear, image projection skips videos.
    dm.setShowVideoFiles(true);
    loadedSpy.clear();
    QVERIFY(dm.setDirectory(dir.path()));
    QTRY_COMPARE_WITH_TIMEOUT(loadedSpy.count(), 1, kWaitMs);
    QCOMPARE(dm.fileCount(), 4UL);
    QCOMPARE(dm.imageCount(), 2UL);
    QVERIFY(dm.hasImages());
    QVERIFY(dm.hasVideos());
    QVERIFY(!dm.isVideoAt(0));
    QVERIFY(dm.isVideoAt(1));
    QVERIFY(!dm.isVideoAt(2));
    QVERIFY(dm.isVideoAt(3));
    QCOMPARE(dm.imageIndexOfFile(dm.filePathAt(0)), 0);
    QCOMPARE(dm.imageIndexOfFile(dm.filePathAt(1)), -1);
    QCOMPARE(dm.imageIndexOfFile(dm.filePathAt(2)), 1);
    QCOMPARE(dm.fileIndexForImageIndex(0), 0);
    QCOMPARE(dm.fileIndexForImageIndex(1), 2);
    QCOMPARE(dm.imageCountBefore(2), 1);
    QCOMPARE(dm.imageCountBefore(3), 2);
    QCOMPARE(dm.nextImageOf(dm.filePathAt(0)), dm.filePathAt(2));
    QCOMPARE(dm.prevImageOf(dm.filePathAt(2)), dm.filePathAt(0));

    // Set Video-only filter, then turn showVideoFiles off: video filter is cleared
    // before rescanning so the folder is not left empty.
    dm.setFormatFilter({u"mp4"_s, u"mkv"_s});
    dm.setShowVideoFiles(false);
    QVERIFY(dm.formatFilter().isEmpty());
    loadedSpy.clear();
    QVERIFY(dm.setDirectory(dir.path()));
    QTRY_COMPARE_WITH_TIMEOUT(loadedSpy.count(), 1, kWaitMs);
    QCOMPARE(dm.fileCount(), 2UL);
    QCOMPARE(dm.imageCount(), 2UL);
  }

  void videoLauncherReportsMissingCustomPlayer() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString videoPath = dir.filePath(u"clip.mp4"_s);
    const QString missingPlayer = dir.filePath(u"missing-player.exe"_s);
    const VideoLauncher::LaunchResult result =
        VideoLauncher::open(videoPath, missingPlayer);
    QVERIFY(!result.success);
    QVERIFY(result.errorMessage.contains(QDir::toNativeSeparators(missingPlayer)));
  }

  void folderViewHasImagesPropertyTracksUpdates() {
    ThumbnailListModel model;
    FolderGridController grid(model, folderSettings());
    FolderViewController view(grid, folderSettings(), u"C:/home"_s);
    QSignalSpy spy(&view, &FolderViewController::hasImagesChanged);
    QVERIFY(view.hasImages());
    view.setHasImages(false);
    QVERIFY(!view.hasImages());
    QCOMPARE(spy.count(), 1);
    view.setHasImages(true);
    QVERIFY(view.hasImages());
    QCOMPARE(spy.count(), 2);
  }

  void smoothWheelDoesNotSnapByDefault() {
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.iconSize = 256;
    settings.viewer.smoothScroll = true;
    settings.viewer.mouseScrollingSpeed = 1.0;

    ThumbnailListModel model;
    FolderGridController grid(model, settings);
    grid.setViewWidth(1400);
    model.populate(40);
    const int rowHeight = grid.layout().cellHeight();
    const int top = FolderGridLayout::kTopMargin;
    constexpr qreal kViewport = 800.0;
    model.setViewport(0.0, kViewport);
    model.setActive(true);
    QVERIFY(!model.scrollConfig().snapWheelToRows);

    QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 1);
    const qreal expectedRaw = kWheelStep * ThumbnailListModel::kWheelScrollMultiplier;
    QCOMPARE(scrolls.last().at(0).toReal(), expectedRaw);
    QVERIFY(!qFuzzyCompare(expectedRaw, static_cast<qreal>(top + rowHeight)));
  }

  void smoothWheelSnapsUniformGridToRows() {
    auto expectedNearestRow = [](qreal rawTarget, int top, int rowHeight, int rowCount) {
      int bestRow = 0;
      qreal bestDist = std::abs(rawTarget - 0.0);
      for (int row = 1; row < rowCount; ++row) {
        const qreal dist = std::abs(rawTarget - (top + row * rowHeight));
        if (dist <= bestDist) {
          bestDist = dist;
          bestRow = row;
        }
      }
      return bestRow;
    };

    // Large thumbnails: 1 notch advances exactly 1 whole row, and scrolling back
    // returns to 0.0 (preserving the top margin).
    {
      UiSettingsSnapshot settings = folderSettings();
      settings.folderView.iconSize = 384;
      settings.folderView.snapWheelToRows = true;
      settings.viewer.smoothScroll = true;
      settings.viewer.mouseScrollingSpeed = 1.0;

      ThumbnailListModel model;
      FolderGridController grid(model, settings);
      grid.setViewWidth(1400);
      model.populate(40);
      const int rowHeight = grid.layout().cellHeight();
      const int top = FolderGridLayout::kTopMargin;
      constexpr qreal kViewport = 800.0;
      QVERIFY(rowHeight <= ThumbnailListModel::kMaxSnapRowViewportRatio * kViewport);
      model.setViewport(0.0, kViewport);
      model.setActive(true);

      QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);
      grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
      QCOMPARE(scrolls.count(), 1);
      const qreal expectedDown = top + rowHeight;
      QCOMPARE(scrolls.last().at(0).toReal(), expectedDown);

      model.setViewport(expectedDown, kViewport);
      model.scrollAnimationFinished();
      grid.wheel({0, kWheelStep}, {}, Qt::NoModifier);
      QCOMPARE(scrolls.count(), 2);
      QCOMPARE(scrolls.last().at(0).toReal(), 0.0);
    }

    // Small thumbnails: 1 notch advances multiple whole rows (matching the raw step).
    {
      UiSettingsSnapshot settings = folderSettings();
      settings.folderView.iconSize = kIconSize;
      settings.folderView.snapWheelToRows = true;
      settings.viewer.smoothScroll = true;
      settings.viewer.mouseScrollingSpeed = 1.0;

      ThumbnailListModel model;
      FolderGridController grid(model, settings);
      grid.setViewWidth(kFourColumnWidth);
      model.populate(80);
      const int rowHeight = grid.layout().cellHeight();
      const int top = FolderGridLayout::kTopMargin;
      const int columns = grid.layout().columns;
      const int rowCount = (80 + columns - 1) / columns;
      constexpr qreal kViewport = 600.0;
      model.setViewport(0.0, kViewport);
      model.setActive(true);

      const qreal rawTarget = kWheelStep * ThumbnailListModel::kWheelScrollMultiplier;
      const int expectedRow = expectedNearestRow(rawTarget, top, rowHeight, rowCount);
      QVERIFY(expectedRow >= 2);

      QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);
      grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
      QCOMPARE(scrolls.count(), 1);
      QCOMPARE(scrolls.last().at(0).toReal(), static_cast<qreal>(top + expectedRow * rowHeight));
    }
  }

  void smoothWheelSnapsMidRowWithoutStickyMicroStep() {
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.iconSize = 256;
    settings.folderView.snapWheelToRows = true;
    settings.viewer.smoothScroll = true;
    // Small wheel speed so nearest-row rounding alone would stop at the close edge.
    settings.viewer.mouseScrollingSpeed = 0.25;

    ThumbnailListModel model;
    FolderGridController grid(model, settings);
    grid.setViewWidth(1400);
    model.populate(40);
    const int rowHeight = grid.layout().cellHeight();
    const int top = FolderGridLayout::kTopMargin;
    constexpr qreal kViewport = 800.0;
    model.setActive(true);

    QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);

    // 20% before row 2 (< 30% threshold): scrolling down must skip row 2 to row 3.
    const qreal beforeRow2 = top + 2 * rowHeight - 0.20 * rowHeight;
    model.setViewport(beforeRow2, kViewport);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 1);
    QCOMPARE(scrolls.last().at(0).toReal(), static_cast<qreal>(top + 3 * rowHeight));

    // Finish animation, place 20% past row 2: scrolling up must skip row 2 to row 1.
    model.scrollAnimationFinished();
    const qreal afterRow2 = top + 2 * rowHeight + 0.20 * rowHeight;
    model.setViewport(afterRow2, kViewport);
    grid.wheel({0, kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 2);
    QCOMPARE(scrolls.last().at(0).toReal(), static_cast<qreal>(top + rowHeight));
  }

  void smoothWheelChainsFastClicksAndRedirectsFromVisualOffset() {
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.iconSize = 256;
    settings.folderView.snapWheelToRows = true;
    settings.viewer.smoothScroll = true;
    settings.viewer.mouseScrollingSpeed = 1.0;

    ThumbnailListModel model;
    FolderGridController grid(model, settings);
    grid.setViewWidth(1400);
    model.populate(80);
    const int rowHeight = grid.layout().cellHeight();
    const int top = FolderGridLayout::kTopMargin;
    constexpr qreal kViewport = 800.0;
    model.setViewport(0.0, kViewport);
    model.setActive(true);

    auto isAlignedRow = [top, rowHeight](qreal offset) {
      if (qFuzzyIsNull(offset))
        return true;
      const qreal relative = (offset - top) / rowHeight;
      return std::abs(relative - std::round(relative)) < 1e-4;
    };

    QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);

    // First click down from 0.0.
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 1);
    const qreal target1 = scrolls.last().at(0).toReal();
    QVERIFY(target1 > 0.0);
    QVERIFY(isAlignedRow(target1));

    // Second click down before viewport moves: chains from target1 (not 0.0).
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 2);
    const qreal target2 = scrolls.last().at(0).toReal();
    QVERIFY(target2 > target1);
    QVERIFY(isAlignedRow(target2));

    // Reverse click while mOffset is still 0.0 must not be swallowed by atStart().
    grid.wheel({0, kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 3);
    QCOMPARE(scrolls.last().at(0).toReal(), 0.0);

    // Reverse click mid-flight must redirect from mOffset (current visual position),
    // not from the old animation target.
    model.scrollAnimationFinished();
    scrolls.clear();
    model.setViewport(0.0, kViewport);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    const qreal farTarget = scrolls.last().at(0).toReal();
    QVERIFY(farTarget >= top + 3 * rowHeight);

    const qreal midVisualOffset = top + 1.5 * rowHeight;
    model.setViewport(midVisualOffset, kViewport);
    grid.wheel({0, kWheelStep}, {}, Qt::NoModifier);
    const qreal redirected = scrolls.last().at(0).toReal();
    QVERIFY(redirected < midVisualOffset);
    QVERIFY(isAlignedRow(redirected));
  }

  void smoothWheelRespectsBoundsAndLowSpeedNearBottom() {
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.iconSize = 256;
    settings.folderView.snapWheelToRows = true;
    settings.viewer.smoothScroll = true;
    settings.viewer.mouseScrollingSpeed = 0.25;

    ThumbnailListModel model;
    FolderGridController grid(model, settings);
    grid.setViewWidth(1400);
    model.populate(20);
    const int rowHeight = grid.layout().cellHeight();
    const int top = FolderGridLayout::kTopMargin;
    const int columns = grid.layout().columns;
    const int rowCount = (20 + columns - 1) / columns;
    constexpr qreal kViewport = 500.0;
    const qreal maxOffset = top + rowCount * rowHeight - kViewport;
    QVERIFY(maxOffset > rowHeight);
    model.setActive(true);

    QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);

    // At top, scrolling up emits nothing.
    model.setViewport(0.0, kViewport);
    grid.wheel({0, kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 0);

    // Near bottom with low wheelSpeed and remaining distance < 30% of row height:
    // must advance all the way to maxOffset instead of getting stuck.
    const qreal nearBottom = maxOffset - 0.15 * rowHeight;
    model.setViewport(nearBottom, kViewport);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 1);
    QCOMPARE(scrolls.last().at(0).toReal(), maxOffset);

    // At bottom, scrolling down emits nothing.
    model.scrollAnimationFinished();
    model.setViewport(maxOffset, kViewport);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 1);

    // Huge speed clamps strictly to maxOffset without leaving empty space below.
    settings.viewer.mouseScrollingSpeed = 50.0;
    grid.applySettings(settings);
    model.setViewport(top + rowHeight, kViewport);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 2);
    QCOMPARE(scrolls.last().at(0).toReal(), maxOffset);
  }

  void smoothWheelFallsBackToPixelsForTallRows() {
    UiSettingsSnapshot settings = folderSettings();
    settings.folderView.iconSize = 512;
    settings.folderView.snapWheelToRows = true;
    settings.viewer.smoothScroll = true;
    settings.viewer.mouseScrollingSpeed = 1.0;

    ThumbnailListModel model;
    FolderGridController grid(model, settings);
    grid.setViewWidth(1400);
    model.populate(20);
    const int rowHeight = grid.layout().cellHeight();
    const qreal tightViewport = rowHeight * 1.1; // rowHeight is ~91% > 85% threshold.
    QVERIFY(rowHeight > ThumbnailListModel::kMaxSnapRowViewportRatio * tightViewport);
    model.setViewport(0.0, tightViewport);
    model.setActive(true);

    QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);
    grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
    QCOMPARE(scrolls.count(), 1);
    const qreal expectedRaw = kWheelStep * ThumbnailListModel::kWheelScrollMultiplier;
    QCOMPARE(scrolls.last().at(0).toReal(), expectedRaw);
    QVERIFY(!qFuzzyCompare(expectedRaw, static_cast<qreal>(FolderGridLayout::kTopMargin + rowHeight)));
  }

  void smoothWheelSnapsMasonryWithPreservedTopInset() {
    // Images only: rowStart(0) = kTopMargin (16 px), inter-row gap = kSpacing (4 px),
    // so snapWheelTarget() clamps topInset to min(kTopMargin, kSpacing) = 4 px and every
    // row >= 1 aligns to rowStart(row) - 4 px (no 12 px tail from the previous row).
    {
      UiSettingsSnapshot settings = folderSettings();
      settings.folderView.iconSize = 256;
      settings.folderView.snapWheelToRows = true;
      settings.viewer.smoothScroll = true;
      settings.viewer.mouseScrollingSpeed = 1.0;

      ThumbnailListModel model;
      FolderGridController grid(model, settings);
      grid.setViewWidth(kFourColumnWidth);
      QList<QSize> sizes;
      sizes.reserve(30);
      for (int i = 0; i < 30; ++i)
        sizes.append(i % 3 == 0 ? QSize(800, 1200) : QSize(1600, 900));
      model.populate(30, 0, sizes);
      grid.setMasonryEnabled(true);
      constexpr qreal kViewport = 500.0;
      model.setViewport(0.0, kViewport);
      model.setActive(true);

      const auto rows = model.scrollConfig().rows;
      QVERIFY(rows != nullptr);
      QVERIFY(rows->rowCount() >= 5);
      QCOMPARE(rows->rowStart(0), static_cast<qreal>(MasonryLayout::kTopMargin));
      const qreal expectedInset = qMin(MasonryLayout::kTopMargin, MasonryLayout::kSpacing);
      QCOMPARE(expectedInset, static_cast<qreal>(MasonryLayout::kSpacing));
      auto isMasonryAligned = [&](qreal offset) {
        if (qFuzzyIsNull(offset))
          return true;
        for (int r = 1; r < rows->rowCount(); ++r) {
          if (qAbs(offset - (rows->rowStart(r) - expectedInset)) < 0.01) {
            const qreal prevEnd = rows->rowStart(r - 1) + rows->rowExtent(r - 1);
            return offset >= prevEnd - 0.01;
          }
        }
        return false;
      };

      QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);
      grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
      QCOMPARE(scrolls.count(), 1);
      const qreal target1 = scrolls.last().at(0).toReal();
      QVERIFY(target1 > 0.0);
      QVERIFY(isMasonryAligned(target1));

      // Scrolling down again from the gap-inset offset must treat it as target1's row
      // and advance to a strictly later aligned row.
      model.scrollAnimationFinished();
      model.setViewport(target1, kViewport);
      grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
      QCOMPARE(scrolls.count(), 2);
      const qreal target2 = scrolls.last().at(0).toReal();
      QVERIFY(target2 > target1);
      QVERIFY(isMasonryAligned(target2));

      // Scrolling up from row 1 lands back at 0.0.
      model.scrollAnimationFinished();
      const qreal row1Aligned = rows->rowStart(1) - expectedInset;
      model.setViewport(row1Aligned, kViewport);
      grid.wheel({0, kWheelStep}, {}, Qt::NoModifier);
      QCOMPARE(scrolls.last().at(0).toReal(), 0.0);
    }

    // Folders + images: first row starts at kTopMargin (14 px), section gap before
    // images is kFolderSectionGap (8 px) so topInset = min(14, 8) = 8 px, while
    // subsequent image rows have rowGap = kSpacing (4 px) so topInset = 4 px.
    {
      UiSettingsSnapshot settings = folderSettings();
      settings.folderView.iconSize = 200;
      settings.folderView.snapWheelToRows = true;
      settings.viewer.smoothScroll = true;
      settings.viewer.mouseScrollingSpeed = 1.0;

      ThumbnailListModel model;
      FolderGridController grid(model, settings);
      grid.setViewWidth(kFourColumnWidth);
      QList<QSize> sizes;
      sizes.reserve(24);
      for (int i = 0; i < 24; ++i)
        sizes.append(i < 2 ? QSize() : QSize(1600, 900));
      model.populate(24, 2, sizes);
      grid.setMasonryEnabled(true);
      constexpr qreal kViewport = 450.0;
      model.setViewport(0.0, kViewport);
      model.setActive(true);

      const auto rows = model.scrollConfig().rows;
      QVERIFY(rows != nullptr);
      QVERIFY(rows->rowCount() >= 4);
      const qreal firstRowStart = rows->rowStart(0);
      QSignalSpy scrolls(&model, &ThumbnailListModel::scrollRequested);
      grid.wheel({0, -kWheelStep}, {}, Qt::NoModifier);
      QCOMPARE(scrolls.count(), 1);
      const qreal target = scrolls.last().at(0).toReal();
      bool matched = false;
      for (int r = 1; r < rows->rowCount(); ++r) {
        const qreal gap = qMax(0.0, rows->rowStart(r) - (rows->rowStart(r - 1) + rows->rowExtent(r - 1)));
        const qreal aligned = rows->rowStart(r) - qMin(firstRowStart, gap);
        if (qAbs(target - aligned) < 0.01) {
          matched = true;
          break;
        }
      }
      QVERIFY(matched);
    }
  }
};

int runFolderViewTests(int argc, char **argv) {
  FolderViewTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_folderview.moc"
