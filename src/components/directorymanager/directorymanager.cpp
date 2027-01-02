#include "directorymanager.h"
#include "settings.h"
#include "utils/fileoperations.h"
#include "utils/formatgroups.h"
#include "utils/formatregistry.h"

#include <QImageReader>
#include <QThreadPool>
#include <QRunnable>
#include <QPointer>
#include <QSet>
#include <atomic>
#include <memory>

namespace fs = std::filesystem;

namespace {
bool isCandidateFileSupported(const QString &name, const QString &path) {
    if (name.endsWith(u".zip", Qt::CaseInsensitive) || name.endsWith(u".cbz", Qt::CaseInsensitive)) {
        QImageReader reader(path, name.endsWith(u".zip", Qt::CaseInsensitive) ? "zip" : "cbz");
        return reader.canRead();
    }
    if (name.endsWith(u".7z", Qt::CaseInsensitive) || name.endsWith(u".cb7", Qt::CaseInsensitive)) {
        QImageReader reader(path, name.endsWith(u".7z", Qt::CaseInsensitive) ? "7z" : "cb7");
        return reader.canRead();
    }
    if (name.endsWith(u".rar", Qt::CaseInsensitive) || name.endsWith(u".cbr", Qt::CaseInsensitive)) {
        QImageReader reader(path, name.endsWith(u".rar", Qt::CaseInsensitive) ? "rar" : "cbr");
        return reader.canRead();
    }
    return true;
}

bool matchesNameFilter(const QString &name, const QString &nameFilter) {
    return nameFilter.isEmpty() || name.contains(nameFilter, Qt::CaseInsensitive);
}

struct DirectoryScanRequest {
    QString directoryPath;
    bool recursive = false;
    bool showHiddenFiles = false;
    bool includeVideos = false;
    QRegularExpression formatRegex;
    QString nameFilter;
};

static bool isFileWriteInProgress(const QString &filePath) {
    std::error_code ec;
    auto stdPath = toStdString(filePath);
    if (!fs::exists(stdPath, ec) || ec)
        return false;

    // Check if an external writer currently holds an open handle.
    // Omit FILE_SHARE_WRITE so any active writer causes ERROR_SHARING_VIOLATION,
    // while keeping FILE_SHARE_DELETE so this probe never blocks concurrent moves or deletes.
    HANDLE hFile = CreateFileW(
        filePath.toStdWString().c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        CloseHandle(hFile);
        return false;
    }

    const DWORD err = GetLastError();
    return (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION);
}
}

class DirectoryScanner : public QRunnable {
public:
    DirectoryScanner(DirectoryScanRequest request,
                     QPointer<DirectoryManager> manager,
                     std::shared_ptr<std::atomic<bool>> cancelled)
        : request(std::move(request)),
          manager(manager),
          cancelled(cancelled) {
        setAutoDelete(true);
    }

    void run() override {
        if (!manager || (cancelled && cancelled->load())) {
            return;
        }

        std::vector<FSEntry> files;
        std::vector<FSEntry> dirs;
        std::error_code ec;
        auto stdPath = toStdString(request.directoryPath);

        if (request.recursive) {
            fs::recursive_directory_iterator it(stdPath, ec);
            fs::recursive_directory_iterator end;
            while (it != end) {
                if (cancelled && cancelled->load()) return;
                if (ec) break;

                const auto& entry = *it;
                QString name = QString::fromStdWString(entry.path().filename().generic_wstring());
                QString path = QString::fromStdWString(entry.path().generic_wstring());

                bool isDir = false;
                try {
                    isDir = entry.is_directory();
                } catch (...) {
                    it.increment(ec);
                    continue;
                }

                if (isDir) {
                    if (!request.showHiddenFiles) {
                        DWORD attributes = GetFileAttributes(entry.path().c_str());
                        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN)) {
                            it.disable_recursion_pending();
                        }
                    }
                    it.increment(ec);
                    continue;
                }

                auto match = request.formatRegex.match(name);
                if (match.hasMatch() && matchesNameFilter(name, request.nameFilter) &&
                    isCandidateFileSupported(name, path)) {
                    FSEntry newEntry;
                    try {
                        newEntry.name = name;
                        newEntry.path = path;
                        newEntry.isDirectory = false;
                        newEntry.isVideo = request.includeVideos && FormatRegistry::isVideoFile(name);
                        newEntry.size = entry.file_size();
                        newEntry.modifyTime = entry.last_write_time();
                    } catch (...) {
                        it.increment(ec);
                        continue;
                    }
                    files.emplace_back(newEntry);
                }
                it.increment(ec);
            }
        } else {
            fs::directory_iterator it(stdPath, ec);
            fs::directory_iterator end;
            while (it != end) {
                if (cancelled && cancelled->load()) return;
                if (ec) break;

                const auto& entry = *it;
                QString name = QString::fromStdWString(entry.path().filename().generic_wstring());
                QString path = QString::fromStdWString(entry.path().generic_wstring());

                bool isDir = false;
                try {
                    isDir = entry.is_directory();
                } catch (...) {
                    it.increment(ec);
                    continue;
                }

                if (isDir) {
                    if (!request.showHiddenFiles) {
                        DWORD attributes = GetFileAttributes(entry.path().c_str());
                        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN)) {
                            it.increment(ec);
                            continue;
                        }
                    }
                    if (!matchesNameFilter(name, request.nameFilter)) {
                        it.increment(ec);
                        continue;
                    }
                    FSEntry newEntry;
                    newEntry.name = name;
                    newEntry.path = path;
                    newEntry.isDirectory = true;
                    dirs.emplace_back(newEntry);
                } else {
                    auto match = request.formatRegex.match(name);
                    if (match.hasMatch() && matchesNameFilter(name, request.nameFilter)) {
                        if (!request.showHiddenFiles) {
                            DWORD attributes = GetFileAttributes(entry.path().c_str());
                            if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN)) {
                                it.increment(ec);
                                continue;
                            }
                        }
                        if (isCandidateFileSupported(name, path)) {
                            FSEntry newEntry;
                            try {
                                newEntry.name = name;
                                newEntry.path = path;
                                newEntry.isDirectory = false;
                                newEntry.isVideo = request.includeVideos && FormatRegistry::isVideoFile(name);
                                newEntry.size = entry.file_size();
                                newEntry.modifyTime = entry.last_write_time();
                            } catch (...) {
                                it.increment(ec);
                                continue;
                            }
                            files.emplace_back(newEntry);
                        }
                    }
                }
                it.increment(ec);
            }
        }

        if (cancelled && cancelled->load()) return;

        QPointer<DirectoryManager> mgr = manager;
        QMetaObject::invokeMethod(mgr, [mgr, path = request.directoryPath, files = std::move(files), dirs = std::move(dirs), cancelled = this->cancelled]() mutable {
            if (mgr && (!cancelled || !cancelled->load())) {
                mgr->handleScanFinished(path, std::move(files), std::move(dirs));
            }
        });
    }

private:
    DirectoryScanRequest request;
    QPointer<DirectoryManager> manager;
    std::shared_ptr<std::atomic<bool>> cancelled;
};

DirectoryManager::DirectoryManager() :
    watcher(nullptr),
    mSortingMode(SORT_NAME)
{
    regex.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
    collator.setNumericMode(true);

    mFormatFilter = settings->formatFilter();
    mShowVideoFiles = settings->showVideoFiles();
    if (!mShowVideoFiles) {
        mFormatFilter.removeIf([](const QString &ext) {
            return isVideoExtension(ext);
        });
    }
    rebuildRegex();
    setSortingMode(settings->sortingMode());
}

DirectoryManager::~DirectoryManager() {
    if (currentScanCancelled) {
        currentScanCancelled->store(true);
    }
    clearPendingRemovalStates();
    clearTransientSettleStates();
}

template< typename T, typename Pred >
typename std::vector<T>::iterator
insert_sorted(std::vector<T> & vec, T const& item, Pred pred) {
    return vec.insert(std::upper_bound(vec.begin(), vec.end(), item, pred), item);
}

bool DirectoryManager::path_entry_compare(const FSEntry &e1, const FSEntry &e2) const {
    return collator.compare(e1.path, e2.path) < 0;
};

bool DirectoryManager::path_entry_compare_reverse(const FSEntry &e1, const FSEntry &e2) const {
    return collator.compare(e1.path, e2.path) > 0;
};

bool DirectoryManager::date_entry_compare(const FSEntry& e1, const FSEntry& e2) const {
    return e1.modifyTime < e2.modifyTime;
}

bool DirectoryManager::date_entry_compare_reverse(const FSEntry& e1, const FSEntry& e2) const {
    return e1.modifyTime > e2.modifyTime;
}

bool DirectoryManager::size_entry_compare(const FSEntry& e1, const FSEntry& e2) const {
    return e1.size < e2.size;
}

bool DirectoryManager::size_entry_compare_reverse(const FSEntry& e1, const FSEntry& e2) const {
    return e1.size > e2.size;
}

CompareFunction DirectoryManager::compareFunction() const {
    CompareFunction cmpFn = &DirectoryManager::path_entry_compare;
    if(mSortingMode == SortingMode::SORT_NAME_DESC)
        cmpFn = &DirectoryManager::path_entry_compare_reverse;
    if(mSortingMode == SortingMode::SORT_TIME)
        cmpFn = &DirectoryManager::date_entry_compare;
    if(mSortingMode == SortingMode::SORT_TIME_DESC)
        cmpFn = &DirectoryManager::date_entry_compare_reverse;
    if(mSortingMode == SortingMode::SORT_SIZE)
        cmpFn = &DirectoryManager::size_entry_compare;
    if(mSortingMode == SortingMode::SORT_SIZE_DESC)
        cmpFn = &DirectoryManager::size_entry_compare_reverse;
    return cmpFn;
}

void DirectoryManager::startFileWatcher(QString directoryPath) {
    if(directoryPath == "")
        return;

    if(watcher && watcher->isObserving() && watcher->watchPath() == directoryPath)
        return; // already watching this exact path, avoid a redundant setWatchPath() cycle

    if(!watcher)
        watcher = DirectoryWatcher::newInstance();

    connect(watcher, &DirectoryWatcher::fileCreated,  this, &DirectoryManager::onFileAddedExternal,    Qt::UniqueConnection);
    connect(watcher, &DirectoryWatcher::fileDeleted,  this, &DirectoryManager::onFileRemovedExternal,  Qt::UniqueConnection);
    connect(watcher, &DirectoryWatcher::fileModified, this, &DirectoryManager::onFileModifiedExternal, Qt::UniqueConnection);
    connect(watcher, &DirectoryWatcher::fileRenamed,  this, &DirectoryManager::onFileRenamedExternal,  Qt::UniqueConnection);

    watcher->setWatchPath(directoryPath);
    watcher->observe();
}

void DirectoryManager::stopFileWatcher() {
    clearPendingRemovalStates();
    clearTransientSettleStates();
    if(!watcher)
        return;

    watcher->stopObserving();

    disconnect(watcher, &DirectoryWatcher::fileCreated,  this, &DirectoryManager::onFileAddedExternal);
    disconnect(watcher, &DirectoryWatcher::fileDeleted,  this, &DirectoryManager::onFileRemovedExternal);
    disconnect(watcher, &DirectoryWatcher::fileModified, this, &DirectoryManager::onFileModifiedExternal);
    disconnect(watcher, &DirectoryWatcher::fileRenamed,  this, &DirectoryManager::onFileRenamedExternal);
}

bool DirectoryManager::releaseWatcherForMutation() {
    clearPendingRemovalStates();
    clearTransientSettleStates();
    if (!watcher)
        return true;

    disconnect(watcher, &DirectoryWatcher::fileCreated,  this, &DirectoryManager::onFileAddedExternal);
    disconnect(watcher, &DirectoryWatcher::fileDeleted,  this, &DirectoryManager::onFileRemovedExternal);
    disconnect(watcher, &DirectoryWatcher::fileModified, this, &DirectoryManager::onFileModifiedExternal);
    disconnect(watcher, &DirectoryWatcher::fileRenamed,  this, &DirectoryManager::onFileRenamedExternal);

    return watcher->stopObservingAndWait();
}

void DirectoryManager::restoreWatcher() {
    if (mDirectoryPath.isEmpty() || !QDir(mDirectoryPath).exists())
        return;
    startFileWatcher(mDirectoryPath);
}

// ##############################################################
// ####################### PUBLIC METHODS #######################
// ##############################################################

void DirectoryManager::setFormatFilter(QStringList extensions) {
    mFormatFilter = std::move(extensions);
    if (!mShowVideoFiles) {
        mFormatFilter.removeIf([](const QString &ext) {
            return isVideoExtension(ext);
        });
    }
    rebuildRegex();
}

QStringList DirectoryManager::formatFilter() const {
    return mFormatFilter;
}

void DirectoryManager::setShowVideoFiles(bool show) {
    if (mShowVideoFiles == show)
        return;
    mShowVideoFiles = show;
    if (!mShowVideoFiles) {
        mFormatFilter.removeIf([](const QString &ext) {
            return isVideoExtension(ext);
        });
    }
    rebuildRegex();
}

bool DirectoryManager::showVideoFiles() const {
    return mShowVideoFiles;
}

void DirectoryManager::setNameFilter(QString nameFilter) {
    mNameFilter = std::move(nameFilter);
}

void DirectoryManager::rebuildRegex() {
    QString pattern;
    if (mFormatFilter.isEmpty()) {
        if (!mShowVideoFiles) {
            pattern = settings->supportedFormatsRegex();
        } else {
            QStringList allFormats;
            const QList<QByteArray> imageFormats = settings->supportedFormats();
            const QStringList videoFormats = FormatRegistry::videoExtensions();
            allFormats.reserve(imageFormats.size() + videoFormats.size());
            for (const QByteArray &format : imageFormats)
                allFormats.append(QString::fromLatin1(format).toLower());
            for (const QString &ext : videoFormats)
                allFormats.append(ext);
            pattern = QStringLiteral(".*\\.(") + allFormats.join(QLatin1Char('|')) + QStringLiteral(")$");
        }
    } else {
        QSet<QString> supported;
        for (const QByteArray &format : settings->supportedFormats())
            supported.insert(QString::fromLatin1(format).toLower());
        if (mShowVideoFiles) {
            for (const QString &videoExt : FormatRegistry::videoExtensions())
                supported.insert(videoExt);
        }

        QStringList active;
        for (const QString &ext : mFormatFilter) {
            const QString lower = ext.toLower();
            if (supported.contains(lower))
                active << lower;
        }

        if (active.isEmpty()) {
            if (!mShowVideoFiles) {
                pattern = settings->supportedFormatsRegex();
            } else {
                QStringList allFormats;
                allFormats.reserve(supported.size());
                for (const QString &ext : supported)
                    allFormats.append(ext);
                pattern = QStringLiteral(".*\\.(") + allFormats.join(QLatin1Char('|')) + QStringLiteral(")$");
            }
        } else {
            pattern = QStringLiteral(".*\\.(") + active.join(QLatin1Char('|')) + QStringLiteral(")$");
        }
    }
    regex.setPattern(pattern);
}

bool DirectoryManager::setDirectory(QString dirPath) {
    if (currentScanCancelled) {
        currentScanCancelled->store(true);
        isScanning = false;
    }

    if(dirPath.isEmpty()) {
        fileEntryVec.clear();
        dirEntryVec.clear();
        fileLookupMap.clear();
        dirLookupMap.clear();
        imageIndices.clear();
        imageLookupMap.clear();
        hasVideoEntries = false;
        mDirectoryPath = "";
        stopFileWatcher();
        return true;
    }
    if(!std::filesystem::exists(toStdString(dirPath))) {
        qWarning() << "[DirectoryManager] Error - path does not exist.";
        return false;
    }
    if(!std::filesystem::is_directory(toStdString(dirPath))) {
        qWarning() << "[DirectoryManager] Error - path is not a directory.";
        return false;
    }
    QDir dir(dirPath);
    if(!dir.isReadable()) {
        qWarning() << "[DirectoryManager] Error - cannot read directory.";
        return false;
    }
    mListSource = SOURCE_DIRECTORY;
    mDirectoryPath = dirPath;

    clearPendingRemovalStates();
    clearTransientSettleStates();
    fileEntryVec.clear();
    dirEntryVec.clear();
    fileLookupMap.clear();
    dirLookupMap.clear();
    imageIndices.clear();
    imageLookupMap.clear();
    hasVideoEntries = false;

    currentScanCancelled = std::make_shared<std::atomic<bool>>(false);
    isScanning = true;

    DirectoryScanRequest scanRequest{dirPath, false, settings->showHiddenFiles(),
                                     mShowVideoFiles, regex, mNameFilter};
    auto scanner = new DirectoryScanner(scanRequest, this, currentScanCancelled);
    QThreadPool::globalInstance()->start(scanner);

    return true;
}

bool DirectoryManager::setDirectoryWithNameFilter(QString dirPath, QString nameFilter) {
    setNameFilter(std::move(nameFilter));
    return setDirectory(std::move(dirPath));
}

bool DirectoryManager::setDirectoryRecursive(QString dirPath) {
    if (currentScanCancelled) {
        currentScanCancelled->store(true);
        isScanning = false;
    }

    if(dirPath.isEmpty()) {
        return false;
    }
    if(!std::filesystem::exists(toStdString(dirPath))) {
        qWarning() << "[DirectoryManager] Error - path does not exist.";
        return false;
    }
    if(!std::filesystem::is_directory(toStdString(dirPath))) {
        qWarning() << "[DirectoryManager] Error - path is not a directory.";
        return false;
    }
    stopFileWatcher();
    mListSource = SOURCE_DIRECTORY_RECURSIVE;
    mDirectoryPath = dirPath;

    clearPendingRemovalStates();
    clearTransientSettleStates();
    fileEntryVec.clear();
    dirEntryVec.clear();
    fileLookupMap.clear();
    dirLookupMap.clear();
    imageIndices.clear();
    imageLookupMap.clear();
    hasVideoEntries = false;

    currentScanCancelled = std::make_shared<std::atomic<bool>>(false);
    isScanning = true;

    DirectoryScanRequest scanRequest{dirPath, true, settings->showHiddenFiles(),
                                     mShowVideoFiles, regex, mNameFilter};
    auto scanner = new DirectoryScanner(scanRequest, this, currentScanCancelled);
    QThreadPool::globalInstance()->start(scanner);

    return true;
}

bool DirectoryManager::setFileList(const QStringList &filePaths) {
    if (currentScanCancelled) {
        currentScanCancelled->store(true);
        isScanning = false;
    }
    if(filePaths.isEmpty()) {
        return false;
    }
    stopFileWatcher();
    clearPendingRemovalStates();
    clearTransientSettleStates();
    fileEntryVec.clear();
    dirEntryVec.clear();
    fileLookupMap.clear();
    dirLookupMap.clear();
    imageIndices.clear();
    imageLookupMap.clear();
    hasVideoEntries = false;
    mListSource = SOURCE_LIST;
    mDirectoryPath = "";
    
    std::error_code ec;
    for(const QString& path : filePaths) {
        if(isFile(path)) {
            fs::path stdPath(toStdString(path));
            QString fileName = QString::fromStdWString(stdPath.filename().wstring());
            FSEntry entry(path, fileName, fs::file_size(stdPath, ec), fs::last_write_time(stdPath, ec), false);
            entry.isVideo = FormatRegistry::isVideoFile(fileName);
            fileEntryVec.emplace_back(entry);
        }
    }
    sortEntryLists();
    emit loaded("");
    return true;
}

QString DirectoryManager::directoryPath() const {
    if(mListSource == SOURCE_DIRECTORY || mListSource == SOURCE_DIRECTORY_RECURSIVE)
        return mDirectoryPath;
    else
        return "";
}

int DirectoryManager::indexOfFile(QString filePath) const {
    auto it = fileLookupMap.find(lookupKey(filePath));
    if(it != fileLookupMap.end())
        return it.value();
    return -1;
}

int DirectoryManager::indexOfDir(QString dirPath) const {
    auto it = dirLookupMap.find(lookupKey(dirPath));
    if(it != dirLookupMap.end())
        return it.value();
    return -1;
}

QString DirectoryManager::filePathAt(int index) const {
    return checkFileRange(index) ? fileEntryVec.at(index).path : "";
}

QString DirectoryManager::fileNameAt(int index) const {
    return checkFileRange(index) ? fileEntryVec.at(index).name : "";
}

QString DirectoryManager::dirPathAt(int index) const {
    return checkDirRange(index) ? dirEntryVec.at(index).path : "";
}

QString DirectoryManager::dirNameAt(int index) const {
    return checkDirRange(index) ? dirEntryVec.at(index).name : "";
}

QString DirectoryManager::firstFile() const {
    QString filePath = "";
    if(fileEntryVec.size())
        filePath = fileEntryVec.front().path;
    return filePath;
}

QString DirectoryManager::lastFile() const {
    QString filePath = "";
    if(fileEntryVec.size())
        filePath = fileEntryVec.back().path;
    return filePath;
}

QString DirectoryManager::prevOfFile(QString filePath) const {
    QString prevFilePath = "";
    int currentIndex = indexOfFile(filePath);
    if(currentIndex > 0)
        prevFilePath = fileEntryVec.at(currentIndex - 1).path;
    return prevFilePath;
}

QString DirectoryManager::nextOfFile(QString filePath) const {
    QString nextFilePath = "";
    int currentIndex = indexOfFile(filePath);
    if(currentIndex >= 0 && currentIndex < fileEntryVec.size() - 1)
        nextFilePath = fileEntryVec.at(currentIndex + 1).path;
    return nextFilePath;
}

std::expected<std::vector<FSEntry>, std::error_code> DirectoryManager::siblingDirs(const QString &dirPath) const {
    if (dirPath.isEmpty())
        return std::vector<FSEntry>{};

    QFileInfo currentDir(dirPath);
    if (currentDir.isRoot())
        return std::vector<FSEntry>{};

    QFileInfo parentDir(currentDir.absolutePath());
    std::error_code ec;
    auto stdPath = toStdString(parentDir.absoluteFilePath());
    if (!fs::exists(stdPath, ec)) {
        if (ec)
            return std::unexpected(ec);
        return std::vector<FSEntry>{};
    }
    if (!fs::is_directory(stdPath, ec)) {
        if (ec)
            return std::unexpected(ec);
        return std::vector<FSEntry>{};
    }

    bool showHiddenFiles = settings->showHiddenFiles();
    bool needModifyTime = settings->sortFolders() &&
                          (mSortingMode == SORT_TIME || mSortingMode == SORT_TIME_DESC);
    std::vector<FSEntry> dirs;

    fs::directory_iterator iterator(stdPath, ec);
    if (ec)
        return std::unexpected(ec);
    const fs::directory_iterator end;

    while (iterator != end) {
        const auto &entry = *iterator;
        std::error_code entryEc;
        const bool isDir = entry.is_directory(entryEc);
        if (entryEc)
            return std::unexpected(entryEc);

        if (isDir) {
            bool isHidden = false;
            if (!showHiddenFiles) {
                DWORD attributes = GetFileAttributes(entry.path().c_str());
                isHidden = attributes != INVALID_FILE_ATTRIBUTES &&
                           (attributes & FILE_ATTRIBUTE_HIDDEN);
            }

            if (!isHidden) {
                QString name = QString::fromStdWString(entry.path().filename().generic_wstring());
                QString path = QString::fromStdWString(entry.path().generic_wstring());

                FSEntry newEntry;
                newEntry.name = name;
                newEntry.path = path;
                newEntry.isDirectory = true;
                if (needModifyTime) {
                    std::error_code timeEc;
                    auto time = entry.last_write_time(timeEc);
                    newEntry.modifyTime = timeEc
                                              ? ((mSortingMode == SORT_TIME)
                                                     ? std::filesystem::file_time_type::max()
                                                     : std::filesystem::file_time_type::min())
                                              : time;
                }
                dirs.emplace_back(std::move(newEntry));
            }
        }

        iterator.increment(ec);
        if (ec)
            return std::unexpected(ec);
    }

    if (settings->sortFolders()) {
        std::ranges::sort(dirs, comparator());
    } else {
        std::ranges::sort(dirs, pathComparator());
    }

    return dirs;
}

std::expected<QString, std::error_code> DirectoryManager::nextSiblingDir(const QString &dirPath) const {
    auto dirsResult = siblingDirs(dirPath);
    if (!dirsResult)
        return std::unexpected(dirsResult.error());
    const auto &dirs = *dirsResult;
    if (dirs.empty())
        return QString{};

    QString key = lookupKey(dirPath);
    for (size_t i = 0; i < dirs.size(); ++i) {
        if (lookupKey(dirs[i].path) == key) {
            if (i + 1 < dirs.size())
                return dirs[i + 1].path;
            return QString{};
        }
    }
    return QString{};
}

std::expected<QString, std::error_code> DirectoryManager::prevSiblingDir(const QString &dirPath) const {
    auto dirsResult = siblingDirs(dirPath);
    if (!dirsResult)
        return std::unexpected(dirsResult.error());
    const auto &dirs = *dirsResult;
    if (dirs.empty())
        return QString{};

    QString key = lookupKey(dirPath);
    for (size_t i = 0; i < dirs.size(); ++i) {
        if (lookupKey(dirs[i].path) == key) {
            if (i > 0)
                return dirs[i - 1].path;
            return QString{};
        }
    }
    return QString{};
}

bool DirectoryManager::checkFileRange(int index) const {
    return index >= 0 && index < (int)fileEntryVec.size();
}

bool DirectoryManager::checkDirRange(int index) const {
    return index >= 0 && index < (int)dirEntryVec.size();
}

unsigned long DirectoryManager::totalCount() const {
    return fileCount() + dirCount();
}

unsigned long DirectoryManager::fileCount() const {
    return (unsigned long)fileEntryVec.size();
}

unsigned long DirectoryManager::dirCount() const {
    return (unsigned long)dirEntryVec.size();
}

unsigned long DirectoryManager::imageCount() const {
    if (!hasVideoEntries)
        return fileCount();
    return static_cast<unsigned long>(imageIndices.size());
}

bool DirectoryManager::hasImages() const {
    return imageCount() > 0;
}

bool DirectoryManager::hasVideos() const {
    return hasVideoEntries;
}

bool DirectoryManager::isVideoAt(int index) const {
    return checkFileRange(index) && fileEntryVec.at(index).isVideo;
}

bool DirectoryManager::isVideoFile(const QString &filePath) const {
    const int idx = indexOfFile(filePath);
    if (idx >= 0)
        return fileEntryVec.at(idx).isVideo;
    return FormatRegistry::isVideoFile(filePath);
}

int DirectoryManager::imageIndexOfFile(const QString &filePath) const {
    if (!hasVideoEntries)
        return indexOfFile(filePath);
    const auto it = imageLookupMap.find(lookupKey(filePath));
    return it != imageLookupMap.end() ? it.value() : -1;
}

int DirectoryManager::imageIndexForFileIndex(int fileIndex) const {
    if (!checkFileRange(fileIndex))
        return -1;
    if (!hasVideoEntries)
        return fileIndex;
    if (fileEntryVec.at(fileIndex).isVideo)
        return -1;
    return imageIndexOfFile(fileEntryVec.at(fileIndex).path);
}

int DirectoryManager::imageCountBefore(int fileIndex) const {
    if (fileIndex <= 0)
        return 0;
    if (!hasVideoEntries)
        return qMin(fileIndex, static_cast<int>(fileEntryVec.size()));
    const auto it = std::lower_bound(imageIndices.cbegin(), imageIndices.cend(), fileIndex);
    return static_cast<int>(it - imageIndices.cbegin());
}

int DirectoryManager::fileIndexForImageIndex(int imageIndex) const {
    if (!hasVideoEntries)
        return checkFileRange(imageIndex) ? imageIndex : -1;
    if (imageIndex < 0 || imageIndex >= static_cast<int>(imageIndices.size()))
        return -1;
    return imageIndices.at(static_cast<size_t>(imageIndex));
}

QString DirectoryManager::imagePathAt(int imageIndex) const {
    const int fileIndex = fileIndexForImageIndex(imageIndex);
    return fileIndex >= 0 ? fileEntryVec.at(static_cast<size_t>(fileIndex)).path : QString();
}

QString DirectoryManager::firstImage() const {
    return imagePathAt(0);
}

QString DirectoryManager::lastImage() const {
    const unsigned long count = imageCount();
    return count > 0 ? imagePathAt(static_cast<int>(count - 1)) : QString();
}

QString DirectoryManager::prevImageOf(const QString &filePath) const {
    const int currentImageIndex = imageIndexOfFile(filePath);
    return currentImageIndex > 0 ? imagePathAt(currentImageIndex - 1) : QString();
}

QString DirectoryManager::nextImageOf(const QString &filePath) const {
    const int currentImageIndex = imageIndexOfFile(filePath);
    if (currentImageIndex >= 0 && currentImageIndex + 1 < static_cast<int>(imageCount()))
        return imagePathAt(currentImageIndex + 1);
    return QString();
}

const FSEntry &DirectoryManager::fileEntryAt(int index) const {
    if(checkFileRange(index))
        return fileEntryVec.at(index);
    else
        return defaultEntry;
}

QDateTime DirectoryManager::lastModified(QString filePath) const {
    QFileInfo info;
    if(containsFile(filePath))
        info.setFile(filePath);
    return info.lastModified();
}

bool DirectoryManager::isCandidateFile(const QString &filePath) const {
    const QString fileName = QFileInfo(filePath).fileName();
    return isFile(filePath) && regex.match(fileName).hasMatch() &&
           matchesNameFilter(fileName, mNameFilter);
}

bool DirectoryManager::isSupportedFile(QString path) const {
    if (!isCandidateFile(path))
        return false;
    const QString fileName = QFileInfo(path).fileName();
    return isCandidateFileSupported(fileName, path);
}

bool DirectoryManager::isFile(QString path) const {
    std::error_code ec;
    auto stdPath = toStdString(path);
    return fs::exists(stdPath, ec) && fs::is_regular_file(stdPath, ec);
}

bool DirectoryManager::isDir(QString path) const {
    std::error_code ec;
    auto stdPath = toStdString(path);
    return fs::exists(stdPath, ec) && fs::is_directory(stdPath, ec);
}

bool DirectoryManager::isEmpty() const {
    return fileEntryVec.empty();
}

bool DirectoryManager::containsFile(QString filePath) const {
    return fileLookupMap.contains(lookupKey(filePath));
}

bool DirectoryManager::containsDir(QString dirPath) const {
    return dirLookupMap.contains(lookupKey(dirPath));
}

// ##############################################################
// ###################### PRIVATE METHODS #######################
// ##############################################################

void DirectoryManager::sortEntryLists() {
    if(settings->sortFolders())
        std::ranges::sort(dirEntryVec, comparator());
    else
        std::ranges::sort(dirEntryVec, pathComparator());
    std::ranges::sort(fileEntryVec, comparator());
    rebuildFileLookupMap();
    rebuildDirLookupMap();
}

void DirectoryManager::setSortingMode(SortingMode mode) {
    if(mode != mSortingMode) {
        mSortingMode = mode;
        if(fileEntryVec.size() > 1 || dirEntryVec.size() > 1) {
            sortEntryLists();
            emit sortingChanged();
        }
    }
}

SortingMode DirectoryManager::sortingMode() const {
    return mSortingMode;
}

// Entry management

bool DirectoryManager::insertFileEntry(const QString &filePath) {
    if(!isSupportedFile(filePath))
        return false;
    return forceInsertFileEntry(filePath);
}

// skips filename regex check
bool DirectoryManager::forceInsertFileEntry(const QString &filePath) {
    if(!this->isFile(filePath) || containsFile(filePath))
        return false;
    std::error_code ec;
    fs::path stdPath(toStdString(filePath));
    QString fileName = QString::fromStdWString(stdPath.filename().wstring());
    
    std::uintmax_t fileSize = fs::file_size(stdPath, ec);
    const bool sizeFailed = (ec != std::error_code{});
    if (sizeFailed)
        fileSize = 0;
    auto modTime = fs::last_write_time(stdPath, ec);
    const bool timeFailed = (ec != std::error_code{});
    if (timeFailed)
        modTime = std::filesystem::file_time_type{};
    FSEntry FSEntry(filePath, fileName, fileSize, modTime, false);
    FSEntry.isVideo = FormatRegistry::isVideoFile(fileName);
    insert_sorted(fileEntryVec, FSEntry, comparator());
    rebuildFileLookupMap();
    if(!directoryPath().isEmpty()) {
        qDebug() << "fileIns" << filePath << directoryPath();
        emit fileAdded(filePath);
    }
    if (sizeFailed || timeFailed || isFileWriteInProgress(filePath))
        scheduleTransientSettle(filePath);
    return true;
}

void DirectoryManager::removeFileEntry(const QString &filePath) {
    cancelPendingRemoval(filePath);
    cancelTransientSettle(filePath);
    if(!containsFile(filePath))
        return;
    int index = indexOfFile(filePath);
    fileEntryVec.erase(fileEntryVec.begin() + index);
    rebuildFileLookupMap();
    qDebug() << "fileRem" << filePath;
    emit fileRemoved(filePath, index);
}

void DirectoryManager::removeFileEntries(const QStringList &filePaths) {
    if (filePaths.isEmpty())
        return;

    struct Hit {
        int fileIndex = -1;
        QString path;
    };
    std::vector<Hit> hits;
    hits.reserve(static_cast<size_t>(filePaths.size()));
    QSet<QString> seenKeys;
    seenKeys.reserve(filePaths.size());

    for (const QString &path : filePaths) {
        const QString key = lookupKey(path);
        if (seenKeys.contains(key))
            continue;
        seenKeys.insert(key);
        cancelPendingRemoval(path);
        cancelTransientSettle(path);
        const auto it = fileLookupMap.constFind(key);
        if (it == fileLookupMap.cend())
            continue;
        const int idx = it.value();
        if (checkFileRange(idx))
            hits.push_back({idx, fileEntryVec[static_cast<size_t>(idx)].path});
    }

    if (hits.empty())
        return;

    if (hits.size() == 1) {
        const int idx = hits.front().fileIndex;
        const QString removedPath = hits.front().path;
        fileEntryVec.erase(fileEntryVec.begin() + idx);
        rebuildFileLookupMap();
        emit fileRemoved(removedPath, idx);
        return;
    }

    std::ranges::sort(hits, [](const Hit &a, const Hit &b) {
        return a.fileIndex < b.fileIndex;
    });

    RemovedFilesBatch batch;
    batch.paths.reserve(static_cast<qsizetype>(hits.size()));
    batch.fileIndices.reserve(static_cast<qsizetype>(hits.size()));
    batch.imageIndices.reserve(static_cast<qsizetype>(hits.size()));

    size_t imgCursor = 0;
    for (const Hit &hit : hits) {
        batch.paths.append(hit.path);
        batch.fileIndices.append(hit.fileIndex);
        if (!hasVideoEntries) {
            batch.imageIndices.append(hit.fileIndex);
        } else if (!fileEntryVec[static_cast<size_t>(hit.fileIndex)].isVideo) {
            while (imgCursor < imageIndices.size() &&
                   imageIndices[imgCursor] < hit.fileIndex) {
                ++imgCursor;
            }
            if (imgCursor < imageIndices.size() &&
                imageIndices[imgCursor] == hit.fileIndex) {
                batch.imageIndices.append(static_cast<int>(imgCursor));
                ++imgCursor;
            }
        }
    }

    // Single linear in-place compaction followed by one lookup rebuild.
    size_t writePos = 0;
    size_t hitCursor = 0;
    for (size_t readPos = 0; readPos < fileEntryVec.size(); ++readPos) {
        if (hitCursor < hits.size() &&
            static_cast<size_t>(hits[hitCursor].fileIndex) == readPos) {
            ++hitCursor;
            continue;
        }
        if (writePos != readPos)
            fileEntryVec[writePos] = std::move(fileEntryVec[readPos]);
        ++writePos;
    }
    fileEntryVec.resize(writePos);
    rebuildFileLookupMap();
    emit filesRemoved(std::move(batch));
}

void DirectoryManager::updateFileEntry(const QString &filePath) {
    cancelPendingRemoval(filePath);
    if(!containsFile(filePath)) {
        if(isSupportedFile(filePath)) {
            insertFileEntry(filePath);
        }
        if(isCandidateFile(filePath) && isFileWriteInProgress(filePath)) {
            scheduleTransientSettle(filePath);
        }
        return;
    }
    FSEntry newEntry(filePath);
    if(newEntry.path.isEmpty() || isFileWriteInProgress(filePath)) {
        qDebug() << "[DirectoryManager] File is still being written, scheduling settle check:"
                 << filePath;
        scheduleTransientSettle(filePath);
        return;
    }
    cancelTransientSettle(filePath);
    int index = indexOfFile(filePath);
    if(fileEntryVec.at(index).modifyTime != newEntry.modifyTime ||
       fileEntryVec.at(index).size != newEntry.size)
        fileEntryVec.at(index) = newEntry;
    qDebug() << "fileMod" << filePath;
    emit fileModified(filePath);
}

void DirectoryManager::renameFileEntry(const QString &oldFilePath, const QString &newFileName) {
    cancelTransientSettle(oldFilePath);
    cancelPendingRemoval(oldFilePath);
    QFileInfo fi(oldFilePath);
    QString newFilePath = fi.absolutePath() + "/" + newFileName;
    cancelTransientSettle(newFilePath);
    cancelPendingRemoval(newFilePath);
    if(!containsFile(oldFilePath)) {
        if(containsFile(newFilePath)) {
            updateFileEntry(newFilePath);
        } else {
            if(isSupportedFile(newFilePath)) {
                insertFileEntry(newFilePath);
            }
            if(isCandidateFile(newFilePath) && isFileWriteInProgress(newFilePath)) {
                scheduleTransientSettle(newFilePath);
            }
        }
        return;
    }
    if(!isSupportedFile(newFilePath)) {
        schedulePendingRemoval(oldFilePath);
        if(isCandidateFile(newFilePath) && isFileWriteInProgress(newFilePath))
            scheduleTransientSettle(newFilePath);
        return;
    }
    if(containsFile(newFilePath)) {
        int replaceIndex = indexOfFile(newFilePath);
        fileEntryVec.erase(fileEntryVec.begin() + replaceIndex);
        rebuildFileLookupMap();
        emit fileRemoved(newFilePath, replaceIndex);
    }
    // remove the old one
    int oldIndex = indexOfFile(oldFilePath);
    fileEntryVec.erase(fileEntryVec.begin() + oldIndex);
    rebuildFileLookupMap();
    // insert
    std::error_code ec;
    fs::path stdPath(toStdString(newFilePath));
    std::uintmax_t fileSize = fs::file_size(stdPath, ec);
    const bool sizeFailed = (ec != std::error_code{});
    if (sizeFailed)
        fileSize = 0;
    auto modTime = fs::last_write_time(stdPath, ec);
    const bool timeFailed = (ec != std::error_code{});
    if (timeFailed)
        modTime = std::filesystem::file_time_type{};
    FSEntry FSEntry(newFilePath, newFileName, fileSize, modTime, false);
    FSEntry.isVideo = FormatRegistry::isVideoFile(newFileName);
    insert_sorted(fileEntryVec, FSEntry, comparator());
    rebuildFileLookupMap();
    qDebug() << "fileRen" << oldFilePath << newFilePath;
    emit fileRenamed(oldFilePath, oldIndex, newFilePath, indexOfFile(newFilePath));
    if (sizeFailed || timeFailed || isFileWriteInProgress(newFilePath))
        scheduleTransientSettle(newFilePath);
}

// ---- dir entries

// The name filter hides folders as it hides files.
bool DirectoryManager::insertDirEntry(const QString &dirPath) {
    if(containsDir(dirPath))
        return false;
    QString dirName = QFileInfo(dirPath).fileName();
    if (!matchesNameFilter(dirName, mNameFilter))
        return false;
    FSEntry FSEntry;
    FSEntry.name = dirName;
    FSEntry.path = dirPath;
    FSEntry.isDirectory = true;
    insert_sorted(dirEntryVec, FSEntry, comparator());
    rebuildDirLookupMap();
    qDebug() << "dirIns" << dirPath;
    emit dirAdded(dirPath);
    return true;
}

void DirectoryManager::removeDirEntry(const QString &dirPath) {
    if(!containsDir(dirPath))
        return;
    int index = indexOfDir(dirPath);
    dirEntryVec.erase(dirEntryVec.begin() + index);
    rebuildDirLookupMap();
    qDebug() << "dirRem" << dirPath;
    emit dirRemoved(dirPath, index);
}

void DirectoryManager::removeDirEntries(const QStringList &dirPaths) {
    if (dirPaths.isEmpty())
        return;

    struct Hit {
        int dirIndex = -1;
        QString path;
    };
    std::vector<Hit> hits;
    hits.reserve(static_cast<size_t>(dirPaths.size()));
    QSet<QString> seenKeys;
    seenKeys.reserve(dirPaths.size());

    for (const QString &path : dirPaths) {
        const QString key = lookupKey(path);
        if (seenKeys.contains(key))
            continue;
        seenKeys.insert(key);
        const auto it = dirLookupMap.constFind(key);
        if (it == dirLookupMap.cend())
            continue;
        const int idx = it.value();
        if (checkDirRange(idx))
            hits.push_back({idx, dirEntryVec[static_cast<size_t>(idx)].path});
    }

    if (hits.empty())
        return;

    if (hits.size() == 1) {
        const int idx = hits.front().dirIndex;
        const QString removedPath = hits.front().path;
        dirEntryVec.erase(dirEntryVec.begin() + idx);
        rebuildDirLookupMap();
        emit dirRemoved(removedPath, idx);
        return;
    }

    std::ranges::sort(hits, [](const Hit &a, const Hit &b) {
        return a.dirIndex < b.dirIndex;
    });

    RemovedDirsBatch batch;
    batch.paths.reserve(static_cast<qsizetype>(hits.size()));
    batch.dirIndices.reserve(static_cast<qsizetype>(hits.size()));
    for (const Hit &hit : hits) {
        batch.paths.append(hit.path);
        batch.dirIndices.append(hit.dirIndex);
    }

    size_t writePos = 0;
    size_t hitCursor = 0;
    for (size_t readPos = 0; readPos < dirEntryVec.size(); ++readPos) {
        if (hitCursor < hits.size() &&
            static_cast<size_t>(hits[hitCursor].dirIndex) == readPos) {
            ++hitCursor;
            continue;
        }
        if (writePos != readPos)
            dirEntryVec[writePos] = std::move(dirEntryVec[readPos]);
        ++writePos;
    }
    dirEntryVec.resize(writePos);
    rebuildDirLookupMap();
    emit dirsRemoved(std::move(batch));
}

// A folder renamed out of the name filter leaves the list, one renamed into
// it joins.
void DirectoryManager::renameDirEntry(const QString &oldDirPath, const QString &newDirName) {
    QFileInfo fi(oldDirPath);
    const QString parentPath = fi.absolutePath();
    QString newDirPath = parentPath + "/" + newDirName;
    if(!containsDir(oldDirPath)) {
        // Only insert when the renamed folder belongs to the directory
        // currently shown in the grid; otherwise renaming an unrelated folder
        // from the sidebar would leak it into this view.
        if (!mDirectoryPath.isEmpty() &&
            lookupKey(parentPath) == lookupKey(mDirectoryPath) &&
            !matchesNameFilter(fi.fileName(), mNameFilter)) {
            insertDirEntry(newDirPath);
        }
        return;
    }
    if (!matchesNameFilter(newDirName, mNameFilter)) {
        removeDirEntry(oldDirPath);
        return;
    }
    // remove the old one
    int oldIndex = indexOfDir(oldDirPath);
    dirEntryVec.erase(dirEntryVec.begin() + oldIndex);
    rebuildDirLookupMap();
    // insert
    FSEntry FSEntry;
    FSEntry.name = newDirName;
    FSEntry.path = newDirPath;
    FSEntry.isDirectory = true;
    insert_sorted(dirEntryVec, FSEntry, comparator());
    rebuildDirLookupMap();
    qDebug() << "dirRen" << oldDirPath << newDirPath;
    emit dirRenamed(oldDirPath, oldIndex, newDirPath, indexOfDir(newDirPath));
}


FileListSource DirectoryManager::source() const {
    return mListSource;
}

QStringList DirectoryManager::fileList() const {
    QStringList list;
    for(auto const& value : fileEntryVec)
        list << value.path;
    return list;
}

void DirectoryManager::beginSelfWrite(const QString &filePath) {
    SelfWriteState &state = selfWriteStates[lookupKey(filePath)];
    ++state.refCount;
}

void DirectoryManager::scheduleEndSelfWrite(const QString &filePath, int firstEventTimeoutMs, int quietPeriodMs) {
    const QString key = lookupKey(filePath);
    auto it = selfWriteStates.find(key);
    if(it == selfWriteStates.end())
        return;
    SelfWriteState &state = it.value();
    ++state.pendingEnds;
    state.quietPeriodMs = quietPeriodMs;
    if(!state.timer) {
        state.timer = new QTimer(this);
        state.timer->setSingleShot(true);
        connect(state.timer, &QTimer::timeout, this, [this, key]() {
            finalizeSelfWrite(key);
        });
    }
    state.timer->start(firstEventTimeoutMs);
}

void DirectoryManager::noteSelfWriteActivity(const QString &filePath) {
    const QString key = lookupKey(filePath);
    auto it = selfWriteStates.find(key);
    if(it == selfWriteStates.end())
        return;
    SelfWriteState &state = it.value();
    // Only relevant once someone is actually waiting to end - if we're
    // still in the middle of the write itself (scheduleEndSelfWrite() not
    // called yet), there's no timer running to extend.
    if(state.pendingEnds > 0 && state.timer)
        state.timer->start(state.quietPeriodMs);
}

void DirectoryManager::finalizeSelfWrite(const QString &key) {
    auto it = selfWriteStates.find(key);
    if(it == selfWriteStates.end())
        return;
    SelfWriteState &state = it.value();
    state.refCount -= state.pendingEnds;
    state.pendingEnds = 0;
    if(state.refCount <= 0) {
        state.timer->deleteLater();
        selfWriteStates.erase(it);
    }
}

bool DirectoryManager::isSelfWrite(const QString &filePath) const {
    return selfWriteStates.contains(lookupKey(filePath));
}

void DirectoryManager::beginBatchRemoval(quint64 batchId, const QStringList &paths) {
    if (paths.isEmpty())
        return;
    BatchRemovalSession &session = batchRemovalSessions[batchId];
    const QString currentDirKey = mDirectoryPath.isEmpty() ? QString() : lookupKey(mDirectoryPath);
    for (const QString &path : paths) {
        const QString key = lookupKey(path);
        if (key.isEmpty() || session.pathKeys.contains(key))
            continue;
        session.pathKeys.insert(key);
        ++suppressedBatchPathCounts[key];
        cancelTransientSettle(path);
        cancelPendingRemoval(path);
        const QString prefix = key.endsWith(u'/') ? key : (key + QLatin1Char('/'));
        const bool trackDirPrefix =
            containsDir(path) ||
            (!currentDirKey.isEmpty() && currentDirKey.startsWith(prefix));
        if (trackDirPrefix && !session.dirPrefixes.contains(prefix)) {
            session.dirPrefixes.insert(prefix);
            ++suppressedBatchDirPrefixCounts[prefix];
        }
    }
}

void DirectoryManager::endBatchRemoval(quint64 batchId,
                                       int firstEventTimeoutMs,
                                       int quietPeriodMs) {
    auto it = batchRemovalSessions.find(batchId);
    if (it == batchRemovalSessions.end())
        return;
    BatchRemovalSession &session = it.value();
    session.ending = true;
    session.quietPeriodMs = quietPeriodMs;
    if (!session.timer) {
        session.timer = new QTimer(this);
        session.timer->setSingleShot(true);
        connect(session.timer, &QTimer::timeout, this, [this, batchId]() {
            finalizeBatchRemoval(batchId);
        });
    }
    session.timer->start(session.sawActivity ? quietPeriodMs : firstEventTimeoutMs);
}

bool DirectoryManager::isBatchRemovalSuppressed(const QString &filePath) const {
    if (suppressedBatchPathCounts.isEmpty() && suppressedBatchDirPrefixCounts.isEmpty())
        return false;
    const QString key = lookupKey(filePath);
    if (suppressedBatchPathCounts.contains(key))
        return true;
    for (auto it = suppressedBatchDirPrefixCounts.cbegin();
         it != suppressedBatchDirPrefixCounts.cend(); ++it) {
        if (key.startsWith(it.key()))
            return true;
    }
    return false;
}

void DirectoryManager::noteBatchRemovalActivity(const QString &filePath) {
    const QString key = lookupKey(filePath);
    for (auto it = batchRemovalSessions.begin(); it != batchRemovalSessions.end(); ++it) {
        BatchRemovalSession &session = it.value();
        if (!session.ending || !session.timer)
            continue;
        bool matches = session.pathKeys.contains(key);
        if (!matches) {
            for (const QString &prefix : std::as_const(session.dirPrefixes)) {
                if (key.startsWith(prefix)) {
                    matches = true;
                    break;
                }
            }
        }
        if (matches) {
            session.sawActivity = true;
            session.timer->start(session.quietPeriodMs);
        }
    }
}

void DirectoryManager::finalizeBatchRemoval(quint64 batchId) {
    auto it = batchRemovalSessions.find(batchId);
    if (it == batchRemovalSessions.end())
        return;
    BatchRemovalSession &session = it.value();
    for (const QString &key : std::as_const(session.pathKeys)) {
        auto countIt = suppressedBatchPathCounts.find(key);
        if (countIt != suppressedBatchPathCounts.end()) {
            if (--countIt.value() <= 0)
                suppressedBatchPathCounts.erase(countIt);
        }
    }
    for (const QString &prefix : std::as_const(session.dirPrefixes)) {
        auto countIt = suppressedBatchDirPrefixCounts.find(prefix);
        if (countIt != suppressedBatchDirPrefixCounts.end()) {
            if (--countIt.value() <= 0)
                suppressedBatchDirPrefixCounts.erase(countIt);
        }
    }
    if (session.timer)
        session.timer->deleteLater();
    batchRemovalSessions.erase(it);
}

void DirectoryManager::scheduleTransientSettle(const QString &filePath) {
    const QString key = lookupKey(filePath);
    auto it = transientSettleStates.find(key);
    if (it == transientSettleStates.end()) {
        TransientFileSettleState state;
        state.attemptsLeft = kMaxSettleAttempts;
        state.elapsed.start();
        state.timer = new QTimer(this);
        state.timer->setSingleShot(true);
        connect(state.timer, &QTimer::timeout, this, [this, filePath]() {
            onTransientSettleTimeout(filePath);
        });
        it = transientSettleStates.insert(key, state);
    } else if (it->elapsed.elapsed() < kMaxTotalSettleDurationMs) {
        it->attemptsLeft = kMaxSettleAttempts;
    }
    it->timer->start(kSettlePollIntervalMs);
}

void DirectoryManager::cancelTransientSettle(const QString &filePath) {
    const QString key = lookupKey(filePath);
    auto it = transientSettleStates.find(key);
    if (it == transientSettleStates.end())
        return;
    if (it->timer) {
        it->timer->stop();
        // Use deleteLater because cancelTransientSettle can be called
        // from within onTransientSettleTimeout during the timer's own signal dispatch.
        it->timer->deleteLater();
    }
    transientSettleStates.erase(it);
}

void DirectoryManager::clearTransientSettleStates() {
    for (auto it = transientSettleStates.begin(); it != transientSettleStates.end(); ++it) {
        if (it->timer) {
            it->timer->stop();
            it->timer->deleteLater();
        }
    }
    transientSettleStates.clear();
}

void DirectoryManager::schedulePendingRemoval(const QString &filePath) {
    if (!containsFile(filePath))
        return;

    const QString key = lookupKey(filePath);
    auto it = pendingRemovalStates.find(key);
    if (it == pendingRemovalStates.end()) {
        PendingFileRemovalState state;
        state.timer = new QTimer(this);
        state.timer->setSingleShot(true);
        connect(state.timer, &QTimer::timeout, this, [this, filePath]() {
            onPendingRemovalTimeout(filePath);
        });
        it = pendingRemovalStates.insert(key, state);
    }
    it->timer->start(kPendingRemovalDelayMs);
}

void DirectoryManager::cancelPendingRemoval(const QString &filePath) {
    const QString key = lookupKey(filePath);
    auto it = pendingRemovalStates.find(key);
    if (it == pendingRemovalStates.end())
        return;
    if (it->timer) {
        it->timer->stop();
        it->timer->deleteLater();
    }
    pendingRemovalStates.erase(it);
}

void DirectoryManager::clearPendingRemovalStates() {
    for (auto it = pendingRemovalStates.begin(); it != pendingRemovalStates.end(); ++it) {
        if (it->timer) {
            it->timer->stop();
            it->timer->deleteLater();
        }
    }
    pendingRemovalStates.clear();
}

void DirectoryManager::onPendingRemovalTimeout(const QString &filePath) {
    const QString key = lookupKey(filePath);
    auto it = pendingRemovalStates.find(key);
    if (it == pendingRemovalStates.end())
        return;

    if (it->timer) {
        it->timer->deleteLater();
    }
    pendingRemovalStates.erase(it);

    if (isFile(filePath)) {
        qDebug() << "[DirectoryManager] Pending removal file reappeared, updating:" << filePath;
        updateFileEntry(filePath);
        return;
    }

    removeFileEntry(filePath);
}

void DirectoryManager::onTransientSettleTimeout(const QString &filePath) {
    const QString key = lookupKey(filePath);
    auto it = transientSettleStates.find(key);
    if (it == transientSettleStates.end())
        return;

    if (!isFile(filePath)) {
        cancelTransientSettle(filePath);
        return;
    }

    if (isFileWriteInProgress(filePath)) {
        if (it->attemptsLeft > 0) {
            --it->attemptsLeft;
            it->timer->start(kSettlePollIntervalMs);
            return;
        }
        // Attempts exhausted while the file is still locked by an external writer.
        // Stop polling to prevent unbounded timer overhead; subsequent watcher
        // activity will schedule a fresh cycle when new write flushes occur.
        qDebug() << "[DirectoryManager] Transient settle timed out for locked file:" << filePath;
        cancelTransientSettle(filePath);
        return;
    }

    // Write lock released: attempt to finalize update or deferred insertion.
    if (containsFile(filePath)) {
        FSEntry newEntry(filePath);
        if (newEntry.path.isEmpty()) {
            // File lock was released, but metadata could not be read yet
            // (e.g. transient sharing collision or AV scan). Retry without resetting attempts.
            if (it->attemptsLeft > 0) {
                --it->attemptsLeft;
                it->timer->start(kSettlePollIntervalMs);
                return;
            }
            qDebug() << "[DirectoryManager] Failed to read metadata for settled file:" << filePath;
            cancelTransientSettle(filePath);
            return;
        }

        cancelTransientSettle(filePath);
        int index = indexOfFile(filePath);
        if (index >= 0) {
            if (fileEntryVec.at(index).modifyTime != newEntry.modifyTime ||
                fileEntryVec.at(index).size != newEntry.size) {
                fileEntryVec.at(index) = newEntry;
            }
            qDebug() << "fileMod settled:" << filePath;
            // Always emit fileModified even if size/modifyTime happen to match the initial
            // placeholder: the file was locked when initially added, causing thumbnailer/viewer
            // reads to fail. Emitting fileModified tells views to clear their error state and
            // reload the now-readable file.
            emit fileModified(filePath);
        }
    } else {
        // Deferred insertion for candidate files (such as archives) that could not be
        // verified via isSupportedFile() while write access was active.
        if (!isSupportedFile(filePath)) {
            if (it->attemptsLeft > 0) {
                --it->attemptsLeft;
                it->timer->start(kSettlePollIntervalMs);
                return;
            }
            qDebug() << "[DirectoryManager] Deferred candidate file unsupported or unreadable:" << filePath;
            cancelTransientSettle(filePath);
            return;
        }

        cancelTransientSettle(filePath);
        qDebug() << "fileIns deferred settled:" << filePath;
        insertFileEntry(filePath);
    }
}

//----------------------------------------------------------------------------
// fs watcher events  ( onFile___External() )
// these take file NAMES, not paths
void DirectoryManager::onFileRemovedExternal(QString fileName) {
    if (FileOperations::isInternalArtifact(fileName))
        return;
    QString fullPath = watcher->watchPath() + "/" + fileName;
    if (isSelfWrite(fullPath)) {
        noteSelfWriteActivity(fullPath);
        return;
    }
    if (isBatchRemovalSuppressed(fullPath)) {
        cancelTransientSettle(fullPath);
        cancelPendingRemoval(fullPath);
        noteBatchRemovalActivity(fullPath);
        return;
    }
    removeDirEntry(fullPath);
    if (!containsFile(fullPath)) {
        removeFileEntry(fullPath);
    } else if (isFile(fullPath)) {
        // The file was already replaced on disk by an atomic write before
        // this notification arrived. Update the entry instead of removing.
        updateFileEntry(fullPath);
    } else {
        schedulePendingRemoval(fullPath);
    }
}

void DirectoryManager::onFileAddedExternal(QString fileName) {
    if (FileOperations::isInternalArtifact(fileName))
        return;
    QString fullPath = watcher->watchPath() + "/" + fileName;
    if (isSelfWrite(fullPath)) {
        noteSelfWriteActivity(fullPath);
        return;
    }
    cancelPendingRemoval(fullPath);
    if(isDir(fullPath)) {
        insertDirEntry(fullPath);
    } else {
        if (containsFile(fullPath)) {
            updateFileEntry(fullPath);
        } else {
            insertFileEntry(fullPath);
            if (isCandidateFile(fullPath) && isFileWriteInProgress(fullPath)) {
                scheduleTransientSettle(fullPath);
            }
        }
    }
}

void DirectoryManager::onFileRenamedExternal(QString oldName, QString newName) {
    // FileOperations' atomic save can rename/replace the destination file
    // through a temp-write + backup-and-replace sequence. Depending on the
    // filesystem/OS, that can surface here as ordinary renames or as direct
    // add/remove of the real destination name - either way, without these
    // guards it can look like "the current file changed identity", which
    // removes it from the list and makes Core auto-advance to the next
    // image, even though nothing actually changed from the user's
    // perspective. isInternalArtifact() catches the temp/backup names
    // themselves; isSelfWrite() catches the real destination path for
    // whatever raw shape the OS reports while we're the one writing it.
    if (FileOperations::isInternalArtifact(oldName) ||
        FileOperations::isInternalArtifact(newName)) {
        return;
    }
    QString oldPath = watcher->watchPath() + "/" + oldName;
    QString newPath = watcher->watchPath() + "/" + newName;
    if (isSelfWrite(oldPath) || isSelfWrite(newPath)) {
        noteSelfWriteActivity(oldPath);
        noteSelfWriteActivity(newPath);
        return;
    }
    if (isBatchRemovalSuppressed(oldPath)) {
        cancelTransientSettle(oldPath);
        cancelPendingRemoval(oldPath);
        noteBatchRemovalActivity(oldPath);
        return;
    }
    cancelTransientSettle(oldPath);
    cancelTransientSettle(newPath);
    cancelPendingRemoval(oldPath);
    cancelPendingRemoval(newPath);
    if(isDir(newPath))
        renameDirEntry(oldPath, newName);
    else
        renameFileEntry(oldPath, newName);
}

void DirectoryManager::onFileModifiedExternal(QString fileName) {
    if (FileOperations::isInternalArtifact(fileName))
        return;
    QString fullPath = watcher->watchPath() + "/" + fileName;
    if (isSelfWrite(fullPath)) {
        noteSelfWriteActivity(fullPath);
        return;
    }
    cancelPendingRemoval(fullPath);
    updateFileEntry(fullPath);
}

void DirectoryManager::rebuildFileLookupMap() {
    fileLookupMap.clear();
    fileLookupMap.reserve(fileEntryVec.size());
    imageIndices.clear();
    imageLookupMap.clear();
    hasVideoEntries = false;
    for(int i = 0; i < (int)fileEntryVec.size(); ++i) {
        const QString key = lookupKey(fileEntryVec[i].path);
        fileLookupMap.insert(key, i);
        if (fileEntryVec[i].isVideo) {
            hasVideoEntries = true;
        } else {
            imageIndices.push_back(i);
        }
    }
    if (hasVideoEntries) {
        imageLookupMap.reserve(static_cast<qsizetype>(imageIndices.size()));
        for (int imgIdx = 0; imgIdx < static_cast<int>(imageIndices.size()); ++imgIdx) {
            const int fileIdx = imageIndices[static_cast<size_t>(imgIdx)];
            imageLookupMap.insert(lookupKey(fileEntryVec[fileIdx].path), imgIdx);
        }
    } else {
        imageIndices.clear();
    }
}

void DirectoryManager::rebuildDirLookupMap() {
    dirLookupMap.clear();
    dirLookupMap.reserve(dirEntryVec.size());
    for(int i = 0; i < (int)dirEntryVec.size(); ++i) {
        dirLookupMap.insert(lookupKey(dirEntryVec[i].path), i);
    }
}

void DirectoryManager::handleScanFinished(const QString &path, std::vector<FSEntry> files, std::vector<FSEntry> dirs) {
    fileEntryVec = std::move(files);
    dirEntryVec = std::move(dirs);

    // Sort files
    std::ranges::sort(fileEntryVec, comparator());
    rebuildFileLookupMap();

    // Sort directories
    if (settings->sortFolders()) {
        std::ranges::sort(dirEntryVec, comparator());
    } else {
        std::ranges::sort(dirEntryVec, pathComparator());
    }
    rebuildDirLookupMap();

    isScanning = false;
    emit loaded(path);

    if (mListSource == SOURCE_DIRECTORY) {
        startFileWatcher(path);
    }
}
