#include <QBuffer>
#include <QColor>
#include <QFile>
#include <QImage>
#include <QImageIOHandler>
#include <QImageIOPlugin>
#include <QMap>
#include <QPair>
#include <QPluginLoader>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>

extern "C" {
#include "miniz.h"
}

#include "3rdparty/kimageformats/sevenzipreader_p.h"
#include "3rdparty/kimageformats/unrarreader_p.h"
#include "3rdparty/kimageformats/zipreader_p.h"
#include "components/pageoverview/pagethumbnailcache.h"
#include "components/pageoverview/pagethumbnailcontroller.h"
#include "components/pageoverview/pagethumbnailimageprovider.h"
#include "gui/quick/ui/overlays/pagegridbackend.h"
#include "gui/quick/ui/overlays/pagegridmodel.h"
#include "gui/quick/ui/overlays/pageoverviewcontroller.h"
#include "testsuites.h"

namespace {
using namespace Qt::StringLiterals;

struct ArchiveEntrySpec {
    QString path;
    QByteArray data;
};

QByteArray makeSolidPngBytes(QRgb color)
{
    QImage img(4, 4, QImage::Format_ARGB32);
    img.fill(color);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    img.save(&buffer, "PNG");
    return bytes;
}

quint32 crc32Of(const QByteArray &data)
{
    static const std::array<quint32, 256> kTable = [] {
        std::array<quint32, 256> t{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int bit = 0; bit < 8; ++bit)
                c = (c & 1U) ? (0xEDB88320U ^ (c >> 1U)) : (c >> 1U);
            t[i] = c;
        }
        return t;
    }();

    quint32 crc = 0xFFFFFFFFU;
    for (unsigned char byte : data)
        crc = kTable[(crc ^ byte) & 0xFFU] ^ (crc >> 8U);
    return crc ^ 0xFFFFFFFFU;
}

void appendLe16(QByteArray &out, quint16 value)
{
    char buf[2];
    qToLittleEndian(value, buf);
    out.append(buf, 2);
}

void appendLe32(QByteArray &out, quint32 value)
{
    char buf[4];
    qToLittleEndian(value, buf);
    out.append(buf, 4);
}

void appendLe64(QByteArray &out, quint64 value)
{
    char buf[8];
    qToLittleEndian(value, buf);
    out.append(buf, 8);
}

void append7zNumber(QByteArray &out, quint64 value)
{
    if (value < 0x80ULL) {
        out.append(static_cast<char>(value));
        return;
    }
    int extraBytes = 0;
    quint64 v = value;
    while (v >= (1ULL << (7 * (extraBytes + 1))) && extraBytes < 7)
        ++extraBytes;
    const quint8 firstMask = static_cast<quint8>(0xFFU << (8 - extraBytes));
    const quint8 topBits = static_cast<quint8>(value >> (8 * extraBytes));
    out.append(static_cast<char>(firstMask | topBits));
    for (int i = 0; i < extraBytes; ++i)
        out.append(static_cast<char>((value >> (8 * i)) & 0xFFU));
}

bool writeStoredZipArchive(const QString &path, const QList<ArchiveEntrySpec> &entries)
{
    mz_zip_archive zip{};
    const QByteArray pathUtf8 = path.toUtf8();
    if (!mz_zip_writer_init_file(&zip, pathUtf8.constData(), 0))
        return false;

    for (const ArchiveEntrySpec &entry : entries) {
        const QByteArray nameUtf8 = entry.path.toUtf8();
        if (!mz_zip_writer_add_mem(&zip, nameUtf8.constData(),
                                   entry.data.constData(),
                                   static_cast<size_t>(entry.data.size()),
                                   MZ_NO_COMPRESSION)) {
            mz_zip_writer_end(&zip);
            return false;
        }
    }

    const bool finalized = mz_zip_writer_finalize_archive(&zip) != 0;
    mz_zip_writer_end(&zip);
    return finalized;
}

bool writeStoredRar4Archive(const QString &path, const QList<ArchiveEntrySpec> &entries)
{
    QByteArray out;
    // RAR4 marker block.
    constexpr unsigned char kRar4Sig[] = {0x52, 0x61, 0x72, 0x21, 0x1A, 0x07, 0x00};
    out.append(reinterpret_cast<const char *>(kRar4Sig), sizeof(kRar4Sig));

    // Main archive header (13 bytes).
    QByteArray mainBody;
    mainBody.append(char(0x73)); // HEAD3_MAIN
    appendLe16(mainBody, 0x0000);
    appendLe16(mainBody, 13);
    appendLe16(mainBody, 0); // HighPosAV
    appendLe32(mainBody, 0); // PosAV
    appendLe16(out, static_cast<quint16>(crc32Of(mainBody) & 0xFFFFU));
    out.append(mainBody);

    for (const ArchiveEntrySpec &entry : entries) {
        const QByteArray nameBytes = entry.path.toUtf8();
        const quint16 headSize = static_cast<quint16>(32 + nameBytes.size());
        QByteArray fileBody;
        fileBody.append(char(0x74)); // HEAD3_FILE
        appendLe16(fileBody, 0x8000); // LONG_BLOCK | LHD_WINDOW64
        appendLe16(fileBody, headSize);
        appendLe32(fileBody, static_cast<quint32>(entry.data.size())); // PACK_SIZE
        appendLe32(fileBody, static_cast<quint32>(entry.data.size())); // UNP_SIZE
        fileBody.append(char(2)); // HOST_WIN32
        appendLe32(fileBody, crc32Of(entry.data)); // FILE_CRC
        appendLe32(fileBody, 0); // FTIME
        fileBody.append(char(29)); // UNP_VER
        fileBody.append(char(0x30)); // METHOD = Store
        appendLe16(fileBody, static_cast<quint16>(nameBytes.size())); // NAME_SIZE
        appendLe32(fileBody, 0x20); // ATTR
        fileBody.append(nameBytes);

        appendLe16(out, static_cast<quint16>(crc32Of(fileBody) & 0xFFFFU));
        out.append(fileBody);
        out.append(entry.data);
    }

    // End of archive header (7 bytes).
    QByteArray endBody;
    endBody.append(char(0x7B)); // HEAD3_ENDARC
    appendLe16(endBody, 0x4000); // SKIP_IF_UNKNOWN
    appendLe16(endBody, 7);
    appendLe16(out, static_cast<quint16>(crc32Of(endBody) & 0xFFFFU));
    out.append(endBody);

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(out) == out.size();
}

bool writeStoredSolid7zArchive(const QString &path, const QList<ArchiveEntrySpec> &entries)
{
    QByteArray packed;
    for (const ArchiveEntrySpec &entry : entries)
        packed.append(entry.data);

    QByteArray header;
    header.append(char(0x01)); // k7zIdHeader

    // MainStreamsInfo
    header.append(char(0x04)); // k7zIdMainStreamsInfo
    header.append(char(0x06)); // k7zIdPackInfo
    append7zNumber(header, 0); // packPos
    append7zNumber(header, 1); // numPackStreams
    header.append(char(0x09)); // k7zIdSize
    append7zNumber(header, static_cast<quint64>(packed.size()));
    header.append(char(0x00)); // k7zIdEnd

    header.append(char(0x07)); // k7zIdUnpackInfo
    header.append(char(0x0B)); // k7zIdFolder
    append7zNumber(header, 1); // numFolders
    header.append(char(0x00)); // external = 0
    append7zNumber(header, 1); // numCoders
    header.append(char(0x01)); // coder id size = 1, simple, no properties
    header.append(char(0x00)); // codec ID = Copy
    header.append(char(0x0C)); // k7zIdCodersUnpackSize
    append7zNumber(header, static_cast<quint64>(packed.size()));
    header.append(char(0x00)); // k7zIdEnd

    header.append(char(0x08)); // k7zIdSubStreamsInfo
    header.append(char(0x0D)); // k7zIdNumUnpackStream
    append7zNumber(header, static_cast<quint64>(entries.size()));
    if (entries.size() > 1) {
        header.append(char(0x09)); // k7zIdSize
        for (qsizetype i = 0; i + 1 < entries.size(); ++i)
            append7zNumber(header, static_cast<quint64>(entries.at(i).data.size()));
    }
    header.append(char(0x00)); // k7zIdEnd
    header.append(char(0x00)); // k7zIdEnd (MainStreamsInfo)

    // FilesInfo
    header.append(char(0x05)); // k7zIdFilesInfo
    append7zNumber(header, static_cast<quint64>(entries.size()));
    header.append(char(0x11)); // k7zIdName
    QByteArray namesData;
    namesData.append(char(0x00)); // external = 0
    for (const ArchiveEntrySpec &entry : entries) {
        const QString &name = entry.path;
        for (QChar ch : name)
            appendLe16(namesData, ch.unicode());
        appendLe16(namesData, 0);
    }
    append7zNumber(header, static_cast<quint64>(namesData.size()));
    header.append(namesData);
    header.append(char(0x00)); // k7zIdEnd (FilesInfo)
    header.append(char(0x00)); // k7zIdEnd (Header)

    QByteArray startHeader;
    constexpr unsigned char k7zSig[] = {'7', 'z', 0xBC, 0xAF, 0x27, 0x1C};
    startHeader.append(reinterpret_cast<const char *>(k7zSig), sizeof(k7zSig));
    startHeader.append(char(0x00)); // major version
    startHeader.append(char(0x04)); // minor version

    QByteArray headerMeta;
    appendLe64(headerMeta, static_cast<quint64>(packed.size()));
    appendLe64(headerMeta, static_cast<quint64>(header.size()));
    appendLe32(headerMeta, crc32Of(header));

    appendLe32(startHeader, crc32Of(headerMeta));
    startHeader.append(headerMeta);

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(startHeader) == startHeader.size()
        && file.write(packed) == packed.size()
        && file.write(header) == header.size();
}

QList<QRgb> readPluginPageColors(const QString &pluginPath, const QString &archivePath,
                                 const QByteArray &format)
{
    QPluginLoader loader(pluginPath);
    QObject *instance = loader.instance();
    auto *plugin = qobject_cast<QImageIOPlugin *>(instance);
    if (!plugin)
        return {};

    QFile file(archivePath);
    if (!file.open(QIODevice::ReadOnly))
        return {};

    std::unique_ptr<QImageIOHandler> handler(plugin->create(&file, format));
    if (!handler || !handler->canRead())
        return {};

    const int count = handler->imageCount();
    QList<QRgb> colors;
    colors.reserve(count);
    for (int i = 0; i < count; ++i) {
        if (!handler->jumpToImage(i))
            return {};
        QImage img;
        if (!handler->read(&img) || img.isNull())
            return {};
        colors.push_back(img.pixel(0, 0));
    }
    return colors;
}

QRgb decodeColorFromBytes(const QByteArray &bytes)
{
    QImage img;
    if (!img.loadFromData(bytes))
        return 0;
    return img.pixel(0, 0);
}

class FakePageGridBackend final : public PageGridBackend {
public:
    using PageGridBackend::PageGridBackend;

    void openDocument(quint64 generation, const PageDocumentSpec &spec) override
    {
        lastOpenedGeneration = generation;
        lastSpec = spec;
        ++openCount;
    }

    void requestVisibleRange(quint64 generation, int first, int last) override
    {
        lastRequestedRange = {first, last};
        lastRequestedGeneration = generation;
        ++rangeRequestCount;
    }

    void pauseOrCancel(quint64 generation) override
    {
        lastPausedGeneration = generation;
        ++pauseCount;
    }

    void clearDocument(quint64 generation) override
    {
        lastClearedGeneration = generation;
        ++clearCount;
    }

    [[nodiscard]] bool hasCachedThumbnail(quint64, int pageIndex) const override
    {
        return cachedPages.contains(pageIndex);
    }

    void emitBatch(quint64 generation, const QVector<PageThumbnailUpdate> &updates)
    {
        emit batchReady(generation, updates);
    }

    void emitCompleted(quint64 generation, bool markRemainingFailed)
    {
        emit generationCompleted(generation, markRemainingFailed);
    }

    QSet<int> cachedPages;
    quint64 lastOpenedGeneration = 0;
    quint64 lastRequestedGeneration = 0;
    quint64 lastPausedGeneration = 0;
    quint64 lastClearedGeneration = 0;
    PageDocumentSpec lastSpec;
    QPair<int, int> lastRequestedRange{-1, -1};
    int openCount = 0;
    int rangeRequestCount = 0;
    int pauseCount = 0;
    int clearCount = 0;
};

} // namespace

class PageOverviewTests : public QObject {
    Q_OBJECT

private slots:
    void thumbnailCacheEnforcesLruBudget()
    {
        QImage img1(10, 10, QImage::Format_ARGB32_Premultiplied);
        img1.fill(Qt::red);
        QImage img2(10, 10, QImage::Format_ARGB32_Premultiplied);
        img2.fill(Qt::green);
        QImage img3(10, 10, QImage::Format_ARGB32_Premultiplied);
        img3.fill(Qt::blue);

        const qint64 oneBytes = static_cast<qint64>(img1.sizeInBytes());
        PageThumbnailCache cache(oneBytes * 2);

        cache.insert(1, 0, img1);
        cache.insert(1, 1, img2);
        QCOMPARE(cache.count(), qsizetype(2));
        QCOMPARE(cache.currentBytes(), oneBytes * 2);

        // Refresh page 0 so page 1 becomes least recently used.
        QVERIFY(!cache.lookup(1, 0).isNull());
        cache.insert(1, 2, img3);

        QVERIFY(cache.contains(1, 0));
        QVERIFY(!cache.contains(1, 1));
        QVERIFY(cache.contains(1, 2));

        cache.clearGeneration(1);
        QCOMPARE(cache.count(), qsizetype(0));
        QCOMPARE(cache.currentBytes(), qint64(0));
    }

    void imageProviderServesCachedFramesAndEmptyOnMiss()
    {
        auto cache = std::make_shared<PageThumbnailCache>();
        QImage img(8, 12, QImage::Format_RGB32);
        img.fill(Qt::yellow);
        cache->insert(42, 3, img);

        PageThumbnailImageProvider provider(cache);
        QSize size;
        const QImage hit = provider.requestImage(u"42/3/1"_s, &size, QSize());
        QVERIFY(!hit.isNull());
        QCOMPARE(size, QSize(8, 12));

        const QImage missPage = provider.requestImage(u"42/99/1"_s, &size, QSize());
        QVERIFY(missPage.isNull());

        const QImage missGen = provider.requestImage(u"41/3/1"_s, &size, QSize());
        QVERIFY(missGen.isNull());

        const QImage invalid = provider.requestImage(u"bad"_s, &size, QSize());
        QVERIFY(invalid.isNull());
    }

    void modelAndControllerEnforceLifecycleAndEvictionReset()
    {
        FakePageGridBackend backend;
        PageOverviewController controller(&backend);

        QVERIFY(!controller.hasMultiplePages());
        controller.openOverview();
        QVERIFY(!controller.isOpen());

        ShellFileInfo info;
        info.filePath = u"C:/comics/book.cbz"_s;
        info.format = u"cbz"_s;
        info.fileSize = 12345;
        info.pageCount = 5;
        info.pageIndex = 2;

        controller.setDocumentDisplayed(true);
        controller.setFileInfo(info);
        QVERIFY(controller.hasMultiplePages());
        QCOMPARE(backend.openCount, 0);

        controller.openOverview();
        QVERIFY(controller.isOpen());
        QCOMPARE(backend.openCount, 1);
        QCOMPARE(controller.gridModel()->rowCount(), 5);
        QCOMPARE(controller.gridModel()->currentPageIndex(), 2);

        const quint64 gen1 = controller.gridModel()->generation();
        const QModelIndex idx0 = controller.gridModel()->index(0);
        QCOMPARE(controller.gridModel()->data(idx0, PageGridModel::StateRole).toInt(),
                 static_cast<int>(PageGridModel::PageState::Pending));
        QCOMPARE(controller.gridModel()->data(idx0, PageGridModel::ThumbnailUrlRole).toString(),
                 QString());

        // Stale generation update must be ignored.
        backend.emitBatch(gen1 - 1, {{0, 0.75, true}});
        QCOMPARE(controller.gridModel()->data(idx0, PageGridModel::StateRole).toInt(),
                 static_cast<int>(PageGridModel::PageState::Pending));

        // Current generation update sets Ready and non-empty URL.
        backend.cachedPages.insert(0);
        backend.emitBatch(gen1, {{0, 0.75, true}});
        QCOMPARE(controller.gridModel()->data(idx0, PageGridModel::StateRole).toInt(),
                 static_cast<int>(PageGridModel::PageState::Ready));
        QCOMPARE(controller.gridModel()->data(idx0, PageGridModel::ThumbnailUrlRole).toString(),
                 u"image://pagegrid/%1/0/1"_s.arg(gen1));

        // Page change inside the same document preserves generation & model.
        info.pageIndex = 4;
        controller.setFileInfo(info);
        QCOMPARE(controller.gridModel()->generation(), gen1);
        QCOMPARE(controller.currentPageIndex(), 4);

        // Activating a page closes overview and emits pageRequested.
        QSignalSpy pageSpy(&controller, &PageOverviewController::pageRequested);
        controller.activatePage(1);
        QVERIFY(!controller.isOpen());
        QCOMPARE(backend.pauseCount, 1);
        QCOMPARE(pageSpy.count(), 1);
        QCOMPARE(pageSpy.takeFirst().at(0).toInt(), 1);

        // If LRU evicted page 0 while closed, re-requesting visible range resets it to Pending.
        controller.openOverview();
        backend.cachedPages.remove(0);
        controller.gridModel()->requestVisibleRange(0, 2);
        QCOMPARE(controller.gridModel()->data(idx0, PageGridModel::StateRole).toInt(),
                 static_cast<int>(PageGridModel::PageState::Pending));
        QCOMPARE(backend.lastRequestedRange, qMakePair(0, 2));

        // Switching document closes overview and clears model/generation.
        info.filePath = u"C:/comics/other.pdf"_s;
        info.format = u"pdf"_s;
        info.pageCount = 1;
        info.pageIndex = 0;
        controller.setFileInfo(info);
        QVERIFY(!controller.isOpen());
        QVERIFY(!controller.hasMultiplePages());
        QCOMPARE(controller.gridModel()->rowCount(), 0);
        QVERIFY(backend.clearCount >= 1);
    }

    void zipCollectPagesMatchesKimgCbzOrder()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString cbzPath = tempDir.filePath(u"test.cbz"_s);

        const QRgb c1 = qRgba(200, 10, 10, 255);
        const QRgb c2 = qRgba(10, 200, 10, 255);
        const QRgb c3 = qRgba(10, 10, 200, 255);
        const QRgb c4 = qRgba(200, 200, 10, 255);

        // Natural sorted order must be:
        // 0: ch1/page1.png (c1)
        // 1: ch1/page2.png (c2)
        // 2: ch1/page10.png (c3)
        // 3: ch2/page1.png (c4)
        const QList<ArchiveEntrySpec> entries = {
            {u"ch2/page1.png"_s, makeSolidPngBytes(c4)},
            {u"__MACOSX/._junk.png"_s, makeSolidPngBytes(qRgba(1, 1, 1, 255))},
            {u"ch1/page10.png"_s, makeSolidPngBytes(c3)},
            {u".hidden/skip.png"_s, makeSolidPngBytes(qRgba(2, 2, 2, 255))},
            {u"notes.txt"_s, QByteArrayLiteral("hello")},
            {u"ch1/page2.png"_s, makeSolidPngBytes(c2)},
            {u"folder.jpg/readme"_s, QByteArrayLiteral("not an image")},
            {u"ch1/page1.png"_s, makeSolidPngBytes(c1)},
        };
        QVERIFY(writeStoredZipArchive(cbzPath, entries));

        const QList<QRgb> pluginColors =
            readPluginPageColors(QStringLiteral(WYNPIX_TEST_CBZ_PLUGIN), cbzPath, "cbz");
        QCOMPARE(pluginColors, (QList<QRgb>{c1, c2, c3, c4}));

        QFile file(cbzPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        WynpixZipInternal::DeviceReadContext ctx{&file, static_cast<quint64>(file.size()), false};
        WynpixZipInternal::ZipReader reader;
        QVERIFY(reader.initialize(ctx));
        QVector<WynpixZipInternal::ZipPageEntry> pages;
        QVERIFY(WynpixZipInternal::collectZipPages(reader, pages));
        QCOMPARE(pages.size(), pluginColors.size());

        for (int i = 0; i < pages.size(); ++i) {
            QByteArray data;
            QVERIFY(reader.extractEntry(pages[i].index, pages[i].uncompressedSize,
                                        data, pages[i].compressedSize));
            QCOMPARE(decodeColorFromBytes(data), pluginColors[i]);
        }
    }

    void rarIterateEntriesMatchesKimgRarSortedPageIndex()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString cbrPath = tempDir.filePath(u"test.cbr"_s);

        const QRgb c1 = qRgba(210, 20, 20, 255);
        const QRgb c2 = qRgba(20, 210, 20, 255);
        const QRgb c3 = qRgba(20, 20, 210, 255);
        const QRgb c4 = qRgba(210, 210, 20, 255);

        const QList<ArchiveEntrySpec> entries = {
            {u"vol2/p1.png"_s, makeSolidPngBytes(c4)},
            {u"__MACOSX/._junk.png"_s, makeSolidPngBytes(qRgba(1, 1, 1, 255))},
            {u"vol1/p10.png"_s, makeSolidPngBytes(c3)},
            {u".DS_Store"_s, QByteArrayLiteral("junk")},
            {u"vol1/p2.png"_s, makeSolidPngBytes(c2)},
            {u"vol1/p1.png"_s, makeSolidPngBytes(c1)},
        };
        QVERIFY(writeStoredRar4Archive(cbrPath, entries));

        const QList<QRgb> pluginColors =
            readPluginPageColors(QStringLiteral(WYNPIX_TEST_RAR_PLUGIN), cbrPath, "cbr");
        QCOMPARE(pluginColors, (QList<QRgb>{c1, c2, c3, c4}));

        QMap<int, QRgb> streamedColors;
        const bool ok = WynpixRarInternal::UnrarReader::iterateImageEntries(
            cbrPath,
            [&](int sortedPageIndex, const QByteArray &, QByteArray data, bool extractedOk) {
                QVERIFY(extractedOk);
                streamedColors.insert(sortedPageIndex, decodeColorFromBytes(data));
            },
            []() { return false; });
        QVERIFY(ok);
        QCOMPARE(streamedColors.size(), pluginColors.size());
        for (int i = 0; i < pluginColors.size(); ++i) {
            QVERIFY(streamedColors.contains(i));
            QCOMPARE(streamedColors.value(i), pluginColors[i]);
        }

        // Verify cancellation aborts immediately after first entry.
        int callbackCount = 0;
        std::atomic_bool cancelled{false};
        const bool completed = WynpixRarInternal::UnrarReader::iterateImageEntries(
            cbrPath,
            [&](int, const QByteArray &, QByteArray, bool) {
                ++callbackCount;
                cancelled.store(true);
            },
            [&]() { return cancelled.load(); });
        QVERIFY(!completed);
        QCOMPARE(callbackCount, 1);
    }

    void sevenZipIterateEntriesMatchesKimg7zSortedPageIndex()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString cb7Path = tempDir.filePath(u"test.cb7"_s);

        const QRgb c1 = qRgba(220, 30, 30, 255);
        const QRgb c2 = qRgba(30, 220, 30, 255);
        const QRgb c3 = qRgba(30, 30, 220, 255);
        const QRgb c4 = qRgba(220, 220, 30, 255);

        const QList<ArchiveEntrySpec> entries = {
            {u"part2/img1.png"_s, makeSolidPngBytes(c4)},
            {u"__MACOSX/._junk.png"_s, makeSolidPngBytes(qRgba(1, 1, 1, 255))},
            {u"part1/img10.png"_s, makeSolidPngBytes(c3)},
            {u".hidden/img0.png"_s, makeSolidPngBytes(qRgba(2, 2, 2, 255))},
            {u"part1/img2.png"_s, makeSolidPngBytes(c2)},
            {u"part1/img1.png"_s, makeSolidPngBytes(c1)},
        };
        QVERIFY(writeStoredSolid7zArchive(cb7Path, entries));

        const QList<QRgb> pluginColors =
            readPluginPageColors(QStringLiteral(WYNPIX_TEST_7Z_PLUGIN), cb7Path, "cb7");
        QCOMPARE(pluginColors, (QList<QRgb>{c1, c2, c3, c4}));

        QMap<int, QRgb> streamedColors;
        const bool ok = WynpixSevenZipInternal::SevenZipReader::iterateImageEntries(
            cb7Path,
            [&](int sortedPageIndex, const QByteArray &, QByteArray data, bool extractedOk) {
                QVERIFY(extractedOk);
                streamedColors.insert(sortedPageIndex, decodeColorFromBytes(data));
            },
            []() { return false; });
        QVERIFY(ok);
        QCOMPARE(streamedColors.size(), pluginColors.size());
        for (int i = 0; i < pluginColors.size(); ++i) {
            QVERIFY(streamedColors.contains(i));
            QCOMPARE(streamedColors.value(i), pluginColors[i]);
        }

        // Verify cancellation aborts immediately after first entry.
        int callbackCount = 0;
        std::atomic_bool cancelled{false};
        const bool completed = WynpixSevenZipInternal::SevenZipReader::iterateImageEntries(
            cb7Path,
            [&](int, const QByteArray &, QByteArray, bool) {
                ++callbackCount;
                cancelled.store(true);
            },
            [&]() { return cancelled.load(); });
        QVERIFY(!completed);
        QCOMPARE(callbackCount, 1);
    }

    void controllerDecodesZipRarAndSevenZip()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QList<ArchiveEntrySpec> entries = {
            {u"p2.png"_s, makeSolidPngBytes(qRgba(0, 255, 0, 255))},
            {u"p1.png"_s, makeSolidPngBytes(qRgba(255, 0, 0, 255))},
            {u"p3.png"_s, makeSolidPngBytes(qRgba(0, 0, 255, 255))},
        };

        const QString cbzPath = tempDir.filePath(u"sample.cbz"_s);
        const QString cbrPath = tempDir.filePath(u"sample.cbr"_s);
        const QString cb7Path = tempDir.filePath(u"sample.cb7"_s);
        QVERIFY(writeStoredZipArchive(cbzPath, entries));
        QVERIFY(writeStoredRar4Archive(cbrPath, entries));
        QVERIFY(writeStoredSolid7zArchive(cb7Path, entries));

        auto cache = std::make_shared<PageThumbnailCache>();
        PageThumbnailController controller(cache, 512);
        PageGridModel model(&controller);

        for (const auto &spec : {
                 PageDocumentSpec{cbzPath, u"cbz"_s, 3},
                 PageDocumentSpec{cbrPath, u"cbr"_s, 3},
                 PageDocumentSpec{cb7Path, u"cb7"_s, 3},
             }) {
            model.resetForDocument(spec);
            model.requestVisibleRange(0, 2);
            QTRY_VERIFY_WITH_TIMEOUT(
                model.data(model.index(0), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready)
                    && model.data(model.index(1), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready)
                    && model.data(model.index(2), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready),
                5000);
            const quint64 gen = model.generation();
            QVERIFY(cache->contains(gen, 0));
            QVERIFY(cache->contains(gen, 1));
            QVERIFY(cache->contains(gen, 2));
        }

        model.clear();
        QCOMPARE(model.rowCount(), 0);
    }

    void modelSkipsRedundantReadyUpdates()
    {
        FakePageGridBackend backend;
        PageOverviewController controller(&backend);
        controller.setDocumentDisplayed(true);

        ShellFileInfo info;
        info.filePath = u"C:/comics/idempotent.cbz"_s;
        info.format = u"cbz"_s;
        info.fileSize = 512;
        info.pageCount = 2;
        controller.setFileInfo(info);
        controller.openOverview();

        const quint64 gen = controller.gridModel()->generation();
        const QModelIndex idx0 = controller.gridModel()->index(0);
        QSignalSpy dataSpy(controller.gridModel(), &QAbstractItemModel::dataChanged);

        backend.emitBatch(gen, {{0, 0.75, true}});
        QCOMPARE(dataSpy.count(), 1);
        const QString firstUrl =
            controller.gridModel()->data(idx0, PageGridModel::ThumbnailUrlRole).toString();

        // Identical Ready update must not bump revision or emit dataChanged.
        backend.emitBatch(gen, {{0, 0.75, true}});
        QCOMPARE(dataSpy.count(), 1);
        QCOMPARE(controller.gridModel()->data(idx0, PageGridModel::ThumbnailUrlRole).toString(),
                 firstUrl);
    }

    void controllerReleasesFileHandlesImmediatelyOnPauseAndClear()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString cbzPath = tempDir.filePath(u"handle_release.cbz"_s);

        const QList<ArchiveEntrySpec> entries = {
            {u"p1.png"_s, makeSolidPngBytes(qRgba(255, 0, 0, 255))},
            {u"p2.png"_s, makeSolidPngBytes(qRgba(0, 255, 0, 255))},
            {u"p3.png"_s, makeSolidPngBytes(qRgba(0, 0, 255, 255))},
        };
        QVERIFY(writeStoredZipArchive(cbzPath, entries));

        auto cache = std::make_shared<PageThumbnailCache>();
        PageThumbnailController controller(cache, 512);
        PageGridModel model(&controller);

        model.resetForDocument({cbzPath, u"cbz"_s, 3});
        model.requestVisibleRange(0, 2);
        QTRY_VERIFY_WITH_TIMEOUT(
            model.data(model.index(0), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready)
                && model.data(model.index(1), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready)
                && model.data(model.index(2), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready),
            5000);

        // Pausing must release all pooled QFile handles immediately without waiting
        // for the 15s thread expiry timeout.
        model.pause();
        QVERIFY2(QFile::remove(cbzPath),
                 "Archive file handle remained locked after pauseOrCancel()");
        model.clear();
    }

    void sequentialPauseAndImmediateReopenFinishesCleanly()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString cb7Path = tempDir.filePath(u"reopen.cb7"_s);

        const QList<ArchiveEntrySpec> entries = {
            {u"p1.png"_s, makeSolidPngBytes(qRgba(255, 0, 0, 255))},
            {u"p2.png"_s, makeSolidPngBytes(qRgba(0, 255, 0, 255))},
            {u"p3.png"_s, makeSolidPngBytes(qRgba(0, 0, 255, 255))},
            {u"p4.png"_s, makeSolidPngBytes(qRgba(255, 255, 0, 255))},
        };
        QVERIFY(writeStoredSolid7zArchive(cb7Path, entries));

        auto cache = std::make_shared<PageThumbnailCache>();
        PageThumbnailController controller(cache, 512);
        PageGridModel model(&controller);

        model.resetForDocument({cb7Path, u"cb7"_s, 4});
        model.requestVisibleRange(0, 3);
        model.pause();
        model.requestVisibleRange(0, 3);

        QTRY_VERIFY_WITH_TIMEOUT(
            model.data(model.index(0), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready)
                && model.data(model.index(1), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready)
                && model.data(model.index(2), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready)
                && model.data(model.index(3), PageGridModel::StateRole).toInt() == static_cast<int>(PageGridModel::PageState::Ready),
            5000);

        model.clear();
    }
};

int runPageOverviewTests(int argc, char **argv)
{
    PageOverviewTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "tst_pageoverview.moc"
