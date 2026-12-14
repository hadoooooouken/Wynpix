#include "pageoverviewcontroller.h"

#include "gui/quick/ui/overlays/pagegridbackend.h"

#include <algorithm>

PageOverviewController::PageOverviewController(PageGridBackend *backend, QObject *parent)
    : QObject(parent),
      mGridModel(backend, this)
{
    connect(&mState, &OverlayState::openChanged, this, &PageOverviewController::openChanged);
    connect(&mState, &OverlayState::createdChanged, this, &PageOverviewController::createdChanged);
    connect(&mGridModel, &PageGridModel::pageActivated, this, &PageOverviewController::activatePage);
}

bool PageOverviewController::isOpen() const
{
    return mState.isOpen();
}

bool PageOverviewController::isCreated() const
{
    return mState.isCreated();
}

bool PageOverviewController::hasMultiplePages() const
{
    return mDocumentDisplayed && !mFolderViewActive && mPageCount > 1 && !mFilePath.isEmpty();
}

int PageOverviewController::currentPageIndex() const
{
    return mPageIndex;
}

int PageOverviewController::pageCount() const
{
    return mPageCount;
}

PageGridModel *PageOverviewController::gridModel()
{
    return &mGridModel;
}

void PageOverviewController::setFolderViewActive(bool active)
{
    if (mFolderViewActive == active)
        return;
    mFolderViewActive = active;
    if (active)
        closeOverview();
    emit stateChanged();
}

void PageOverviewController::setDocumentDisplayed(bool displayed)
{
    if (mDocumentDisplayed == displayed)
        return;
    mDocumentDisplayed = displayed;
    if (!displayed) {
        closeOverview();
        mGridModel.clear();
        mModelPrepared = false;
        mFilePath.clear();
        mFormat.clear();
        mFileSize = 0;
        mPageIndex = 0;
        mPageCount = 1;
    }
    emit stateChanged();
}

void PageOverviewController::setFileInfo(const ShellFileInfo &info)
{
    const bool sameDocument = !mFilePath.isEmpty()
        && info.filePath == mFilePath
        && info.format == mFormat
        && info.pageCount == mPageCount
        && info.fileSize == mFileSize;

    if (!sameDocument) {
        closeOverview();
        mGridModel.clear();
        mModelPrepared = false;
        mFilePath = info.filePath;
        mFormat = info.format;
        mFileSize = info.fileSize;
        mPageCount = std::max(1, info.pageCount);
        mPageIndex = std::clamp(info.pageIndex, 0, mPageCount - 1);
        mGridModel.setCurrentPageIndex(mPageIndex);
        emit stateChanged();
        return;
    }

    const int clampedPage = std::clamp(info.pageIndex, 0, mPageCount - 1);
    if (mPageIndex != clampedPage) {
        mPageIndex = clampedPage;
        mGridModel.setCurrentPageIndex(mPageIndex);
        emit stateChanged();
    }
}

void PageOverviewController::openOverview()
{
    if (!hasMultiplePages())
        return;

    if (!mModelPrepared) {
        mGridModel.resetForDocument({mFilePath, mFormat, mPageCount});
        mGridModel.setCurrentPageIndex(mPageIndex);
        mModelPrepared = true;
    }

    mState.setOpen(true);
}

void PageOverviewController::closeOverview()
{
    if (!mState.isOpen())
        return;
    mState.close();
    mGridModel.pause();
}

void PageOverviewController::toggleOverview()
{
    if (mState.isOpen())
        closeOverview();
    else
        openOverview();
}

void PageOverviewController::activatePage(int index)
{
    if (mPageCount <= 1)
        return;
    const int target = std::clamp(index, 0, mPageCount - 1);
    closeOverview();
    if (target != mPageIndex)
        emit pageRequested(target);
}
