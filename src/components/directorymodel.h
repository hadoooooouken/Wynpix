#pragma once

#include <memory>
#include <expected>
#include <system_error>
#include <QObject>
#include "cache/cache.h"
#include "directorymanager/directorymanager.h"
#include "fileoptask/fileoptypes.h"
#include "loader/loader.h"
#include "utils/fileoperations.h"

class DirectoryModel : public QObject {
    Q_OBJECT
public:
    explicit DirectoryModel(QObject *parent = nullptr);
    ~DirectoryModel();

    void load(QString filePath, bool asyncHint);
    // Loads the uncached paths in the background within the preload memory
    // budget.
    void preload(const QStringList &filePaths);

    int fileCount() const;
    int dirCount() const;
    int imageCount() const;
    bool hasImages() const;
    bool hasVideos() const;
    bool isVideoAt(int index) const;
    bool isVideoFile(const QString &filePath) const;
    int indexOfFile(QString filePath) const;
    int indexOfDir(QString filePath) const;
    int imageIndexOfFile(const QString &filePath) const;
    int imageIndexForFileIndex(int fileIndex) const;
    int imageCountBefore(int fileIndex) const;
    int fileIndexForImageIndex(int imageIndex) const;
    QString imagePathAt(int imageIndex) const;
    QString fileNameAt(int index) const;
    bool containsFile(QString filePath) const;
    bool isEmpty() const;
    QString nextOf(QString filePath) const;
    QString prevOf(QString filePath) const;
    QString nextImageOf(const QString &filePath) const;
    QString prevImageOf(const QString &filePath) const;
    QString firstFile() const;
    QString lastFile() const;
    QString firstImage() const;
    QString lastImage() const;
    std::expected<QString, std::error_code> nextSiblingDir(const QString &dirPath) const;
    std::expected<QString, std::error_code> prevSiblingDir(const QString &dirPath) const;
    QDateTime lastModified(QString filePath) const;

    bool forceInsert(QString filePath);
    bool insertFile(const QString &filePath);
    bool insertDir(const QString &dirPath);
    void copyFileTo(const QString &srcFile, const QString &destDirPath, bool force, FileOpResult &result);
    void copyFileTo(const QString &srcFile, const QString &destDirPath, const QString &destFileName, bool force, FileOpResult &result);
    void moveFileTo(const QString &srcFile, const QString &destDirPath, bool force, FileOpResult &result);
    void moveFileTo(const QString &srcFile, const QString &destDirPath, const QString &destFileName, bool force, FileOpResult &result);
    void renameEntry(const QString &oldFilePath, const QString &newName, bool force, FileOpResult &result);
    void removeFile(const QString &filePath, bool trash, FileOpResult &result,
                    QString *pathInTrash = nullptr);
    void removeDir(const QString &dirPath, bool trash, bool recursive, FileOpResult &result,
                   QString *pathInTrash = nullptr);
    void beginBatchRemoval(quint64 batchId, const QStringList &paths);
    void endBatchRemoval(quint64 batchId);
    void removeEntriesBatch(const MovedEntriesBatch &batch);

    bool setDirectory(QString);
    bool setDirectoryWithNameFilter(QString dirPath, QString nameFilter);
    bool setFileList(const QStringList &filePaths);

    void unload(int index);

    bool loaderBusy() const;

    std::shared_ptr<Image> getImage(QString filePath);

    void updateImage(QString filePath, std::shared_ptr<Image> img);

    void setSortingMode(SortingMode mode);
    SortingMode sortingMode() const;
    void setFormatFilter(QStringList extensions);
    void setShowVideoFiles(bool show);
    bool showVideoFiles() const;
    void setNameFilter(QString nameFilter);
    void setNameFilterQuiet(QString nameFilter);

    QString directoryPath() const;
    void unload(QString filePath);
    bool isLoaded(int index) const;
    bool isLoaded(QString filePath) const;
    bool reload(QString filePath);
    void refreshFileEntry(const QString &filePath);
    QString filePathAt(int index) const;
    void unloadExcept(QString filePath, bool keepNearby);
    const FSEntry &fileEntryAt(int index) const;

    int totalCount() const;
    QString dirNameAt(int index) const;
    QString dirPathAt(int index) const;

    [[nodiscard]] ImageSaveResult saveFile(const QString &filePath);
    [[nodiscard]] ImageSaveResult saveFile(const QString &filePath,
                                           const QString &destPath);

    bool containsDir(QString dirPath) const;
    bool releaseWatcherForMutation();
    void restoreWatcher();
    FileListSource source();
signals:
    void fileRemoved(QString filePath, int index);
    void filesRemoved(RemovedFilesBatch batch);
    void fileRenamed(QString fromPath, int indexFrom, QString toPath, int indexTo);
    void fileAdded(QString filePath);
    void fileModified(QString filePath);
    void dirRemoved(QString dirPath, int index);
    void dirsRemoved(RemovedDirsBatch batch);
    void dirRenamed(QString dirPath, int indexFrom, QString toPath, int indexTo);
    void dirAdded(QString dirPath);
    void loaded(QString filePath);
    void loadFailed(const QString &path);
    void sortingChanged(SortingMode);
    void imageReady(std::shared_ptr<Image> img, const QString&);
    void imageUpdated(QString filePath);

private:
    DirectoryManager dirManager;
    Loader loader;
    Cache cache;
    FileListSource fileListSource;

    // Loads filePath from disk unconditionally, bypassing the cache-hit
    // check in load(). Callers must ensure any stale cache entry for
    // filePath is already removed. Returns true if the image was loaded
    // (synchronous path) or the async task was scheduled successfully.
    bool forceLoad(QString filePath, bool asyncHint);
    void reloadDirectorySource();
    static void synchronizePageOverride(const std::shared_ptr<Image> &img);

private slots:
    void onImageReady(std::shared_ptr<Image> img, const QString &path);
    void onSortingChanged();
    void onFileAdded(QString filePath);
    void onFileRemoved(QString filePath, int index);
    void onFilesRemoved(RemovedFilesBatch batch);
    void onFileRenamed(QString fromPath, int indexFrom, QString toPath, int indexTo);
    void onFileModified(QString filePath);
};
