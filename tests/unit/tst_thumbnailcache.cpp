#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageWriter>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

#include "components/cache/decodedthumbnailcache.h"
#include "components/cache/thumbnailcache.h"
#include "components/cache/thumbnailcachewriter.h"
#include "testsuites.h"

namespace {
using namespace Qt::StringLiterals;

QByteArray encodePng(int width, int height, QColor color) {
  QImage image(width, height, QImage::Format_RGB32);
  image.fill(color);
  QByteArray bytes;
  QBuffer buffer(&bytes);
  buffer.open(QIODevice::WriteOnly);
  image.save(&buffer, "PNG");
  return bytes;
}

ThumbnailCache::WriteEntry makeEntry(const QString &id,
                                     const ThumbnailSourceStamp &stamp,
                                     int width, int height,
                                     bool toneMapDependent = false,
                                     bool toneMapEnabled = false) {
  return {
      .id = id,
      .sourceStamp = stamp,
      .originalWidth = 4000,
      .originalHeight = 1000,
      .cachedWidth = width,
      .cachedHeight = height,
      .label = u"4000x1000"_s,
      .encodedData = encodePng(width, height, Qt::blue),
      .requiresLinearColorSpace = false,
      .toneMapDependent = toneMapDependent,
      .toneMapEnabled = toneMapEnabled,
      .toneMapOperator = 0,
      .toneMapWhiteLevel = 0,
  };
}
} // namespace

class ThumbnailCacheTests : public QObject {
  Q_OBJECT

private slots:
  void decodedCacheNeverDowngradesMatchingSource() {
    DecodedThumbnailCache cache(32 * 1024 * 1024);
    const ThumbnailSourceStamp stamp{u"c:/img/pano.jpg"_s, 100, 4096};
    const QString id = u"pano-id"_s;

    QImage smallImg(256, 64, QImage::Format_RGB32);
    QImage largeImg(1024, 256, QImage::Format_RGB32);
    QImage mediumImg(576, 144, QImage::Format_RGB32);

    cache.insert(id, stamp, smallImg, false, 1000, false, false, 0, 0);
    cache.insert(id, stamp, largeImg, false, 1001, false, false, 0, 0);
    auto lookup = cache.lookup(id, stamp, 1002, 3600);
    QVERIFY(lookup.image);
    QCOMPARE(lookup.image->size(), QSize(1024, 256));

    // Concurrent smaller entry for same stamp and tone-map must not downgrade it.
    cache.insert(id, stamp, mediumImg, false, 1003, false, false, 0, 0);
    lookup = cache.lookup(id, stamp, 1004, 3600);
    QVERIFY(lookup.image);
    QCOMPARE(lookup.image->size(), QSize(1024, 256));

    // Changed tone-map settings or newer source stamp may replace with smaller image.
    cache.insert(id, stamp, mediumImg, false, 1005, true, true, 1, 200);
    lookup = cache.lookup(id, stamp, 1006, 3600);
    QVERIFY(lookup.image);
    QCOMPARE(lookup.image->size(), QSize(576, 144));

    const ThumbnailSourceStamp newerStamp{u"c:/img/pano.jpg"_s, 101, 4096};
    cache.insert(id, newerStamp, smallImg, false, 1007, true, true, 1, 200);
    lookup = cache.lookup(id, newerStamp, 1008, 3600);
    QVERIFY(lookup.image);
    QCOMPARE(lookup.image->size(), QSize(256, 64));
  }

  void sqliteUpsertIsMonotonicAndCaseInsensitive() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(u"thumbnails.db"_s);
    const QString id = u"pano-sql-id"_s;
    const ThumbnailSourceStamp lowerStamp{u"c:/img/pano.jpg"_s, 100, 4096};
    const ThumbnailSourceStamp upperStamp{u"C:/IMG/Pano.jpg"_s, 100, 4096};

    {
      ThumbnailCache writerCache(dbPath);
      QVERIFY(writerCache.saveThumbnails(
          {makeEntry(id, lowerStamp, 1024, 256)}));
      // Smaller write with different path case must succeed without downgrading.
      QVERIFY(writerCache.saveThumbnails(
          {makeEntry(id, upperStamp, 576, 144)}));
    }
    {
      ThumbnailCache readerCache(dbPath);
      const auto result = readerCache.readThumbnail(id, lowerStamp);
      QVERIFY(result.image);
      QCOMPARE(result.image->size(), QSize(1024, 256));
    }

    // Newer source stamp replaces even with a smaller thumbnail.
    const ThumbnailSourceStamp newerStamp{u"c:/img/pano.jpg"_s, 101, 4096};
    {
      ThumbnailCache writerCache(dbPath);
      QVERIFY(writerCache.saveThumbnails(
          {makeEntry(id, newerStamp, 256, 64)}));
    }
    {
      ThumbnailCache readerCache(dbPath);
      const auto result = readerCache.readThumbnail(id, newerStamp);
      QVERIFY(result.image);
      QCOMPARE(result.image->size(), QSize(256, 64));
    }

    // Changed tone-map settings replace even with a smaller thumbnail.
    {
      ThumbnailCache writerCache(dbPath);
      QVERIFY(writerCache.saveThumbnails(
          {makeEntry(id, newerStamp, 128, 32, true, true)}));
    }
    {
      ThumbnailCache readerCache(dbPath);
      const auto result = readerCache.readThumbnail(id, newerStamp);
      QVERIFY(result.image);
      QCOMPARE(result.image->size(), QSize(128, 32));
    }
  }

  void sqliteMigratesLegacySchemaAndUpgradesZeroSizedRows() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(u"legacy.db"_s);
    const QString id = u"legacy-id"_s;
    const ThumbnailSourceStamp stamp{u"c:/img/legacy.jpg"_s, 50, 2048};
    const QString connName = u"legacy_schema_setup"_s;

    {
      QSqlDatabase db = QSqlDatabase::addDatabase(u"QSQLITE"_s, connName);
      db.setDatabaseName(dbPath);
      QVERIFY(db.open());
      QSqlQuery q(db);
      QVERIFY(q.exec(QStringLiteral(
          "CREATE TABLE thumbnails ("
          "id TEXT PRIMARY KEY, "
          "last_modified TEXT, "
          "original_width INTEGER, "
          "original_height INTEGER, "
          "label TEXT, "
          "data BLOB, "
          "source_path TEXT, "
          "source_mtime INTEGER, "
          "source_size INTEGER, "
          "requires_linear_color_space INTEGER NOT NULL DEFAULT 0, "
          "tone_map_dependent INTEGER, "
          "tone_map_enabled INTEGER NOT NULL DEFAULT 0, "
          "tone_map_operator INTEGER NOT NULL DEFAULT 0, "
          "tone_map_white_level INTEGER NOT NULL DEFAULT 0, "
          "last_accessed INTEGER NOT NULL DEFAULT 0);")));
      QVERIFY(q.prepare(QStringLiteral(
          "INSERT INTO thumbnails (id, last_modified, original_width, original_height, "
          "label, data, source_path, source_mtime, source_size, last_accessed) "
          "VALUES (:id, '50', 4000, 1000, '4000x1000', :data, :path, 50, 2048, 100);")));
      q.bindValue(u":id"_s, id);
      q.bindValue(u":data"_s, encodePng(256, 64, Qt::red));
      q.bindValue(u":path"_s, stamp.normalizedPath);
      QVERIFY(q.exec());
      db.close();
    }
    QSqlDatabase::removeDatabase(connName);

    {
      ThumbnailCache cache(dbPath);
      const auto legacyRead = cache.readThumbnail(id, stamp);
      QVERIFY(legacyRead.image);
      QCOMPARE(legacyRead.image->size(), QSize(256, 64));

      // Migrated row has cached_width=0, so larger write upgrades it in-place.
      QVERIFY(cache.saveThumbnails({makeEntry(id, stamp, 1024, 256)}));
    }
    {
      ThumbnailCache verifyCache(dbPath);
      const auto upgradedRead = verifyCache.readThumbnail(id, stamp);
      QVERIFY(upgradedRead.image);
      QCOMPARE(upgradedRead.image->size(), QSize(1024, 256));
    }
  }

  void writerStripsMetadataAndUsesBareJxlCodestream() {
#ifndef WYNPIX_TEST_JXL_PLUGIN
    QSKIP("kimg_jxl plugin is not built in this configuration");
#else
    const QFileInfo pluginInfo(QString::fromUtf8(WYNPIX_TEST_JXL_PLUGIN));
    QDir pluginRootDir = pluginInfo.dir();
    QVERIFY(pluginRootDir.cdUp());
    QCoreApplication::addLibraryPath(pluginRootDir.absolutePath());
    QVERIFY(QImageWriter::supportedImageFormats().contains("jxl"));

    constexpr int kThumbWidth = 256;
    constexpr int kThumbHeight = 171;
    constexpr int kOriginalWidth = 4000;
    constexpr int kOriginalHeight = 2667;
    constexpr int kDpiMeters = 3780;
    constexpr int kXmpPayloadBytes = 128 * 1024;
    constexpr int kMaxExpectedBlobBytes = 32 * 1024;
    const QString kLabel = u" [a]"_s;
    const QString id = u"jxl-strip-meta-id"_s;
    const ThumbnailSourceStamp stamp{u"c:/img/mockup.psd"_s, 200, 8192};

    QImage image(kThumbWidth, kThumbHeight, QImage::Format_RGB32);
    for (int y = 0; y < kThumbHeight; ++y) {
      QRgb *scanLine = reinterpret_cast<QRgb *>(image.scanLine(y));
      for (int x = 0; x < kThumbWidth; ++x) {
        const int r = (x * 255) / kThumbWidth;
        const int g = (y * 255) / kThumbHeight;
        const int b = ((x ^ y) * 3) & 0xFF;
        scanLine[x] = qRgb(r, g, b);
      }
    }
    image.setDotsPerMeterX(kDpiMeters);
    image.setDotsPerMeterY(kDpiMeters);
    image.setText(u"XML:com.adobe.xmp"_s,
                  QStringLiteral("<x:xmpmeta>") +
                      QString(kXmpPayloadBytes, QLatin1Char('A')) +
                      QStringLiteral("</x:xmpmeta>"));
    image.setText(u"Description"_s, u"Synthetic test description"_s);
    image.setText(u"originalWidth"_s, QString::number(kOriginalWidth));
    image.setText(u"originalHeight"_s, QString::number(kOriginalHeight));
    image.setText(u"label"_s, kLabel);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = dir.filePath(u"strip_meta.db"_s);

    {
      ThumbnailCache cache(dbPath);
      ThumbnailCacheWriter writer(cache);
      ThumbnailCacheCandidate candidate;
      candidate.image = image;
      candidate.id = id;
      candidate.sourceStamp = stamp;
      candidate.generation = writer.currentGeneration();
      QVERIFY(writer.enqueue(std::move(candidate)));
      writer.waitForDone();
    }

    QByteArray rawBlob;
    int storedOriginalWidth = 0;
    int storedOriginalHeight = 0;
    QString storedLabel;
    const QString connName = u"strip_meta_verify"_s;
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(u"QSQLITE"_s, connName);
      db.setDatabaseName(dbPath);
      QVERIFY(db.open());
      QSqlQuery q(db);
      QVERIFY(q.prepare(QStringLiteral(
          "SELECT data, original_width, original_height, label "
          "FROM thumbnails WHERE id = :id;")));
      q.bindValue(u":id"_s, id);
      QVERIFY(q.exec());
      QVERIFY(q.next());
      rawBlob = q.value(0).toByteArray();
      storedOriginalWidth = q.value(1).toInt();
      storedOriginalHeight = q.value(2).toInt();
      storedLabel = q.value(3).toString();
      db.close();
    }
    QSqlDatabase::removeDatabase(connName);

    qInfo() << "Stripped JXL thumbnail blob size:" << rawBlob.size() << "bytes";

    QVERIFY(!rawBlob.isEmpty());
    QVERIFY2(rawBlob.size() < kMaxExpectedBlobBytes,
             qPrintable(QStringLiteral("Blob too large: %1 bytes")
                            .arg(rawBlob.size())));
    QVERIFY2(rawBlob.size() >= 2 &&
                 static_cast<unsigned char>(rawBlob[0]) == 0xFF &&
                 static_cast<unsigned char>(rawBlob[1]) == 0x0A,
             "Expected bare JXL codestream starting with 0xFF 0x0A");
    QVERIFY2(!rawBlob.contains("Exif"), "Unexpected Exif signature in blob");
    QVERIFY2(!rawBlob.contains("xml "), "Unexpected xml box signature in blob");

    QCOMPARE(storedOriginalWidth, kOriginalWidth);
    QCOMPARE(storedOriginalHeight, kOriginalHeight);
    QCOMPARE(storedLabel, kLabel);

    QImage decoded;
    QVERIFY(decoded.loadFromData(rawBlob, "JXL"));
    QCOMPARE(decoded.size(), QSize(kThumbWidth, kThumbHeight));

    ThumbnailCache verifyCache(dbPath);
    const auto readResult = verifyCache.readThumbnail(id, stamp);
    QVERIFY(readResult.image);
    QCOMPARE(readResult.image->size(), QSize(kThumbWidth, kThumbHeight));
    QCOMPARE(readResult.image->text(u"originalWidth"_s),
             QString::number(kOriginalWidth));
    QCOMPARE(readResult.image->text(u"originalHeight"_s),
             QString::number(kOriginalHeight));
    QCOMPARE(readResult.image->text(u"label"_s), kLabel);
#endif
  }
};

int runThumbnailCacheTests(int argc, char **argv) {
  ThumbnailCacheTests tests;
  return QTest::qExec(&tests, argc, argv);
}

#include "tst_thumbnailcache.moc"
